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

## Wi-Fi tests

Wi-Fi tests use the existing `BusyBar-Lab` network by default. Set
`WIFI_PASSWORD` in the runner's restricted environment file or in
`tests/config/.env` for local runs. `WIFI_SSID` and `WIFI_SECURITY` override
the defaults `BusyBar-Lab` and `WPA2`. Set `WEB_BASE_URL` to the BusyBar's USB
address. The network needs DHCP and a route from the runner to the BusyBar
for HTTP tests. Cloud and Fetch tests also need DNS and internet access.
See the [Matter network requirements](integration/matter/README.md).

Use `test_wifi_network` to control when the BusyBar connects,
`connected_test_wifi` for a ready connection, and `wifi_external_base_url` for
HTTP requests over Wi-Fi. Teardown restores the saved BusyBar Wi-Fi profile.

Tests can request `temporary_test_wifi_network` to create an additional
WPA2 AP on MikroTik for that test. Only these tests need the RouterOS settings
below. Missing Wi-Fi settings skip affected tests locally and fail them in CI.

| Variable | Purpose |
| --- | --- |
| `BSB_WIFI_REST_URL` | MikroTik HTTPS URL, optionally ending in `/rest` |
| `BSB_WIFI_REST_USER` / `BSB_WIFI_REST_PASSWORD` | RouterOS account with `read,write,api,rest-api` policies |
| `BSB_WIFI_REST_CA_B64` | Base64-encoded PEM CA for a private certificate |
| `BSB_WIFI_RADIO` | Parent radio, defaults to `wifi2` |
| `BSB_WIFI_BRIDGE` | Test bridge, defaults to `bsb-lab` |

For temporary APs, import `lease-watchdog.rsc` from Flipper One System Testing.
At teardown, the watchdog removes the AP and rejects any delayed create for
it. Pytest renews its lease every 20 seconds. If the test process stops, the
router removes the AP after the 90-second lease deadline.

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
