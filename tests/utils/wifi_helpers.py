"""Shared Wi-Fi lifecycle and Fetch recovery helpers for hardware tests."""

from __future__ import annotations

import json
import logging
import time
import uuid
from dataclasses import asdict, dataclass, field
from ipaddress import IPv4Address, IPv4Interface, ip_interface
from typing import Any
from urllib.parse import urlsplit

import allure
from requests.exceptions import ReadTimeout

from clients.api import APIError, WifiAPI, WifiStatusResponse
from clients.api.wifi import WIFI_DISCONNECT_TIMEOUT_SECONDS, WifiSecurityMethod
from clients.cli import SimpleCLIConnection
from utils.wait import wait_for, wait_for_stable


WIFI_LINK_STABLE_SAMPLES = 3
WIFI_LINK_POLL_INTERVAL_SECONDS = 0.5
WIFI_DISCONNECT_ACK_TIMEOUT_SECONDS = 5
FETCH_NETWORK_ATTEMPTS = 2
FETCH_RECOVERY_TIMEOUT_SECONDS = 100.0
FETCH_ATTEMPT_TIMEOUT_SECONDS = 25.0
FETCH_LINK_TIMEOUT_SECONDS = 10.0
FETCH_CLEANUP_TIMEOUT_SECONDS = 5.0
FETCH_DISCONNECT_TIMEOUT_SECONDS = 8
# The firmware may spend up to 30 seconds waiting for DHCP in wifi_net_up().
FETCH_RECONNECT_TIMEOUT_SECONDS = 40.0
FETCH_TRANSIENT_NETWORK_ERRORS = (
    "Error: DNS error",
    "Error: Inactivity timeout",
)

logger = logging.getLogger(__name__)


@dataclass(frozen=True)
class FetchAttemptDiagnostic:
    """One Fetch attempt plus enough context to investigate a retry."""

    attempt: int
    wifi: dict[str, Any]
    fetch_timeout_seconds: float
    fetch_output: str
    fetch_error: str | None
    cleanup_output: str
    cleanup_error: str | None
    recovery_action: str | None


@dataclass(frozen=True)
class FetchRecoveryResult:
    """Successful Fetch output and all attempts that led to it."""

    output: str
    attempts: tuple[FetchAttemptDiagnostic, ...]

    @property
    def attempt_count(self) -> int:
        return len(self.attempts)


class FetchRecoveryError(AssertionError):
    """Fetch did not recover within its explicit attempts/time budget."""

    def __init__(
        self,
        message: str,
        attempts: list[FetchAttemptDiagnostic],
    ) -> None:
        self.attempts = tuple(attempts)
        super().__init__(message)


@dataclass(frozen=True)
class LabWifiNetwork:
    ssid: str
    bssid: str | None
    passphrase: str = field(repr=False)
    security: WifiSecurityMethod = "WPA2"

    def matches(self, status: WifiStatusResponse) -> bool:
        return (
            status.state == "connected"
            and status.ssid == self.ssid
            and (self.bssid is None or (status.bssid or "").lower() == self.bssid)
        )


def wait_for_wifi_state(
    wifi_api: WifiAPI,
    states: list[str],
    timeout: float = 20,
) -> str:
    """Poll Wi-Fi status until it matches one of the expected states."""
    status = wait_for(
        f"Wi-Fi state to become one of {states!r}",
        wifi_api.get_status,
        lambda value: value.state in states,
        timeout=timeout,
        interval=1,
    )
    return status.state


def _usable_ipv4_address(status: WifiStatusResponse) -> IPv4Address | None:
    ip_config = status.ip_config
    if not ip_config or not ip_config.address:
        return None

    try:
        parsed = ip_interface(ip_config.address)
    except ValueError:
        return None

    if not isinstance(parsed, IPv4Interface) or parsed.ip.is_unspecified:
        return None
    return parsed.ip


def wait_for_wifi_link_stable(
    wifi_api: WifiAPI,
    timeout: float = 30,
    *,
    network: LabWifiNetwork,
) -> WifiStatusResponse:
    """Wait for the expected network and a stable usable IPv4 address."""
    target = f"{network.ssid!r} ({network.bssid})" if network.bssid else repr(network.ssid)
    return wait_for_stable(
        f"Wi-Fi link to {target} with a stable IPv4 address",
        wifi_api.get_status,
        _usable_ipv4_address,
        predicate=lambda status: network.matches(status) and _usable_ipv4_address(status) is not None,
        stable_samples=WIFI_LINK_STABLE_SAMPLES,
        timeout=timeout,
        interval=WIFI_LINK_POLL_INTERVAL_SECONDS,
    )


