"""Temporary RouterOS access points for BusyBar integration tests."""

import base64
import json
import logging
import os
import secrets
import ssl
from collections.abc import Iterator
from contextlib import contextmanager
from uuid import uuid4

import allure
import requests

from clients.api import StorageAPI, SystemAPI, WifiAPI, WifiIpConfig, WifiStatusResponse
from clients.mikrotik import MikroTik
from utils.wifi_helpers import LabWifiNetwork, ensure_disconnected


logger = logging.getLogger(__name__)

REST_ENV = ("BSB_WIFI_REST_URL", "BSB_WIFI_REST_USER", "BSB_WIFI_REST_PASSWORD")
_PROFILE_DIR = "/ext/apps_data/wifi"
_PROFILE_NAME = "settings.json"
_PROFILE_PATH = f"{_PROFILE_DIR}/{_PROFILE_NAME}"
_RECONNECT_TIMEOUT_SECONDS = 45
_ONLINE_STATES = ("connected", "connecting", "reconnecting")
# Saved profile security names mapped to the HTTP API names.
_PROFILE_SECURITY = {
    "open": "Open", "wpa": "WPA", "wpa2": "WPA2", "wep": "WEP",
    "wpa_wpa2_mixed": "WPA/WPA2", "wpa3": "WPA3", "wpa3_transition": "WPA2/WPA3",
}


def open_wifi_router() -> MikroTik:
    url, username, password = (os.environ[name] for name in REST_ENV)
    ca_b64 = os.getenv("BSB_WIFI_REST_CA_B64")
    verify = True
    if ca_b64:
        ca_pem = base64.b64decode(ca_b64, validate=True).decode("ascii")
        verify = ssl.create_default_context(cadata=ca_pem)
    return MikroTik(url, username=username, password=password, verify=verify)


@contextmanager
def temporary_wifi_network(router: MikroTik) -> Iterator[LabWifiNetwork]:
    suffix = uuid4().hex[:12]
    ssid = f"BSB-{suffix}"
    passphrase = secrets.token_urlsafe(18)
    with router.leased(), router.create_access_point(
        name=f"bsb-wifi-rest-{suffix}",
        radio=os.getenv("BSB_WIFI_RADIO") or "wifi2",
        bridge=os.getenv("BSB_WIFI_BRIDGE") or "bsb-lab",
        ssid=ssid,
        passphrase=passphrase,
    ) as access_point:
        yield LabWifiNetwork(ssid, access_point.bssid, passphrase)


def _storage_names(wifi_api: WifiAPI, path: str) -> set[str] | None:
    """List a directory, or return None when the device rejects the path."""
    response = wifi_api.session.get(f"{wifi_api.base_url}/api/storage/list", params={"path": path})
    if response.status_code == 400:
        return None
    response.raise_for_status()
    return {item["name"] for item in response.json()["list"]}


def _read_wifi_profile(wifi_api: WifiAPI) -> bytes | None:
    # The saved profile contains a passphrase. Avoid the raw API response attachment.
    response = wifi_api.session.get(
        f"{wifi_api.base_url}/api/storage/read", params={"path": _PROFILE_PATH},
    )
    if response.status_code != 400:
        response.raise_for_status()
        return response.content

    # The storage API answers 400 both for a missing file and for any other
    # failure. Treat the profile as absent only when a listing confirms it,
    # so a transient error can never lead teardown to delete a real profile.
    for directory, entry in (
        (_PROFILE_DIR, _PROFILE_NAME),
        ("/ext/apps_data", "wifi"),
        ("/ext", "apps_data"),
    ):
        names = _storage_names(wifi_api, directory)
        if names is not None:
            if entry not in names:
                return None
            break
    raise RuntimeError(f"Could not confirm that {_PROFILE_PATH} is absent after HTTP 400")


def _find_credentials(node: object) -> dict | None:
    if isinstance(node, dict):
        if isinstance(node.get("ssid"), str):
            return node
        for child in node.values():
            found = _find_credentials(child)
            if found is not None:
                return found
    return None


