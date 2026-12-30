"""Charging presets, validation and agreement between HTTP API and CLI."""

import re
import time

import allure
import pytest

from clients.api import ChargingSettings, ChargingSettingsInfo, PowerAPI


CHARGING_ENDPOINT = "/api/power/charging"
CHARGE_LIMIT_PERCENT = {"full": 100, "limited": 80, "debug": 30}
POWER_INFO_TIMEOUT_SECONDS = 5
POWER_INFO_POLL_SECONDS = 0.25
USB_CONNECTED_MIN_MV = 4000
UI_INPUT_SETTLE_SECONDS = 0.25
NATIVE_APP_START_SECONDS = 0.5
LEARN_MORE_CYCLES = 3
BACK_CONTENT_OFFSET_BYTES = 16 * 80

pytestmark = [
    pytest.mark.frontend,
    pytest.mark.api,
    pytest.mark.bsb_metadata(
        suite="Contract",
        level="Component",
        intent="Product",
        interfaces=("Device API", "CLI"),
        transports=("LAN REST", "Telnet"),
    ),
    allure.epic("BusyBar & Local Control"),
    allure.feature("Device HTTP API"),
    allure.story("Power management"),
]


@pytest.fixture
def power_api(api_factory):
    return api_factory(PowerAPI)


def _expected_settings(preset):
    return ChargingSettingsInfo(
        charge_limit=preset, charge_limit_percent=CHARGE_LIMIT_PERCENT[preset]
    )


@pytest.fixture(autouse=True)
def charging_settings_guard(power_api):
    with allure.step("Read the original charging settings"):
        original = power_api.get_charging()
        if original.charge_limit == "debug":
            pytest.skip("The reserved debug preset cannot be restored through HTTP")
    try:
        yield original
    finally:
        with allure.step("Restore and verify the original charging settings"):
            result = power_api.set_charging(
                ChargingSettings(charge_limit=original.charge_limit)
            )
            assert result.result == "OK", f"Restoring settings returned {result}"
            restored = power_api.get_charging()
            assert restored == original, f"Expected {original}, restored {restored}"


@pytest.fixture
def known_charging_settings(power_api):
    with allure.step("Set a known preset before sending invalid data"):
        result = power_api.set_charging(ChargingSettings(charge_limit="limited"))
        assert result.result == "OK", f"Setting limited returned {result}"
        actual = power_api.get_charging()
        expected = _expected_settings("limited")
        assert actual == expected, f"Expected {expected}, got {actual}"
    return expected


def _assert_cli_preset(cli, preset):
    output = cli.execute_command("power ch_limit")
    expected = f"current value: {preset} ({CHARGE_LIMIT_PERCENT[preset]}%)"
    assert expected in output, f"Expected {expected!r}, got {output!r}"


def _wait_charger_state(cli, preset, enabled):
    deadline = time.monotonic() + POWER_INFO_TIMEOUT_SECONDS
    expected = {
        "enabled": str(int(enabled)),
        "level_limit": f"{CHARGE_LIMIT_PERCENT[preset]}%",
    }
    while True:
        output = cli.execute_command("power info")
        actual = dict(re.findall(r"charger\.(\w+)\s*:\s*(\S+)", output))
        if all(actual.get(key) == value for key, value in expected.items()):
            return
        assert (
            time.monotonic() < deadline
        ), f"Expected charger fields {expected}, got {actual}: {output!r}"
        time.sleep(POWER_INFO_POLL_SECONDS)


def _send_keys(input_api, *keys):
    for key in keys:
        response = input_api.send_key(key)
        assert (
            response.status_code == 200
        ), f"Input {key} returned {response.status_code}: {response.text}"
        # Input acknowledgement precedes asynchronous scene and focus changes.
        time.sleep(UI_INPUT_SETTLE_SECONDS)


def _wait_charging_settings(power_api, preset):
    expected = _expected_settings(preset)
    deadline = time.monotonic() + POWER_INFO_TIMEOUT_SECONDS
    while True:
        actual = power_api.get_charging()
        if actual == expected:
            return
        assert time.monotonic() < deadline, f"Expected {expected}, got {actual}"
        time.sleep(POWER_INFO_POLL_SECONDS)


