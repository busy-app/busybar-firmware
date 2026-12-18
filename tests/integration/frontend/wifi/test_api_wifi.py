import hashlib
import json
import re
import time
import uuid
from time import sleep

import allure
import pytest
import requests

from clients.api import SettingsAPI, WifiAPI
from utils.wait import wait_for
from utils.wifi_helpers import (
    connect_to_test_network_or_fail,
    ensure_disconnected,
    fetch_over_wifi_with_recovery,
    wait_for_wifi_state,
)


pytestmark = [
    pytest.mark.bsb_metadata(
        suite="Integration",
        level="Integration",
        intent="Product",
        interfaces=("Device API",),
        transports=("LAN REST",),
        hardware=("BusyBar", "Wi-Fi AP"),
    ),
]


_WIFI_API_ACCESS_KEY = "12345678"


def wifi_get(
    web_session: requests.Session,
    base_url: str,
    endpoint: str,
    token: str | None = None,
) -> requests.Response:
    url = f"{base_url}{endpoint}"
    headers = {
        "User-Agent": "BSB-AutoTest/1.0",
        "Accept": "application/json",
    }
    if token is not None:
        headers["X-API-Token"] = token

    response = web_session.get(url, headers=headers, timeout=10)
    body = response.text

    allure.attach(
        json.dumps(
            {
                "endpoint": endpoint,
                "status_code": response.status_code,
                "token_present": token is not None,
                "body": body,
            },
            indent=2,
        ),
        name=f"WiFi GET {endpoint}",
        attachment_type=allure.attachment_type.JSON,
    )
    return response


