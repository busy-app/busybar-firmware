# BSB Firmware Integration Tests

Automated pytest suite for the BSB CLI, HTTP API, MQTT, BLE and state-publisher
paths. Runs against a real BusyBar device on the local network.

## Quick start

macOS / Linux:
```bash
cd tests
./bootstrap_local.sh
```

Windows (PowerShell):
```powershell
cd tests
powershell -ExecutionPolicy Bypass -File .\bootstrap_local.ps1
```

The script creates `.venv` (Python 3.12), installs dependencies via Poetry,
validates `config.Config.validate_paths()`, probes the device at `BUSYBAR_IP`,
and runs two CLI smoke tests.

Useful env vars: `PYTHON_BIN`, `DEVICE_IP`, `FORCE_RECREATE`, `SKIP_PROBE`,
`SKIP_SMOKE`.

## Configuration

All settings live in a single file: **`tests/config/.env`** (gitignored).
Loaded by `config/config.py` at import time via `python-dotenv`. Bootstrap
copies `tests/config/.env.example` if no `.env` exists yet — fill it in
before running real tests.

| Variable | Purpose |
| --- | --- |
| `BUSYBAR_IP` | Device IP for HTTP/CLI/MQTT (default `10.0.4.20`) |
| `DEVICE_CHECK_PORT` | TCP port used for liveness probe (default `80`) |
| `BSB_FIRMWARE_PATH` | Local checkout of `bsb-firmware` (validated at startup) |
| `DAPLINK_U5_ID` / `DAPLINK_917_ID` | DAPLink serial numbers for reflash/reset |
| `PROJECT_WORKSPACE` | Workspace path passed to the device flasher |
| `CLOUD_BASE_URL` / `CLOUD_EMAIL` / `CLOUD_PASSWORD` | Cloud-linking tests |
| `BLE_DEVICE_NAME` | BLE advertising name for `uses_ble` tests |
| `SESSION_LOG_DIR` | Where crash detector & 503-incident logs are written |
| `LOG_LEVEL` / `LOG_TO_FILE` | Optional logging overrides |

`Config.validate_paths()` runs on every pytest invocation and aborts the
session if `BSB_FIRMWARE_PATH` or its required sub-paths
(`scripts/debug/platforms/stm32u595.json`, `scripts/toolchain/fbtenv.sh`,
`scripts/debug/platforms/stm32u5/stm32u5x.cfg`) are missing.

Sanity check the resolved values without launching pytest:

```bash
.venv/bin/python -c "
import sys; sys.path.insert(0, '.')
from config.config import Config
Config.validate_paths()
print('BSB_FIRMWARE_PATH =', Config.BSB_FIRMWARE_PATH)
print('BUSYBAR_IP        =', Config.BUSYBAR_IP)
print('DAPLINK_U5_ID     =', Config.DAPLINK_U5_ID or '<unset>')
"
```

## Managed Wi-Fi tests

Wi-Fi scenarios create one temporary WPA2 AP per pytest session through the
[RouterOS REST client](clients/mikrotik.py) copied from Flipper One System
Testing. The BusyBar joins over its USB HTTP management connection and the
tests check the AP's SSID, BSSID and assigned IPv4 address. On teardown the
fixture restores the BusyBar's saved Wi-Fi settings for its next boot and
removes the AP by its exact ownership comment.

| Variable | Purpose |
| --- | --- |
| `BSB_WIFI_REST_URL` | HTTPS origin of the test MikroTik, with optional `/rest` suffix |
| `BSB_WIFI_REST_USER` | Dedicated test account with `read,write,api,rest-api` policies |
| `BSB_WIFI_REST_PASSWORD` | Password for the RouterOS test account |
| `BSB_WIFI_REST_CA_B64` | Base64-encoded PEM CA for a private router certificate |
| `BSB_WIFI_RADIO` | Enabled parent radio, defaults to `wifi2` on the lab hAP ax³ |
| `BSB_WIFI_BRIDGE` | Test bridge, defaults to the existing `bsb-lab` bridge |

Set these variables on each BusyBar runner host. The runner passes its local
configuration into the test container. Store the password in the runner's
restricted environment file. Locally, put the settings in `tests/config/.env`.
Missing REST settings skip local Wi-Fi scenarios and fail them in CI.

Set `WEB_BASE_URL` to the BusyBar's USB address. The test bridge needs DHCP,
runner-to-DUT routing for HTTP authentication tests, and DNS and internet
egress for cloud and Fetch cases. For Matter, the bridge must also share L2
with the Home Assistant Matter Server and carry IPv6 multicast.

Use the fixture that matches the scenario.

- `test_wifi_network` provides the temporary AP for scan and link-transition
  cases. Pass it to `connect_to_test_network_or_fail(wifi_api, test_wifi_network)`
  at the step where the DUT should join.
- `connected_test_wifi` connects the DUT before a test needs Wi-Fi egress.
- `wifi_external_base_url` provides the DUT's Wi-Fi address and confirms
  `GET /api/transport` reports Wi-Fi before a test sends external HTTP requests.

If pytest is killed before teardown, check for `bsb-wifi-rest-*` interfaces
with a `busybar-firmware/rest/` ownership comment. Remove an interface only
after confirming its owning test session has ended.

## Running tests

```bash
# Activate the venv once
source .venv/bin/activate

# Single file
pytest -v integration/cli/ --timeout=120 -o "addopts="

# By marker
pytest -v -m "cli and not regression"
pytest -v -m "state_publisher and not uses_si917"

# Allure report
pytest integration/cli/
allure serve allure-results
```

Pytest defaults (from `pyproject.toml`): `-q --strict-markers
--alluredir=allure-results --clean-alluredir`. Override with `-o "addopts="`
when debugging individual tests.

## Layout

```
tests/
├── bootstrap_local.sh        # one-shot env setup + smoke
├── conftest.py               # global fixtures, device health monitor
├── clients/                  # device clients (CLI, API, BLE, MQTT, state_pb)
├── config/                   # Config + .env loader
├── integration/              # test suites (cli, mqtt, ble, frontend, ...)
└── utils/                    # logging, crash detector, device flasher
```