@pytest.fixture
def charging_menu(power_api, fresh_cli_connection, input_api, busy_timer_stopped):
    power_api.set_charging(ChargingSettings(charge_limit="full"))
    try:
        fresh_cli_connection.execute_command("loader open system_settings")
        time.sleep(NATIVE_APP_START_SECONDS)
        # InputKeyUp moves to the next item in the native encoder menus.
        _send_keys(input_api, "ok", "up", "up", "ok")
        yield
    finally:
        fresh_cli_connection.execute_command("loader kill")


@allure.title("BSB API. Charging settings can be read without changing the preset.")
def test_get_charging_settings(power_api, charging_settings_guard):
    with allure.step("Read twice and verify both preset and percentage"):
        first = power_api.get_charging()
        second = power_api.get_charging()
        expected = _expected_settings(charging_settings_guard.charge_limit)
        assert first == second == expected == charging_settings_guard, (
            f"Expected {expected}, original={charging_settings_guard}, "
            f"first={first}, second={second}"
        )


@allure.title("BSB API. Charging presets round-trip with the corresponding percentage.")
@pytest.mark.parametrize("preset", ["full", "limited"])
def test_charging_settings_round_trip(power_api, preset):
    with allure.step(f"Set {preset} and verify the preset and percentage"):
        result = power_api.set_charging(ChargingSettings(charge_limit=preset))
        assert result.result == "OK", f"Setting {preset} returned {result}"
        actual = power_api.get_charging()
        expected = _expected_settings(preset)
        assert actual == expected, f"Expected {expected}, got {actual}"


@allure.title("BSB API. Charge limit can be enabled, disabled and set repeatedly.")
def test_charging_settings_transitions(power_api):
    for preset in ("full", "limited", "limited", "full", "full"):
        with allure.step(f"Apply and read back {preset}"):
            result = power_api.set_charging(ChargingSettings(charge_limit=preset))
            assert result.result == "OK", f"Setting {preset} returned {result}"
            actual = power_api.get_charging()
            expected = _expected_settings(preset)
            assert actual == expected, f"Expected {expected}, got {actual}"


@allure.title("BSB API. Invalid charging settings preserve the current preset.")
@pytest.mark.parametrize(
    "payload",
    [
        pytest.param({}, id="missing-limit"),
        pytest.param({"charge_limit": None}, id="null-limit"),
        pytest.param({"charge_limit": True}, id="true-limit"),
        pytest.param({"charge_limit": False}, id="false-limit"),
        pytest.param({"charge_limit": 80}, id="legacy-percent"),
        pytest.param({"charge_limit": 80.5}, id="fractional-percent"),
        pytest.param({"charge_limit": "80"}, id="string-percent"),
        pytest.param({"charge_limit": ""}, id="empty-string"),
        pytest.param({"charge_limit": []}, id="array-limit"),
        pytest.param({"charge_limit": {}}, id="object-limit"),
        pytest.param({"charge_limit": "debug"}, id="reserved-debug"),
        pytest.param({"charge_limit": "unknown"}, id="unknown-preset"),
        pytest.param({"charge_limit": "Limited"}, id="wrong-case"),
        pytest.param({"charge_limit": "limited "}, id="trailing-space"),
        pytest.param([], id="array-body"),
        pytest.param("limited", id="string-body"),
    ],
)
def test_invalid_charging_settings(
    power_api, known_charging_settings, web_session, web_base_url, payload
):
    with allure.step("Reject the invalid value and preserve the current preset"):
        response = web_session.post(f"{web_base_url}{CHARGING_ENDPOINT}", json=payload)
        actual = power_api.get_charging()
        assert (response.status_code, actual) == (400, known_charging_settings), (
            f"Expected 400 and unchanged settings for {payload!r}; "
            f"got {response.status_code}: {response.text}; "
            f"settings: {known_charging_settings} -> {actual}"
        )


