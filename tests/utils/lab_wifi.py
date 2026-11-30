"""Temporary RouterOS access points for BusyBar integration tests."""

import base64
import os
import secrets
import ssl
from collections.abc import Iterator
from contextlib import contextmanager
from uuid import uuid4

import allure

from clients.api import StorageAPI, SystemAPI, WifiAPI
from clients.mikrotik import MikroTik
from utils.wifi_helpers import LabWifiNetwork, ensure_disconnected


REST_ENV = ("BSB_WIFI_REST_URL", "BSB_WIFI_REST_USER", "BSB_WIFI_REST_PASSWORD")
_PROFILE_PATH = "/ext/apps_data/wifi/settings.json"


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
    with router.create_access_point(
        name=f"bsb-wifi-rest-{suffix}",
        radio=os.getenv("BSB_WIFI_RADIO") or "wifi2",
        bridge=os.getenv("BSB_WIFI_BRIDGE") or "bsb-lab",
        ssid=ssid,
        passphrase=passphrase,
    ) as access_point:
        yield LabWifiNetwork(ssid, access_point.bssid, passphrase)


def _read_wifi_profile(wifi_api: WifiAPI) -> bytes | None:
    # The saved profile contains a passphrase. Avoid the raw API response attachment.
    response = wifi_api.session.get(
        f"{wifi_api.base_url}/api/storage/read", params={"path": _PROFILE_PATH},
    )
    # The storage API returns 400 for a missing file at this fixed, valid path.
    if response.status_code == 400:
        return None
    response.raise_for_status()
    return response.content


@contextmanager
def preserve_wifi_profile(wifi_api: WifiAPI) -> Iterator[None]:
    """Keep the saved boot-time profile while tests change the live connection."""
    transport = SystemAPI(wifi_api.session, wifi_api.base_url).get_transport().type
    assert transport == "usb", (
        f"Expected USB for BusyBar management at {wifi_api.base_url}, got {transport!r}"
    )
    original = _read_wifi_profile(wifi_api)
    try:
        yield
    finally:
        if _read_wifi_profile(wifi_api) != original:
            with allure.step("Restore the BusyBar saved Wi-Fi profile"):
                storage_api = StorageAPI(wifi_api.session, wifi_api.base_url)
                try:
                    ensure_disconnected(wifi_api, timeout=40)
                finally:
                    if original is not None:
                        storage_api.write(_PROFILE_PATH, original).raise_for_status()
                    elif _read_wifi_profile(wifi_api) is not None:
                        storage_api.remove_raw(_PROFILE_PATH).raise_for_status()
