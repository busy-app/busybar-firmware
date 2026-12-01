"""Charging settings API checks with restoration after every test."""

import allure
import pytest

from clients.api import ChargingSettings, PowerAPI


CHARGING_ENDPOINT = "/api/power/charging"
CHARGE_LIMIT_TEST_PERCENT = 80

pytestmark = [
    pytest.mark.frontend,
    pytest.mark.api,
    pytest.mark.bsb_metadata(
        suite="Contract",
        level="Component",
        intent="Product",
        interfaces=("Device API",),
        transports=("LAN REST",),
    ),
    allure.epic("BusyBar & Local Control"),
    allure.feature("Device HTTP API"),
    allure.story("Power management"),
]


@pytest.fixture
def power_api(api_factory):
    return api_factory(PowerAPI)


@pytest.fixture(autouse=True)
def charging_settings_guard(power_api):
    with allure.step("Read the original charging settings"):
        original = power_api.get_charging()
    try:
        yield original
    finally:
        with allure.step("Restore and verify the original charging settings"):
            result = power_api.set_charging(original)
            assert result.result == "OK", f"Restoring settings returned {result}"
            restored = power_api.get_charging()
            assert (
                restored == original
            ), f"Charging settings were not restored: {restored}, expected {original}"


@pytest.fixture
def known_charging_settings(power_api):
    settings = ChargingSettings(charge_limit=CHARGE_LIMIT_TEST_PERCENT)
    with allure.step("Set a known charge limit before sending invalid data"):
        result = power_api.set_charging(settings)
        assert result.result == "OK", f"Setting {settings} returned {result}"
        actual = power_api.get_charging()
        assert actual == settings, f"Expected {settings}, got {actual}"
    return settings


@allure.title("Charging settings can be read without changing the charge limit")
def test_get_charging_settings(power_api, charging_settings_guard):
    with allure.step("Read twice and compare with the original charging settings"):
        first = power_api.get_charging()
        second = power_api.get_charging()
        assert first == second == charging_settings_guard, (
            f"GET changed charging settings: original={charging_settings_guard}, "
            f"first={first}, second={second}"
        )


@allure.title("Charging settings round-trip at and near the allowed boundaries")
@pytest.mark.parametrize(
    "charge_limit",
    [60, 61, CHARGE_LIMIT_TEST_PERCENT, 99, 100],
    ids=["minimum", "above-minimum", "80-percent", "below-maximum", "maximum"],
)
def test_charging_settings_round_trip(power_api, charge_limit):
    settings = ChargingSettings(charge_limit=charge_limit)
    with allure.step(f"Set the charge limit to {charge_limit}% and verify readback"):
        result = power_api.set_charging(settings)
        assert result.result == "OK", f"Setting {settings} returned {result}"
        actual = power_api.get_charging()
        assert actual == settings, f"Expected {settings}, got {actual}"


@allure.title("Charge limit can be raised, lowered and set repeatedly")
def test_charging_settings_transitions(power_api):
    for charge_limit in (80, 60, 100, 100, 80):
        settings = ChargingSettings(charge_limit=charge_limit)
        with allure.step(f"Apply and read back a {charge_limit}% charge limit"):
            result = power_api.set_charging(settings)
            assert result.result == "OK", f"Setting {settings} returned {result}"
            actual = power_api.get_charging()
            assert actual == settings, f"Expected {settings}, got {actual}"


@allure.title(
    "Invalid charging settings are rejected without changing the charge limit"
)
@pytest.mark.parametrize(
    "payload",
    [
        pytest.param({}, id="missing-limit"),
        pytest.param({"charge_limit": None}, id="null-limit"),
        pytest.param({"charge_limit": True}, id="true-limit"),
        pytest.param({"charge_limit": False}, id="false-limit"),
        pytest.param({"charge_limit": "80"}, id="string-limit"),
        pytest.param({"charge_limit": ""}, id="empty-string-limit"),
        pytest.param({"charge_limit": []}, id="array-limit"),
        pytest.param({"charge_limit": {}}, id="object-limit"),
        pytest.param({"charge_limit": -1}, id="negative-limit"),
        pytest.param({"charge_limit": 0}, id="zero-limit"),
        pytest.param({"charge_limit": 59}, id="below-minimum"),
        pytest.param({"charge_limit": 59.9}, id="fraction-below-minimum"),
        pytest.param({"charge_limit": 101}, id="above-maximum"),
        pytest.param({"charge_limit": 100.9}, id="fraction-above-maximum"),
    ],
)
def test_invalid_charging_settings(
    power_api, known_charging_settings, web_session, web_base_url, payload
):
    with allure.step("Reject the invalid value and preserve the current charge limit"):
        response = web_session.post(f"{web_base_url}{CHARGING_ENDPOINT}", json=payload)
        actual = power_api.get_charging()
        assert (response.status_code, actual) == (400, known_charging_settings), (
            f"Expected 400 and unchanged settings for {payload!r}; "
            f"got {response.status_code}: {response.text}; "
            f"settings: {known_charging_settings} -> {actual}"
        )