def _saved_ip_config(settings: dict) -> WifiIpConfig:
    values = settings.get("values", settings)
    config = values.get("ip_config") if isinstance(values, dict) else None
    if not isinstance(config, dict) or config.get("management") != "static":
        return WifiIpConfig()

    ipv4 = config.get("ipv4")
    if config.get("type", "v4") != "v4" or not isinstance(ipv4, dict):
        raise ValueError("Saved Wi-Fi profile has no static IPv4 configuration")
    return WifiIpConfig(
        ip_method="static",
        ip_address=ipv4["address"],
        netmask=ipv4["mask"],
        gateway=ipv4["gateway"],
    )


def _rejoin_saved_network(wifi_api: WifiAPI, profile: bytes) -> None:
    """Best effort: put the live link back on the network the DUT started on."""
    try:
        settings = json.loads(profile)
    except ValueError:
        logger.warning("Saved Wi-Fi profile is not JSON; the DUT stays disconnected until reboot")
        return
    credentials = _find_credentials(settings)
    security = _PROFILE_SECURITY.get((credentials or {}).get("security"))
    if not credentials or not credentials["ssid"] or security is None:
        logger.warning("Saved Wi-Fi profile has no usable network; the DUT stays disconnected")
        return
    try:
        ip_config = _saved_ip_config(settings)
    except (KeyError, ValueError):
        logger.warning("Saved Wi-Fi profile has invalid static IPv4 settings; the DUT stays disconnected")
        return
    try:
        response = wifi_api.connect(
            credentials["ssid"],
            credentials.get("passphrase", ""),
            security=security,
            timeout=_RECONNECT_TIMEOUT_SECONDS,
            ip_config=ip_config,
        )
    except requests.RequestException as error:
        logger.warning("Could not rejoin the saved Wi-Fi network: %s", type(error).__name__)
        return
    if response.status_code != 200:
        logger.warning("Rejoining the saved Wi-Fi network returned HTTP %s", response.status_code)


def _profile_differs(wifi_api: WifiAPI, original: bytes | None) -> bool:
    """Compare the saved profile with the original; an unreadable profile counts as changed."""
    try:
        return _read_wifi_profile(wifi_api) != original
    except (requests.RequestException, RuntimeError) as error:
        # The temporary AP is removed after this fixture, so restore regardless.
        logger.warning("Could not read the saved Wi-Fi profile: %s", type(error).__name__)
        return True


def _remove_test_profile(wifi_api: WifiAPI, storage_api: StorageAPI) -> None:
    """Remove the profile the tests created on a DUT that started without one."""
    response = storage_api.remove_raw(_PROFILE_PATH)
    if response.status_code == 400 and _read_wifi_profile(wifi_api) is None:
        return
    response.raise_for_status()


def _same_live_connection(initial: WifiStatusResponse, current: WifiStatusResponse) -> bool:
    if current.state != "connected" or not current.ssid or current.ssid != initial.ssid:
        return False
    if initial.ip_config is None or current.ip_config is None:
        return True
    if initial.ip_config.ip_method != current.ip_config.ip_method:
        return False
    return (
        initial.ip_config.ip_method != "static"
        or initial.ip_config.address == current.ip_config.address
    )


@contextmanager
def preserve_wifi_profile(wifi_api: WifiAPI) -> Iterator[None]:
    """Restore the saved boot profile and live connection after the tests."""
    transport = SystemAPI(wifi_api.session, wifi_api.base_url).get_transport().type
    assert transport == "usb", (
        f"Expected USB for BusyBar management at {wifi_api.base_url}, got {transport!r}"
    )
    original = _read_wifi_profile(wifi_api)
    initial_status = wifi_api.get_status()
    was_online = initial_status.state in _ONLINE_STATES
    try:
        yield
    finally:
        with allure.step("Restore the BusyBar Wi-Fi connection and saved profile"):
            restore_profile = _profile_differs(wifi_api, original)
            try:
                status = wifi_api.get_status()
                restore_connection = (
                    not _same_live_connection(initial_status, status)
                    if was_online
                    else status.state in _ONLINE_STATES
                )
                if restore_connection:
                    # Connecting and disconnecting can both rewrite the profile.
                    restore_profile = True
                    ensure_disconnected(wifi_api, initial_status=status)
                    if original is not None and was_online:
                        _rejoin_saved_network(wifi_api, original)
            finally:
                if restore_profile:
                    storage_api = StorageAPI(wifi_api.session, wifi_api.base_url)
                    if original is not None:
                        storage_api.write(_PROFILE_PATH, original).raise_for_status()
                    else:
                        _remove_test_profile(wifi_api, storage_api)