def ensure_disconnected(
    wifi_api: WifiAPI,
    timeout: float = WIFI_DISCONNECT_TIMEOUT_SECONDS,
    *,
    initial_status: WifiStatusResponse | None = None,
) -> None:
    """Bring the device into the disconnected state, tolerating transitions."""
    status = initial_status if initial_status is not None else wifi_api.get_status()
    if status.state == "disconnected":
        return

    assert timeout > 0, "Wi-Fi disconnect budget expired before sending the request"
    disconnect_error = None
    try:
        # A timed-out POST may still be in progress. Poll instead of sending it again.
        wifi_api.disconnect(timeout=min(WIFI_DISCONNECT_ACK_TIMEOUT_SECONDS, timeout))
    except (APIError, ReadTimeout) as error:
        disconnect_error = (
            f"HTTP {error.status_code}: {error.response.text.strip() or '(empty body)'}"
            if isinstance(error, APIError)
            else str(error)
        )
        logger.warning("Wi-Fi disconnect returned %s; waiting for state convergence", disconnect_error)

    try:
        wait_for_wifi_state(wifi_api, ["disconnected"], timeout=timeout)
    except AssertionError as error:
        if disconnect_error is None:
            raise
        raise AssertionError(f"{error}; disconnect request returned {disconnect_error}") from error


def connect_to_test_network_or_fail(
    wifi_api: WifiAPI,
    network: LabWifiNetwork,
    timeout: float = 75,
) -> WifiStatusResponse:
    """Join the requested network and confirm its identity and DHCP link."""
    deadline = time.monotonic() + timeout
    status = wait_for(
        "Wi-Fi service to initialize",
        wifi_api.get_status,
        lambda value: value.state != "unknown",
        timeout=min(10, timeout),
        interval=WIFI_LINK_POLL_INTERVAL_SECONDS,
    )
    if not network.matches(status):
        ensure_disconnected(
            wifi_api,
            timeout=min(WIFI_DISCONNECT_TIMEOUT_SECONDS, deadline - time.monotonic()),
            initial_status=status,
        )
        remaining = deadline - time.monotonic()
        assert remaining > 0, f"Wi-Fi connect budget expired before joining {network.ssid!r}"
        response = wifi_api.connect(network.ssid, network.passphrase, security=network.security, timeout=remaining)
        already_connected = (
            response.status_code == 400 and "already connected" in response.text.lower()
        )
        assert response.status_code == 200 or already_connected, (
            f"POST /api/wifi/connect to {network.ssid!r} returned HTTP {response.status_code}: "
            f"{response.text.strip() or '(empty body)'}"
        )

    remaining = deadline - time.monotonic()
    assert remaining > 0, (
        f"The {timeout:.1f}s Wi-Fi connect budget expired before validating the link to {network.ssid!r}"
    )
    return wait_for_wifi_link_stable(wifi_api, timeout=remaining, network=network)


def wifi_external_url(status: WifiStatusResponse, web_base_url: str) -> str:
    """Build the external HTTP URL from a verified Wi-Fi link."""
    address = _usable_ipv4_address(status)
    assert address and not address.is_loopback and str(address) != urlsplit(web_base_url).hostname, (
        f"Expected a Wi-Fi address separate from {web_base_url}, got {address!r}"
    )
    return f"http://{address}"


def _attempts_json(attempts: list[FetchAttemptDiagnostic]) -> str:
    return json.dumps([asdict(attempt) for attempt in attempts], indent=2)


