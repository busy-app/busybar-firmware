"""`power` command: read-only queries and reversible charge limit settings.

Direct charger controls (ch/ch_current) and off/reboot/boot are not exercised
here. Coverage matrix: scratchpad/cli_coverage_matrix.md.
"""

import re

import allure
import pytest

from clients.api import ChargingSettings, ChargingSettingsInfo, PowerAPI

CHARGING_ENDPOINT = "/api/power/charging"
CHARGE_LIMIT_PERCENT = {"full": 100, "limited": 80, "debug": 30}

pytestmark = [
    pytest.mark.cli,
    pytest.mark.bsb_metadata(
        suite="Component",
        level="Component",
        intent="Product",
        interfaces=("CLI",),
        transports=("Telnet",),
    ),
]


def _get_debug_enabled(cli):
    output = cli.execute_command("sysctl debug")
    match = re.search(r"Current value:\s*([01])\b", output)
    assert match, f"Could not read the debug flag: {output!r}"
    return match.group(1) == "1"


def _set_debug_enabled(cli, enabled):
    output = cli.execute_command(f"sysctl debug {int(enabled)}")
    expected = "Debug enabled" if enabled else "Debug disabled"
    assert expected in output, f"Expected {expected!r}, got {output!r}"


@pytest.fixture(scope="module", autouse=True)
def cli_debug(request):
    """Override the shared fixture so power tests preserve the NVM debug flag."""
    if request.config.getoption("export_js_only"):
        yield
        return

    cli = request.getfixturevalue("persistent_cli_connection")
    original = _get_debug_enabled(cli)
    try:
        _set_debug_enabled(cli, True)
        yield
    finally:
        _set_debug_enabled(cli, original)
        restored = _get_debug_enabled(cli)
        assert restored == original, f"Expected debug={original}, restored {restored}"


@pytest.fixture
def power_api(api_factory):
    return api_factory(PowerAPI)


@pytest.fixture
def charge_limit_guard(power_api, persistent_cli_connection):
    original = power_api.get_charging()
    try:
        yield
    finally:
        with allure.step("Restore the original charge limit through CLI"):
            persistent_cli_connection.execute_command(
                f"power ch_limit {original.charge_limit}"
            )
            restored = power_api.get_charging()
            assert restored == original, f"Expected {original}, restored {restored}"


def _assert_charge_limit(cli, power_api, preset):
    expected = ChargingSettingsInfo(
        charge_limit=preset, charge_limit_percent=CHARGE_LIMIT_PERCENT[preset]
    )
    actual = power_api.get_charging()
    assert actual == expected, f"Expected {expected}, got {actual}"
    output = cli.execute_command("power ch_limit")
    expected_text = f"current value: {preset} ({CHARGE_LIMIT_PERCENT[preset]}%)"
    assert expected_text in output, f"Expected {expected_text!r}, got {output!r}"


@allure.epic("BusyBar & Local Control")
@allure.feature("Firmware CLI")
@allure.story("Power management")
class TestCLIPower:
    """Read-only power queries and usage."""

    @allure.title("CLI. Command Power.")
    @pytest.mark.story_commands_check
    @pytest.mark.regression
    def test_cli_command_power(self, persistent_cli_connection):
        response = persistent_cli_connection.execute_command("power")
        assert "Usage:" in response, "Power command should provide help information"
        assert "power <cmd> <args>" in response, "Should show usage format"
        assert "Cmd list:" in response, "Should show available subcommands"

    @allure.title("CLI. Command power info.")
    def test_power_info(self, persistent_cli_connection):
        response = persistent_cli_connection.execute_command("power info")
        for field in ("state", "BAT.level", "BAT.voltage", "USB.voltage", "charger.enabled"):
            assert field in response, f"missing field {field}: {response!r}"

    @allure.title("CLI. Command power pd_info.")
    @pytest.mark.regression
    def test_power_pd_info(self, persistent_cli_connection):
        response = persistent_cli_connection.execute_command("power pd_info")
        for field in ("PD.cc_line", "PD.voltage", "PD.current"):
            assert field in response, f"missing field {field}: {response!r}"


@allure.epic("BusyBar & Local Control")
@allure.feature("Firmware CLI")
@allure.story("Power management")
@pytest.mark.bsb_metadata(
    interfaces=("CLI", "Device API"),
    transports=("Telnet", "LAN REST"),
)
@pytest.mark.usefixtures("charge_limit_guard")
class TestCLIChargeLimit:
    """Reserved debug preset, permissions and transitions back to user presets."""

    @allure.title("CLI. Command power ch_limit debug and return to a user preset.")
    @pytest.mark.parametrize("preset", ["full", "limited"])
    def test_debug_charge_limit_round_trip(
        self, persistent_cli_connection, power_api, preset
    ):
        cli = persistent_cli_connection
        with allure.step("Set debug twice and verify CLI and HTTP report 30%"):
            for _ in range(2):
                cli.execute_command("power ch_limit debug")
                _assert_charge_limit(cli, power_api, "debug")
        with allure.step(f"Return to {preset} through CLI and verify both interfaces"):
            cli.execute_command(f"power ch_limit {preset}")
            _assert_charge_limit(cli, power_api, preset)

    @allure.title("CLI. Command power ch_limit debug requires debug mode.")
    @pytest.mark.parametrize("preset", ["full", "limited"])
    def test_debug_charge_limit_requires_debug_mode(
        self, persistent_cli_connection, power_api, preset
    ):
        cli = persistent_cli_connection
        cli.execute_command(f"power ch_limit {preset}")
        try:
            with allure.step("Disable debug mode and reject the debug charge limit"):
                _set_debug_enabled(cli, False)
                output = cli.execute_command("power ch_limit debug")
                assert (
                    "usage: power ch_limit <full|limited>" in output
                ), f"Expected debug to be unavailable, got {output!r}"
                _assert_charge_limit(cli, power_api, preset)
        finally:
            _set_debug_enabled(cli, True)
        with allure.step("Enable debug mode and apply the previously rejected preset"):
            cli.execute_command("power ch_limit debug")
            _assert_charge_limit(cli, power_api, "debug")

    @allure.title("CLI. Debug charge limit can be cleared through HTTP.")
    @pytest.mark.parametrize("preset", ["full", "limited"])
    def test_debug_charge_limit_cleared_over_http(
        self, persistent_cli_connection, power_api, web_session, web_base_url, preset
    ):
        cli = persistent_cli_connection
        with allure.step("Set debug through CLI and verify HTTP reports 30%"):
            cli.execute_command("power ch_limit debug")
            _assert_charge_limit(cli, power_api, "debug")
        with allure.step("Reject HTTP debug even when CLI debug mode is enabled"):
            response = web_session.post(
                f"{web_base_url}{CHARGING_ENDPOINT}", json={"charge_limit": "debug"}
            )
            assert (
                response.status_code == 400
            ), f"Expected 400, got {response.status_code}: {response.text}"
            _assert_charge_limit(cli, power_api, "debug")
        with allure.step(f"Leave debug through HTTP by selecting {preset}"):
            result = power_api.set_charging(ChargingSettings(charge_limit=preset))
            assert result.result == "OK", f"Setting {preset} returned {result}"
            _assert_charge_limit(cli, power_api, preset)