@allure.epic("BusyBar & Local Control")
@allure.feature("Wi-Fi")
@allure.story("Connection lifecycle")
class TestWifiAPI:
    """Test cases for WiFi API endpoints"""

    @allure.title("GET /api/wifi/status")
    @pytest.mark.api
    @pytest.mark.frontend
    def test_api_wifi_status(self, wifi_api: WifiAPI, test_wifi_network):
        """Test GET /api/wifi/status endpoint"""
        with allure.step("Check initial WiFi status"):
            initial_status = wifi_api.get_status()
            allure.attach(
                json.dumps({"state": initial_status.state}, indent=2),
                name="Initial WiFi Status",
                attachment_type=allure.attachment_type.JSON
            )

        with allure.step("Disconnect first (force a known starting state)"):
            ensure_disconnected(wifi_api, initial_status=initial_status)

        with allure.step("Connect to test network"):
            connect_to_test_network_or_fail(wifi_api, test_wifi_network)

    @allure.title("GET /api/wifi/networks")
    @pytest.mark.api
    @pytest.mark.frontend
    @pytest.mark.regression
    def test_api_wifi_networks(self, wifi_api: WifiAPI, test_wifi_network):
        """Test GET /api/wifi/networks endpoint"""
        ensure_disconnected(wifi_api)
        response = wait_for(
            f"test SSID {test_wifi_network.ssid!r} to appear in a scan",
            lambda: wifi_api.get_networks(timeout=10),
            lambda scan: any(network.ssid == test_wifi_network.ssid for network in scan.networks),
            timeout=20,
        )
        assert response.count > 0, f"Expected a non-empty scan, got {response!r}"

    @allure.title("POST /api/wifi/connect")
    @pytest.mark.api
    @pytest.mark.frontend
    @pytest.mark.regression
    @pytest.mark.usefixtures("test_wifi_network")
    def test_api_wifi_connect_invalid(self, wifi_api: WifiAPI):
        """Test POST /api/wifi/connect with an absent SSID."""
        ensure_disconnected(wifi_api)
        response = wifi_api.connect(
            ssid=f"BSB-missing-{uuid.uuid4().hex[:12]}",
            password="wrongpassword",
            timeout=30,
        )

        assert response.status_code == 400, (
            f"Expected a connection to an absent SSID to return 400, got HTTP {response.status_code}"
        )

    @allure.title("POST /api/wifi/disconnect")
    @pytest.mark.api
    @pytest.mark.frontend
    @pytest.mark.regression
    def test_api_wifi_disconnect(self, wifi_api: WifiAPI, connected_test_wifi):
        """Test POST /api/wifi/disconnect endpoint"""
        wifi_api.disconnect()
        wait_for_wifi_state(wifi_api, ["disconnected"], timeout=20)

    @allure.title("Switch between the lab network and a temporary Wi-Fi AP")
    @pytest.mark.api
    @pytest.mark.frontend
    @pytest.mark.regression
    @pytest.mark.usefixtures("connected_test_wifi")
    def test_api_wifi_switch_networks(self, wifi_api, test_wifi_network, temporary_test_wifi_network):
        with allure.step(f"Switch to temporary AP {temporary_test_wifi_network.ssid!r}"):
            connect_to_test_network_or_fail(wifi_api, temporary_test_wifi_network)
        with allure.step(f"Switch back to {test_wifi_network.ssid!r}"):
            connect_to_test_network_or_fail(wifi_api, test_wifi_network)

    @allure.title("WiFi regression: access key auth works over Wi-Fi API")
    @pytest.mark.api
    @pytest.mark.frontend
    @pytest.mark.regression
    def test_api_wifi_access_key_after_connect(
        self,
        settings_api: SettingsAPI,
        web_session: requests.Session,
        wifi_external_base_url: str,
    ):
        original_access = settings_api.get_access()

        try:
            with allure.step("Require access key for HTTP API over Wi-Fi"):
                settings_api.set_access("key", _WIFI_API_ACCESS_KEY)
                verify = settings_api.get_access()
                assert verify.mode == "key"
                assert verify.key_valid is True

            with allure.step("Reject protected API without or with wrong key"):
                assert (
                    wifi_get(web_session, wifi_external_base_url, "/api/status").status_code
                    == 403
                )
                assert (
                    wifi_get(
                        web_session,
                        wifi_external_base_url,
                        "/api/status",
                        token="00000000",
                    ).status_code
                    == 403
                )

            with allure.step("Allow protected API with valid key"):
                assert (
                    wifi_get(
                        web_session,
                        wifi_external_base_url,
                        "/api/status",
                        token=_WIFI_API_ACCESS_KEY,
                    ).status_code
                    == 200
                )
                status = wifi_get(
                    web_session,
                    wifi_external_base_url,
                    "/api/wifi/status",
                    token=_WIFI_API_ACCESS_KEY,
                )
                assert status.status_code == 200
                assert status.json()["state"] == "connected"
        finally:
            if original_access.mode == "key":
                settings_api.set_access("key", _WIFI_API_ACCESS_KEY)
            else:
                settings_api.set_access(original_access.mode)

    @allure.title("WiFi regression: connect → disconnect → scan x3")
    @pytest.mark.api
    @pytest.mark.frontend
    @pytest.mark.regression
    def test_api_wifi_connect_disconnect_then_repeated_scan(
        self, wifi_api: WifiAPI, test_wifi_network,
    ):
        """Reproduces the UI flow: connect, disconnect, then repeatedly press
        'Select network' (= GET /api/wifi/networks).

        The firmware should remain responsive across multiple back-to-back
        scans following a disconnect — historically this path has wedged the
        device for a couple of minutes.
        """
        with allure.step("Connect to test network"):
            ensure_disconnected(wifi_api)
            connect_to_test_network_or_fail(wifi_api, test_wifi_network)

        with allure.step("Disconnect"):
            wifi_api.disconnect()
            wait_for_wifi_state(wifi_api, ["disconnected"], timeout=30)

        scan_attempts = 3
        scan_pause = 5
        for attempt in range(1, scan_attempts + 1):
            with allure.step(f"Scan attempt {attempt}/{scan_attempts}"):
                t0 = time.time()
                response = wifi_api.get_networks(timeout=60)
                elapsed = time.time() - t0

                allure.attach(
                    json.dumps(
                        {
                            "attempt": attempt,
                            "elapsed_s": round(elapsed, 2),
                            "count": response.count,
                            "ssids": [n.ssid for n in response.networks],
                        },
                        indent=2,
                    ),
                    name=f"Scan #{attempt}",
                    attachment_type=allure.attachment_type.JSON,
                )

                assert isinstance(response.networks, list), (
                    f"Scan #{attempt}: expected list, got {type(response.networks)}"
                )
                assert response.count >= 0, (
                    f"Scan #{attempt}: negative count {response.count}"
                )

                state_after = wifi_api.get_status().state
                assert state_after == "disconnected", (
                    f"Scan #{attempt} flipped state to {state_after!r}"
                )

            if attempt < scan_attempts:
                sleep(scan_pause)


