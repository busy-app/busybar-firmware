"""
WiFi API client and Pydantic models.

Endpoints:
- GET /api/wifi/status
- GET /api/wifi/networks
- POST /api/wifi/connect
- POST /api/wifi/disconnect
"""

from __future__ import annotations

from typing import Literal

import allure
import requests
from pydantic import BaseModel, Field, field_validator

from .base import BaseAPI


# Matches the WifiSecurityMethod enum in the device's openapi.yaml.
# Keep this in sync with `components.schemas.WifiSecurityMethod`.
WifiSecurityMethod = Literal[
    "Open",
    "WPA",
    "WPA2",
    "WEP",
    "WPA/WPA2",
    "WPA3",
    "WPA2/WPA3",
    "Unsupported",
]


# A disconnect can wait behind the firmware's 30-second DHCP attempt.
WIFI_DISCONNECT_TIMEOUT_SECONDS = 40


# === Response Models ===


class WifiIpInfo(BaseModel):
    """IP configuration returned in wifi status.

    Matches the StatusResponse.ip_config shape in openapi.yaml: only
    `ip_method`, `ip_type`, `address` are emitted by the firmware. The
    legacy `gateway`/`netmask` fields are kept optional for backwards
    compatibility with older firmware that still returned them.
    """

    ip_method: Literal["dhcp", "static"] | None = None
    ip_type: Literal["ipv4", "ipv6"] | None = None
    address: str | None = None
    gateway: str | None = None
    netmask: str | None = None


class WifiStatusResponse(BaseModel):
    """Response from GET /api/wifi/status."""

    state: Literal[
        "unknown", "disconnected", "connected",
        "connecting", "disconnecting", "reconnecting"
    ]
    ssid: str | None = None
    bssid: str | None = None
    channel: int | None = None
    rssi: int | None = None
    security: WifiSecurityMethod | None = None
    ip_config: WifiIpInfo | None = None


class WifiNetwork(BaseModel):
    """Single WiFi network in scan results."""

    ssid: str
    rssi: int | None = None
    security: WifiSecurityMethod | None = None


class WifiNetworksResponse(BaseModel):
    """Response from GET /api/wifi/networks."""

    count: int
    networks: list[WifiNetwork]


class WifiResultResponse(BaseModel):
    """Generic WiFi operation result."""

    result: str

    @field_validator("result")
    @classmethod
    def validate_result(cls, v: str) -> str:
        """Validate result indicates success."""
        assert v, "Expected non-empty result"
        return v


# === Request Models ===


class WifiIpConfig(BaseModel):
    """IP configuration for WiFi connection."""

    ip_method: Literal["dhcp", "static"] = "dhcp"
    ip_address: str | None = Field(default=None, serialization_alias="address")
    gateway: str | None = None
    netmask: str | None = Field(default=None, serialization_alias="mask")
    dns: str | None = None


class WifiConnectRequest(BaseModel):
    """Request for POST /api/wifi/connect."""

    ssid: str
    password: str
    security: WifiSecurityMethod = "WPA2"
    ip_config: WifiIpConfig = WifiIpConfig()


# === API Client ===


class WifiAPI(BaseAPI):
    """
    WiFi API client.

    Endpoints:
    - GET /api/wifi/status - Get WiFi connection status
    - GET /api/wifi/networks - Scan for WiFi networks
    - POST /api/wifi/connect - Connect to a WiFi network
    - POST /api/wifi/disconnect - Disconnect from WiFi
    """

    def get_status(self) -> WifiStatusResponse:
        """Get WiFi connection status."""
        return self.get("/api/wifi/status", WifiStatusResponse)

    def get_networks(self, timeout: int = 30) -> WifiNetworksResponse:
        """Scan for available WiFi networks."""
        return self.get("/api/wifi/networks", WifiNetworksResponse, timeout=timeout)

    def connect(
        self,
        ssid: str,
        password: str,
        security: WifiSecurityMethod = "WPA2",
        ip_method: str = "dhcp",
        timeout: float = 30,
        *,
        ip_config: WifiIpConfig | None = None,
    ) -> requests.Response:
        """
        Connect to a WiFi network.

        Args:
            ssid: Network SSID
            password: Network password
            security: Security type (default WPA2)
            ip_method: IP configuration method (dhcp or static)
            timeout: Request timeout in seconds
            ip_config: Complete IP configuration, overriding ip_method when provided

        Returns:
            Raw response (may return 200 or 400 depending on network availability)
        """
        req = WifiConnectRequest(
            ssid=ssid,
            password=password,
            security=security,
            ip_config=ip_config if ip_config is not None else WifiIpConfig(ip_method=ip_method),
        )
        # The generic raw API client attaches the request body to Allure.
        with allure.step("POST /api/wifi/connect"):
            response = self.session.post(
                f"{self.base_url}/api/wifi/connect",
                json=req.model_dump(exclude_none=True, by_alias=True),
                timeout=timeout,
            )
            self._attach_response(response)
            return response

    def disconnect(self, timeout: float = WIFI_DISCONNECT_TIMEOUT_SECONDS) -> WifiResultResponse:
        """Disconnect from Wi-Fi and wait for the firmware reply."""
        return self.post("/api/wifi/disconnect", WifiResultResponse, data=b"", timeout=timeout)