def fetch_over_wifi_with_recovery(
    cli: SimpleCLIConnection,
    wifi_api: WifiAPI,
    url: str,
    *,
    network: LabWifiNetwork,
    max_attempts: int = FETCH_NETWORK_ATTEMPTS,
    total_timeout: float = FETCH_RECOVERY_TIMEOUT_SECONDS,
    fetch_timeout: float = FETCH_ATTEMPT_TIMEOUT_SECONDS,
    link_timeout: float = FETCH_LINK_TIMEOUT_SECONDS,
    cleanup_timeout: float = FETCH_CLEANUP_TIMEOUT_SECONDS,
    disconnect_timeout: float = FETCH_DISCONNECT_TIMEOUT_SECONDS,
    reconnect_timeout: float = FETCH_RECONNECT_TIMEOUT_SECONDS,
) -> FetchRecoveryResult:
    """Fetch a URL with bounded retries for known transient Wi-Fi errors."""
    if max_attempts < 1:
        raise ValueError("max_attempts must be at least 1")
    if (
        min(
            total_timeout,
            fetch_timeout,
            link_timeout,
            cleanup_timeout,
            disconnect_timeout,
            reconnect_timeout,
        )
        <= 0
    ):
        raise ValueError("Fetch recovery timeouts must be positive")

    deadline = time.monotonic() + total_timeout
    attempts: list[FetchAttemptDiagnostic] = []

    for attempt_number in range(1, max_attempts + 1):
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            break

        status = wait_for_wifi_link_stable(
            wifi_api,
            timeout=min(link_timeout, remaining),
            network=network,
        )
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            break

        attempt_fetch_timeout = min(
            fetch_timeout,
            max(remaining - cleanup_timeout, 0.1),
        )
        output_path = f"/ext/_test_fetch_{uuid.uuid4().hex[:8]}.json"
        output = ""
        fetch_error = None
        cleanup_output = ""
        cleanup_error = None

        with allure.step(f"Fetch attempt {attempt_number}/{max_attempts}"):
            try:
                output = cli.execute_command(
                    f"fetch {url} -o {output_path}",
                    timeout=attempt_fetch_timeout,
                    slow_command=True,
                )
            except Exception as error:
                fetch_error = f"{type(error).__name__}: {error}"
            finally:
                cleanup_remaining = deadline - time.monotonic()
                try:
                    cleanup_output = cli.execute_command(
                        f"storage remove {output_path}",
                        timeout=min(cleanup_timeout, max(cleanup_remaining, 0.1)),
                    )
                except Exception as error:
                    cleanup_error = f"{type(error).__name__}: {error}"

            completed = "Downloaded: 100%" in output
            is_transient = any(
                error in output for error in FETCH_TRANSIENT_NETWORK_ERRORS
            )
            will_reconnect = (
                not fetch_error
                and not cleanup_error
                and not completed
                and is_transient
                and attempt_number < max_attempts
            )
            diagnostic = FetchAttemptDiagnostic(
                attempt=attempt_number,
                wifi=status.model_dump(mode="json"),
                fetch_timeout_seconds=attempt_fetch_timeout,
                fetch_output=output,
                fetch_error=fetch_error,
                cleanup_output=cleanup_output,
                cleanup_error=cleanup_error,
                recovery_action=(
                    "disconnect_and_reconnect_test_network" if will_reconnect else None
                ),
            )
            attempts.append(diagnostic)
            allure.attach(
                json.dumps(asdict(diagnostic), indent=2),
                name=f"Fetch network attempt {attempt_number}",
                attachment_type=allure.attachment_type.JSON,
            )

            if fetch_error or cleanup_error:
                raise FetchRecoveryError(
                    "Fetch attempt raised an unexpected command/cleanup error; "
                    f"attempts={_attempts_json(attempts)}",
                    attempts,
                )

            if completed:
                if attempt_number > 1:
                    logger.warning(
                        "Fetch recovered after Wi-Fi reconnect on attempt %s",
                        attempt_number,
                    )
                    allure.dynamic.tag("FETCH_RECOVERED_AFTER_WIFI_RECONNECT")
                return FetchRecoveryResult(output=output, attempts=tuple(attempts))

            if not is_transient:
                raise FetchRecoveryError(
                    "Fetch failed with a non-transient error; "
                    f"attempts={_attempts_json(attempts)}",
                    attempts,
                )

        if will_reconnect:
            logger.warning(
                "Fetch attempt %s hit a transient network error; reconnecting Wi-Fi",
                attempt_number,
            )
            allure.dynamic.tag("FETCH_WIFI_RECONNECT_REQUIRED")
            with allure.step("Reconnect Wi-Fi after transient Fetch failure"):
                remaining = deadline - time.monotonic()
                if remaining <= 0:
                    break
                ensure_disconnected(
                    wifi_api,
                    timeout=min(disconnect_timeout, remaining),
                )

                remaining = deadline - time.monotonic()
                if remaining <= 0:
                    break
                connect_to_test_network_or_fail(
                    wifi_api,
                    network,
                    timeout=min(reconnect_timeout, remaining),
                )

    reason = (
        f"within {max_attempts} attempts"
        if len(attempts) >= max_attempts
        else f"within the {total_timeout:.1f}s recovery budget"
    )
    raise FetchRecoveryError(
        f"Wi-Fi data path did not recover {reason}; "
        f"attempts={_attempts_json(attempts)}",
        attempts,
    )