@allure.title("BSB API. Charging settings and CLI report the same preset.")
@pytest.mark.parametrize("preset", ["full", "limited"])
def test_charging_settings_agree_with_cli(power_api, fresh_cli_connection, preset):
    opposite = "limited" if preset == "full" else "full"
    with allure.step("Set the opposite preset via HTTP and check the CLI"):
        power_api.set_charging(ChargingSettings(charge_limit=opposite))
        _assert_cli_preset(fresh_cli_connection, opposite)
    with allure.step(f"Set {preset} via CLI and check both interfaces"):
        fresh_cli_connection.execute_command(f"power ch_limit {preset}")
        actual = power_api.get_charging()
        expected = _expected_settings(preset)
        assert actual == expected, f"Expected {expected}, got {actual}"
        _assert_cli_preset(fresh_cli_connection, preset)


@allure.title("CLI. Invalid charge limit preserves the current preset.")
@pytest.mark.parametrize("argument", ["80", "Limited", "unknown"])
def test_invalid_cli_charging_settings(
    power_api, known_charging_settings, fresh_cli_connection, argument
):
    with allure.step(f"Reject CLI argument {argument!r} without changing settings"):
        output = fresh_cli_connection.execute_command(f"power ch_limit {argument}")
        assert "usage: power ch_limit" in output, f"Expected CLI usage, got {output!r}"
        actual = power_api.get_charging()
        assert (
            actual == known_charging_settings
        ), f"Invalid CLI argument changed {known_charging_settings} to {actual}: {output!r}"


@allure.title("BSB API. Limited stops the charger above 80% and full enables it again.")
def test_charge_limit_controls_charger(power_api, system_api, fresh_cli_connection):
    status = system_api.get_power_status()
    if status.usb_voltage < USB_CONNECTED_MIN_MV:
        pytest.skip(f"A USB connection is required, got {status}")
    if status.battery_charge <= CHARGE_LIMIT_PERCENT["limited"]:
        pytest.skip(f"Battery must be above the limited preset, got {status}")
    for preset, enabled in (("full", True), ("limited", False), ("full", True)):
        with allure.step(f"Set {preset} and wait for charger.enabled={enabled}"):
            power_api.set_charging(ChargingSettings(charge_limit=preset))
            _wait_charger_state(fresh_cli_connection, preset, enabled)


@allure.title("BSB UI. Charge limit remains editable after leaving Learn more.")
def test_charge_limit_ui_survives_learn_more(
    charging_menu,
    power_api,
    system_api,
    fresh_cli_connection,
    input_api,
    streaming_api,
):
    initial_boot = system_api.get_system_status().boot_time
    for index in range(LEARN_MORE_CYCLES):
        preset = "limited" if index % 2 == 0 else "full"
        direction = "up" if preset == "limited" else "down"
        with allure.step(f"Set {preset} in the UI and verify HTTP and CLI readback"):
            _send_keys(input_api, "ok", direction, "ok")
            _wait_charging_settings(power_api, preset)
            _assert_cli_preset(fresh_cli_connection, preset)
        with allure.step("Open Learn more and return to the charge limit menu"):
            _send_keys(input_api, "up")
            menu = streaming_api.back_frame()
            _send_keys(input_api, "ok")
            information = streaming_api.back_frame()
            menu.attach(f"Charge limit menu, cycle {index + 1}")
            information.attach(f"Charge limit information, cycle {index + 1}")
            # Exclude the status bar: battery and connection icons can change.
            assert (
                information.raw[BACK_CONTENT_OFFSET_BYTES:]
                != menu.raw[BACK_CONTENT_OFFSET_BYTES:]
            ), f"Learn more did not replace the menu: {information.digest()}"
            _send_keys(input_api, "back")
            _wait_charging_settings(power_api, preset)
            current_boot = system_api.get_system_status().boot_time
            assert (
                current_boot == initial_boot
            ), f"Learn more rebooted the device: {initial_boot} -> {current_boot}"