@allure.epic("BusyBar & Local Control")
@allure.feature("Wi-Fi")
@allure.story("Wi-Fi / fetch")
class TestWifiFetch:
    """`fetch` CLI downloads a URL into device storage over the Wi-Fi link."""

    _UPDATE_DIR = "https://update.busy.app/busybar-firmware/directory.json"

    @allure.title("GET /api/wifi/status reports connected state with IP")
    @pytest.mark.frontend
    @pytest.mark.regression
    def test_wifi_status_after_connect(self, wifi_api, test_wifi_network, connected_test_wifi):
        with allure.step("Read Wi-Fi status after connecting to the lab network"):
            status = wifi_api.get_status()
            assert test_wifi_network.matches(status), (
                f"Expected a connected link to {test_wifi_network.ssid!r}, got {status!r}"
            )
            assert status.ip_config == connected_test_wifi.ip_config, (
                f"Expected Wi-Fi address to stay at {connected_test_wifi.ip_config!r}, "
                f"got {status.ip_config!r}"
            )

    @allure.title("CLI. fetch completes over HTTPS with bounded Wi-Fi recovery")
    @pytest.mark.cli
    @pytest.mark.frontend
    @pytest.mark.external_service
    @pytest.mark.regression
    def test_cli_fetch_smoke(
        self, persistent_cli_connection, wifi_api, test_wifi_network, connected_test_wifi,
    ):
        result = fetch_over_wifi_with_recovery(
            persistent_cli_connection,
            wifi_api,
            self._UPDATE_DIR,
            network=test_wifi_network,
        )
        with allure.step("Verify Fetch completed after Wi-Fi became usable"):
            assert (
                "Downloaded: 100%" in result.output
            ), f"Fetch attempts={result.attempt_count}, output={result.output!r}"

    @allure.title("CLI. fetch + storage md5 matches runner-side md5")
    @pytest.mark.cli
    @pytest.mark.frontend
    @pytest.mark.regression
    @pytest.mark.external_service
    def test_cli_fetch_md5_matches(
        self,
        persistent_cli_connection,
        connected_test_wifi,
        web_session: requests.Session,
    ):
        directory = web_session.get(self._UPDATE_DIR, timeout=10).json()
        url = next(
            f["url"]
            for ch in directory["channels"]
            for v in ch["versions"]
            for f in v["files"]
            if f["url"].endswith(".bin")
        )
        expected_md5 = hashlib.md5(
            web_session.get(url, timeout=120).content
        ).hexdigest()

        path = f"/ext/_test_fetch_{uuid.uuid4().hex[:8]}.bin"
        try:
            out = persistent_cli_connection.execute_command(
                f"fetch {url} -o {path}", timeout=300, slow_command=True,
            )
            assert "Downloaded: 100%" in out, out

            md5_out = persistent_cli_connection.execute_command(
                f"storage md5 {path}", timeout=60, slow_command=True,
            )
            match = re.search(r"\b([0-9a-f]{32})\b", md5_out)
            assert match, f"no md5 in `storage md5` output:\n{md5_out}"
            assert match.group(1) == expected_md5, (
                f"md5 mismatch: device={match.group(1)} runner={expected_md5}"
            )
        finally:
            persistent_cli_connection.execute_command(f"storage remove {path}")
