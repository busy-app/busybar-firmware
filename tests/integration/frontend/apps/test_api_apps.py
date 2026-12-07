from __future__ import annotations

import json
import re
import uuid

import allure
import pytest

from clients.api import AppInfo, AppsAPI, AssetsAPI, StorageAPI, StreamingAPI
from clients.api.streaming import FRONT_DISPLAY_HEIGHT, FRONT_DISPLAY_WIDTH
from clients.cli import SimpleCLIConnection
from utils.busy_timer import (
    WORK_CARD_UUID,
    get_snapshot,
    next_timestamp,
    set_snapshot,
    wait_for_snapshot_type,
)
from utils.js_app_package import (
    APP_AUTHOR,
    APP_DESCRIPTION,
    APP_NAME,
    build_app_id,
    build_app_package as _build_app_package,
    build_non_app_package as _build_non_app_package,
)
from utils.wait import wait_for, wait_for_stable


pytestmark = [
    pytest.mark.bsb_metadata(
        suite="Integration",
        level="Integration",
        intent="Product",
        interfaces=("Device API",),
        transports=("LAN REST",),
    ),
]


APP_ID_PATTERN = re.compile(r"^[a-z0-9_-]+(\.[a-z0-9_-]+){2,}$")
APP_EXIT_RENDER_TIMEOUT = 15
JS_APP_LAUNCHER_APP_ID = "js_app_launcher"

# Archive roots must survive filesystem extraction without changing the ID.
INVALID_ARCHIVE_APP_IDS = [
    pytest.param("aa.bb", id="one-dot"),
    pytest.param("abcde", id="no-dots"),
    pytest.param(".a.b.c", id="leading-dot"),
    pytest.param("a..b.c", id="empty-segment"),
    pytest.param("a.B.c", id="uppercase"),
    pytest.param("a.b. c", id="space"),
    pytest.param("a.b." + "c" * 60, id="64-characters"),
]

INVALID_APP_IDS = [
    *INVALID_ARCHIVE_APP_IDS,
    pytest.param("", id="empty"),
    pytest.param("a.b.c.", id="trailing-dot"),
    pytest.param("a.b.c/", id="slash"),
    pytest.param("a.b.c\\", id="backslash"),
    pytest.param("a.b.\u00e9", id="non-ascii"),
]


def _find_app(apps: list[AppInfo], app_id: str) -> AppInfo | None:
    return next((app for app in apps if app.id == app_id), None)


def _assert_app_metadata(
    app: AppInfo,
    app_id: str,
    version: str,
) -> None:
    assert app.id == app_id, f"Unexpected app id: {app.id!r}"
    assert app.name == APP_NAME, f"Unexpected app name: {app.name!r}"
    assert app.version == version, (
        f"Unexpected app version: {app.version!r}"
    )
    assert app.author == APP_AUTHOR, (
        f"Unexpected app author: {app.author!r}"
    )
    assert app.description == APP_DESCRIPTION, (
        f"Unexpected app description: {app.description!r}"
    )
    assert app.is_debug is False, (
        f"Unexpected debug flag: {app.is_debug!r}"
    )
    assert app.icon_path.startswith("/ext/"), (
        f"Unexpected icon path: {app.icon_path!r}"
    )


def _local_storage_path(app_id: str) -> str:
    return f"/ext/apps_data/jsrunner/{app_id}.localstorage.json"


def _observable_app_script(launch_token: str) -> bytes:
    token_literal = json.dumps(launch_token)
    return (
        "const launchCount = Number("
        "localStorage.getItem('integration_launch_count') || '0'"
        ") + 1;\n"
        "localStorage.setItem("
        "'integration_launch_count', String(launchCount)"
        ");\n"
        "localStorage.setItem("
        f"'integration_launch', {token_literal}"
        ");\n"
        "globalThis.integrationTestUnbind = "
        "listen('input', function() {});\n"
    ).encode("utf-8")


def _idle_app_script() -> bytes:
    return (
        "globalThis.integrationTestUnbind = "
        "listen('input', function() {});\n"
    ).encode("utf-8")


def _install_app(
    apps_api: AppsAPI,
    app_id: str,
    main_script: bytes,
) -> None:
    package, _ = _build_app_package(app_id, main_script=main_script)
    staged = apps_api.stage(package)
    assert staged.staged.id == app_id, (
        f"Unexpected staged app id: {staged.staged.id!r}"
    )
    installed = apps_api.install(staged.install_key)
    assert installed.result == "OK", (
        f"Unexpected install result: {installed.result!r}"
    )


def _install_observable_app(
    apps_api: AppsAPI,
    storage_api: StorageAPI,
    app_id: str,
    launch_token: str,
) -> str:
    storage_path = _local_storage_path(app_id)
    storage_api.remove_raw(storage_path)
    _install_app(
        apps_api,
        app_id,
        _observable_app_script(launch_token),
    )
    return storage_path


def _read_local_storage(
    storage_api: StorageAPI,
    storage_path: str,
) -> dict[str, object] | None:
    response = storage_api.read(storage_path)
    if response.status_code == 404:
        return None
    assert response.status_code == 200, (
        f"Local storage returned HTTP {response.status_code}: "
        f"{response.text[:200]!r}"
    )
    return response.json()


def _wait_for_launch_marker(
    storage_api: StorageAPI,
    storage_path: str,
    launch_token: str,
) -> dict[str, object]:
    payload = wait_for(
        f"launch marker {launch_token!r}",
        lambda: _read_local_storage(storage_api, storage_path),
        lambda value: (
            isinstance(value, dict)
            and isinstance(value.get("data"), dict)
            and value["data"].get("integration_launch") == launch_token
        ),
        timeout=10,
        interval=0.2,
    )
    assert isinstance(payload, dict)
    return payload


def _launcher_is_running(top_output: str) -> bool:
    return any(
        line.split(maxsplit=1)[0] == JS_APP_LAUNCHER_APP_ID
        for line in top_output.splitlines()
        if line.split(maxsplit=1)
    )


def _assert_no_running_app(apps_api: AppsAPI) -> None:
    with allure.step("Verify GET /api/apps/running returns the no-app error"):
        response = apps_api.get_running_raw()
        assert response.status_code == 404, (
            f"Expected no running app, got HTTP {response.status_code}: "
            f"{response.text[:200]!r}"
        )
        content_type = response.headers.get("Content-Type", "")
        assert (
            content_type.split(";", 1)[0].strip() == "application/json"
        ), f"Unexpected no-app Content-Type: {content_type!r}"
        assert response.json() == {
            "error": "App is not running"
        }, f"Unexpected no-app response: {response.text!r}"


def _assert_running_app(apps_api: AppsAPI, app_id: str) -> None:
    with allure.step(f"Verify GET /api/apps/running identifies {app_id!r}"):
        response = apps_api.get_running()
        assert (
            response.app_id == app_id
        ), f"Expected running app {app_id!r}, got {response.app_id!r}"


def _wait_for_launcher_state(
    cli: SimpleCLIConnection,
    *,
    running: bool,
) -> str:
    return wait_for(
        f"JavaScript launcher to {'start' if running else 'stop'}",
        lambda: cli.execute_command("top 0", timeout=5),
        lambda output: (
            "Threads:" in output
            and "AppID" in output
            and _launcher_is_running(output) is running
        ),
        timeout=5,
        interval=0.2,
    )


def _wait_for_launcher_exit(cli: SimpleCLIConnection) -> str:
    return _wait_for_launcher_state(cli, running=False)


def _wait_for_launcher_start(cli: SimpleCLIConnection) -> str:
    return _wait_for_launcher_state(cli, running=True)


def _stop_launcher_if_running(
    apps_api: AppsAPI,
    cli: SimpleCLIConnection,
) -> None:
    top_output = cli.execute_command("top 0", timeout=5)
    if (
        "Threads:" in top_output
        and "AppID" in top_output
        and not _launcher_is_running(top_output)
    ):
        return

    response = apps_api.quit_raw()
    if response.status_code == 200:
        _wait_for_launcher_exit(cli)


def _cleanup_observable_app(
    apps_api: AppsAPI,
    storage_api: StorageAPI,
    cli: SimpleCLIConnection,
    app_id: str,
    storage_path: str,
) -> None:
    _stop_launcher_if_running(apps_api, cli)
    apps_api.delete_app_raw(app_id)
    storage_api.remove_raw(storage_path)


@pytest.fixture
def test_app_id(apps_api: AppsAPI, request):
    app_id = (
        build_app_id(request.param)
        if hasattr(request, "param")
        else f"test.apps.{uuid.uuid4().hex[:12]}"
    )
    yield app_id

    response = apps_api.delete_app_raw(app_id)
    assert response.status_code in {200, 404}, (
        f"Failed to clean up {app_id!r}: HTTP {response.status_code}, "
        f"body={response.text[:200]!r}"
    )


@pytest.fixture
def priority_test_app(
    apps_api,
    storage_api,
    input_api,
    persistent_cli_connection,
    test_app_id,
    busy_timer_stopped,
):
    token = uuid.uuid4().hex
    path = _local_storage_path(test_app_id)
    try:
        _install_observable_app(apps_api, storage_api, test_app_id, token)
        # A known marker makes a rejected launch distinguishable from an app that
        # briefly ran and exited before the thread list was sampled.
        response = storage_api.write(
            path, json.dumps({"format_version": 1, "data": {}}).encode("utf-8")
        )
        assert response.status_code == 200, (
            f"Failed to seed launch marker: {response.status_code}, {response.text!r}"
        )
        # Busy and Custom share the same native AppID. Start from AppsMenu so
        # waiting for Busy cannot accidentally match the previous mode's thread
        # while the rotary-switch transition is still pending.
        response = input_api.send_key("apps")
        assert response.status_code == 200, (
            f"Failed to open AppsMenu: {response.status_code}, {response.text!r}"
        )
        _wait_for_native_app(persistent_cli_connection, "apps_menu")
        yield path, token
    finally:
        _cleanup_observable_app(
            apps_api, storage_api, persistent_cli_connection, test_app_id, path
        )


def _wait_for_native_app(cli: SimpleCLIConnection, app_id: str) -> str:
    return wait_for(
        f"native app {app_id!r} to run",
        lambda: cli.execute_command("top 0", timeout=5),
        lambda output: "AppID" in output and any(
            line.split()[0] == app_id
            for line in output.splitlines()
            if line.split()
        ),
        timeout=5,
        interval=0.2,
    )


@allure.epic("BusyBar & Local Control")
@allure.feature("JavaScript applications")
@allure.story("Application lifecycle")
@pytest.mark.api
@pytest.mark.frontend
class TestAppsAPI:
    @allure.title("GET /api/apps/running returns 404 on native screens")
    @pytest.mark.parametrize(
        "key,native_app_id",
        [("apps", "apps_menu"), ("settings", "settings_menu"), ("busy", "busy")],
    )
    @pytest.mark.regression
    def test_running_app_without_js_app(
        self,
        apps_api: AppsAPI,
        input_api,
        persistent_cli_connection: SimpleCLIConnection,
        busy_timer_stopped,
        key: str,
        native_app_id: str,
    ):
        with allure.step(f"Open native screen {key!r} without a JavaScript app"):
            _stop_launcher_if_running(apps_api, persistent_cli_connection)
            response = input_api.send_key(key)
            assert response.status_code == 200, (
                f"Failed to open {key!r}: HTTP {response.status_code}, "
                f"body={response.text[:200]!r}"
            )
            _wait_for_native_app(persistent_cli_connection, native_app_id)

        _assert_no_running_app(apps_api)

    @allure.title("/api/apps/running rejects unsupported HTTP methods")
    @pytest.mark.parametrize("method", ["POST", "PUT", "DELETE"])
    @pytest.mark.regression
    def test_running_app_unsupported_method(
        self, web_session, web_base_url: str, method: str
    ):
        with allure.step(f"Send {method} /api/apps/running"):
            response = web_session.request(
                method, f"{web_base_url}/api/apps/running", data=b""
            )

        with allure.step("Verify HTTP 405 and the exact Allow header"):
            assert response.status_code == 405, (
                f"{method} returned HTTP {response.status_code}: "
                f"{response.text[:200]!r}"
            )
            allowed = {
                value.strip()
                for value in response.headers.get("Allow", "").split(",")
                if value.strip()
            }
            assert allowed == {"GET"}, f"Unexpected allowed methods: {allowed!r}"

    @allure.title(
        "GET /api/apps/list returns valid application metadata"
    )
    @pytest.mark.regression
    def test_list_apps(self, apps_api: AppsAPI):
        response = apps_api.list_apps()

        with allure.step("Validate application IDs and metadata URLs"):
            app_ids = [app.id for app in response.apps]
            assert len(app_ids) == len(set(app_ids)), (
                f"Duplicate application IDs returned: {app_ids!r}"
            )
            for app in response.apps:
                assert APP_ID_PATTERN.fullmatch(app.id), (
                    f"Invalid application ID returned: {app.id!r}"
                )
                assert app.name, f"Empty name returned for {app.id!r}"
                assert app.version, (
                    f"Empty version returned for {app.id!r}"
                )
                assert app.icon_path.startswith("/ext/"), (
                    f"Invalid icon path for {app.id!r}: {app.icon_path!r}"
                )

    @allure.title("Stage, install, list and delete a JavaScript app")
    @pytest.mark.parametrize("test_app_id", [33, 63], indirect=True)
    def test_app_lifecycle(
        self,
        apps_api: AppsAPI,
        storage_api: StorageAPI,
        test_app_id: str,
    ):
        package, main_script = _build_app_package(test_app_id)

        with allure.step("Stage a valid application package"):
            staged = apps_api.stage(package)
            assert staged.result == "OK", (
                f"Unexpected stage result: {staged.result!r}"
            )
            _assert_app_metadata(staged.staged, test_app_id, "1.0.0")
            assert staged.installed is None, (
                f"Fresh app unexpectedly reported as installed: "
                f"{staged.installed!r}"
            )

        with allure.step("Verify staging does not install the app"):
            before_install = apps_api.list_apps()
            assert _find_app(before_install.apps, test_app_id) is None, (
                f"Staged app already appears installed: {before_install!r}"
            )

        with allure.step("Install the app using the returned key"):
            installed_result = apps_api.install(staged.install_key)
            assert installed_result.result == "OK", (
                f"Unexpected install result: {installed_result.result!r}"
            )

        with allure.step("Verify the install key is single-use"):
            repeated = apps_api.install_raw(staged.install_key)
            assert repeated.status_code == 400, (
                f"Reused install key returned HTTP {repeated.status_code}: "
                f"{repeated.text[:200]!r}"
            )

        with allure.step("Verify registry metadata and installed script"):
            listed = apps_api.list_apps()
            installed = _find_app(listed.apps, test_app_id)
            assert installed is not None, (
                f"Installed app is absent from list: {listed!r}"
            )
            _assert_app_metadata(installed, test_app_id, "1.0.0")

            script_response = storage_api.read(
                f"/ext/user_assets/{test_app_id}/scripts/main.js"
            )
            assert script_response.status_code == 200, (
                f"Installed main.js returned HTTP "
                f"{script_response.status_code}: "
                f"{script_response.text[:200]!r}"
            )
            assert script_response.content == main_script, (
                f"Installed main.js differs: {script_response.content!r}"
            )

        with allure.step("Delete the app and verify registry removal"):
            deleted = apps_api.delete_app(test_app_id)
            assert deleted.result == "OK", (
                f"Unexpected delete result: {deleted.result!r}"
            )
            after_delete = apps_api.list_apps()
            assert _find_app(after_delete.apps, test_app_id) is None, (
                f"Deleted app remains in list: {after_delete!r}"
            )
            repeated_delete = apps_api.delete_app_raw(test_app_id)
            assert repeated_delete.status_code == 404, (
                f"Repeated delete returned HTTP "
                f"{repeated_delete.status_code}: "
                f"{repeated_delete.text[:200]!r}"
            )

    @allure.title("JS launch preserves a higher-priority timer and succeeds after stopping it")
    @pytest.mark.parametrize("mode", ["busy", "custom"])
    @pytest.mark.parametrize("paused", [False, True], ids=["running", "paused"])
    def test_launch_respects_busy_priority(
        self,
        apps_api,
        storage_api,
        input_api,
        api_session,
        web_base_url,
        persistent_cli_connection,
        test_app_id,
        priority_test_app,
        mode,
        paused,
    ):
        storage_path, token = priority_test_app
        with allure.step(f"Open {mode} and start an infinite timer"):
            response = input_api.send_key(mode)
            assert response.status_code == 200, (
                f"Failed to select {mode}: {response.status_code}, {response.text!r}"
            )
            _wait_for_native_app(persistent_cli_connection, "busy")
            settings = get_snapshot(api_session, web_base_url)["snapshot"][
                "busy_bar_settings"
            ]
            snapshot = {
                "type": "INFINITE",
                "card_id": WORK_CARD_UUID,
                "is_paused": False,
                "busy_bar_settings": {**settings, "trigger_smart_home": False},
            }
            set_snapshot(
                api_session,
                web_base_url,
                {
                    "snapshot": snapshot,
                    "snapshot_timestamp_ms": next_timestamp(api_session, web_base_url),
                },
            )
            wait_for_snapshot_type(api_session, web_base_url, "INFINITE")
            if paused:
                snapshot = {**snapshot, "is_paused": True}
                set_snapshot(
                    api_session,
                    web_base_url,
                    {
                        "snapshot": snapshot,
                        "snapshot_timestamp_ms": next_timestamp(api_session, web_base_url),
                    },
                )
                wait_for_snapshot_type(api_session, web_base_url, "INFINITE")
            before = get_snapshot(api_session, web_base_url)
            assert before["snapshot"] == snapshot, f"Unexpected timer state: {before!r}"

        with allure.step("Reject JS launch with HTTP 409 and keep the timer running"):
            response = apps_api.launch_raw(test_app_id)
            assert response.status_code == 409, (
                f"Expected priority conflict, got {response.status_code}: {response.text!r}"
            )
            assert response.json() == {"error": "not started due to low priority"}, (
                f"Unexpected priority error: {response.text!r}"
            )
            _wait_for_launcher_exit(persistent_cli_connection)
            _wait_for_native_app(persistent_cli_connection, "busy")
            after = get_snapshot(api_session, web_base_url)
            assert after == before, f"Rejected launch changed timer: {before!r} -> {after!r}"
            marker = _read_local_storage(storage_api, storage_path)
            assert marker == {"format_version": 1, "data": {}}, (
                f"Rejected app executed its script: {marker!r}"
            )

        with allure.step("Stop the timer and launch the same app successfully"):
            set_snapshot(
                api_session,
                web_base_url,
                {
                    "snapshot": {
                        "type": "NOT_STARTED",
                        "busy_bar_settings": snapshot["busy_bar_settings"],
                    },
                    "snapshot_timestamp_ms": next_timestamp(api_session, web_base_url),
                },
            )
            wait_for_snapshot_type(api_session, web_base_url, "NOT_STARTED")
            launched = apps_api.launch(test_app_id)
            assert launched.result == "OK", f"Unexpected launch result: {launched!r}"
            marker = _wait_for_launch_marker(storage_api, storage_path, token)
            assert marker["data"]["integration_launch_count"] == "1", (
                f"App should execute exactly once: {marker!r}"
            )
            _wait_for_launcher_start(persistent_cli_connection)

    @allure.title("JS launch is allowed from screens with equal or lower priority")
    @pytest.mark.parametrize(
        "screen,app_id",
        [("busy", "busy"), ("settings", "settings_menu"), ("apps", "apps_menu")],
    )
    @pytest.mark.regression
    def test_launch_from_nonblocking_screen(
        self,
        apps_api,
        storage_api,
        input_api,
        persistent_cli_connection,
        test_app_id,
        priority_test_app,
        screen,
        app_id,
    ):
        storage_path, token = priority_test_app
        with allure.step(f"Open {screen} with the timer stopped"):
            response = input_api.send_key(screen)
            assert response.status_code == 200, (
                f"Failed to select {screen}: {response.status_code}, {response.text!r}"
            )
            _wait_for_native_app(persistent_cli_connection, app_id)

        with allure.step("Launch JS and verify its script actually runs"):
            response = apps_api.launch(test_app_id)
            assert response.result == "OK", f"Unexpected launch result: {response!r}"
            marker = _wait_for_launch_marker(storage_api, storage_path, token)
            assert marker["data"]["integration_launch_count"] == "1", (
                f"Unexpected launch count: {marker!r}"
            )
            _wait_for_launcher_start(persistent_cli_connection)

    @allure.title("POST /api/apps/launch starts and quit stops a JS app")
    @pytest.mark.parametrize("test_app_id", [63], indirect=True)
    def test_launch_and_quit_app(
        self,
        apps_api: AppsAPI,
        storage_api: StorageAPI,
        streaming_api,
        persistent_cli_connection: SimpleCLIConnection,
        test_app_id: str,
    ):
        launch_token = uuid.uuid4().hex
        storage_path = _local_storage_path(test_app_id)

        try:
            with allure.step("Verify no app is running before launch"):
                _stop_launcher_if_running(apps_api, persistent_cli_connection)
                _wait_for_launcher_exit(persistent_cli_connection)
                _assert_no_running_app(apps_api)

            with allure.step("Install an observable JavaScript app"):
                storage_path = _install_observable_app(
                    apps_api,
                    storage_api,
                    test_app_id,
                    launch_token,
                )

            with allure.step("Launch the app without opening its start menu"):
                launched = apps_api.launch(test_app_id)
                assert launched.result == "OK", (
                    f"Unexpected launch result: {launched.result!r}"
                )
                payload = _wait_for_launch_marker(
                    storage_api,
                    storage_path,
                    launch_token,
                )
                assert payload["data"]["integration_launch_count"] == "1", (
                    f"Unexpected launch count: {payload!r}"
                )
                _wait_for_launcher_start(persistent_cli_connection)
                _assert_running_app(apps_api, test_app_id)

                running_frame = wait_for_stable(
                    "stable running-app screen",
                    streaming_api.front_frame,
                    lambda frame: frame.digest(),
                    stable_samples=3,
                    timeout=5,
                    interval=0.2,
                )
                running_frame.attach("Running JavaScript app")

            with allure.step("Quit the running app"):
                stopped = apps_api.quit()
                assert stopped.result == "OK", (
                    f"Unexpected quit result: {stopped.result!r}"
                )

                _wait_for_launcher_exit(persistent_cli_connection)
                _assert_no_running_app(apps_api)

                repeated = apps_api.quit_raw()
                assert repeated.status_code == 409, (
                    f"Repeated quit returned HTTP {repeated.status_code}: "
                    f"{repeated.text[:200]!r}"
                )
                assert repeated.json() == {
                    "error": "application is not running"
                }, f"Unexpected repeated quit response: {repeated.text!r}"

            with allure.step("Verify AppsMenu forgot the stopped app"):
                menu_frame = wait_for_stable(
                    "stable AppsMenu screen after quit",
                    streaming_api.front_frame,
                    lambda frame: (
                        frame.digest() != running_frame.digest()
                    ),
                    predicate=lambda frame: (
                        frame.digest() != running_frame.digest()
                    ),
                    stable_samples=3,
                    timeout=APP_EXIT_RENDER_TIMEOUT,
                    interval=0.2,
                )
                menu_frame.attach("AppsMenu after API quit")

                payload = _read_local_storage(storage_api, storage_path)
                assert payload is not None, (
                    f"Launch marker disappeared from {storage_path!r}"
                )
                assert payload["data"]["integration_launch_count"] == "1", (
                    "The stopped app was unexpectedly resumed by AppsMenu: "
                    f"{payload!r}"
                )
        finally:
            _cleanup_observable_app(
                apps_api,
                storage_api,
                persistent_cli_connection,
                test_app_id,
                storage_path,
            )

    @allure.title(
        "Immediate quit during launch returns a valid transition response"
    )
    @pytest.mark.regression
    def test_quit_while_app_is_starting(
        self,
        apps_api: AppsAPI,
        persistent_cli_connection: SimpleCLIConnection,
        test_app_id: str,
    ):
        quit_response = None
        launch_accepted = False

        try:
            with allure.step("Install an idle JavaScript app"):
                _install_app(
                    apps_api,
                    test_app_id,
                    _idle_app_script(),
                )

            with allure.step("Request launch and immediately request quit"):
                launched = apps_api.launch(test_app_id)
                assert launched.result == "OK", (
                    f"Unexpected launch result: {launched.result!r}"
                )
                launch_accepted = True
                quit_response = apps_api.quit_raw()

            with allure.step("Verify the transition response"):
                assert quit_response.status_code in {200, 409}, (
                    "Immediate quit during launch returned HTTP "
                    f"{quit_response.status_code}: "
                    f"{quit_response.text[:200]!r}"
                )
                if quit_response.status_code == 200:
                    assert quit_response.json() == {"result": "OK"}, (
                        f"Unexpected quit response: {quit_response.text!r}"
                    )
                else:
                    assert quit_response.json() == {
                        "error": "application is not running"
                    }, (
                        "Unexpected transition response: "
                        f"{quit_response.text!r}"
                    )
        finally:
            if launch_accepted:
                if quit_response is None or quit_response.status_code != 200:
                    _wait_for_launcher_start(persistent_cli_connection)
                    cleanup_quit = apps_api.quit_raw()
                    assert cleanup_quit.status_code == 200, (
                        "Cleanup quit returned HTTP "
                        f"{cleanup_quit.status_code}: "
                        f"{cleanup_quit.text[:200]!r}"
                    )
                _wait_for_launcher_exit(persistent_cli_connection)

    @allure.title("Quitting a JS app removes its owned canvas elements")
    def test_quit_clears_app_canvas(
        self,
        apps_api: AppsAPI,
        assets_api: AssetsAPI,
        storage_api: StorageAPI,
        streaming_api: StreamingAPI,
        persistent_cli_connection: SimpleCLIConnection,
        test_app_id: str,
    ):
        launch_token = uuid.uuid4().hex
        storage_path = _local_storage_path(test_app_id)
        red_frame = (
            b"\x00\x00\xff"
            * FRONT_DISPLAY_WIDTH
            * FRONT_DISPLAY_HEIGHT
        )
        element = {
            "id": "launch_cleanup_probe",
            "type": "rectangle",
            "x": 0,
            "y": 0,
            "width": FRONT_DISPLAY_WIDTH,
            "height": FRONT_DISPLAY_HEIGHT,
            "fill": "solid",
            "fill_colors": ["#FF0000FF"],
            "border_width": 0,
            "timeout": 0,
        }

        try:
            with allure.step("Install and launch an observable JavaScript app"):
                storage_path = _install_observable_app(
                    apps_api,
                    storage_api,
                    test_app_id,
                    launch_token,
                )
                launched = apps_api.launch(test_app_id)
                assert launched.result == "OK", (
                    f"Unexpected launch result: {launched.result!r}"
                )
                _wait_for_launch_marker(
                    storage_api,
                    storage_path,
                    launch_token,
                )

            with allure.step("Draw a persistent canvas owned by the app"):
                drawn = assets_api.draw(test_app_id, [element])
                assert drawn.result == "OK", (
                    f"Unexpected draw result: {drawn.result!r}"
                )
                canvas_frame = wait_for(
                    "the app-owned red canvas",
                    streaming_api.front_frame,
                    lambda frame: frame.raw == red_frame,
                    timeout=5,
                    interval=0.2,
                )
                canvas_frame.attach("App-owned canvas before quit")

            with allure.step("Quit the app and verify its canvas is removed"):
                stopped = apps_api.quit()
                assert stopped.result == "OK", (
                    f"Unexpected quit result: {stopped.result!r}"
                )
                _wait_for_launcher_exit(persistent_cli_connection)
                cleared_frame = wait_for_stable(
                    "stable front screen without the app-owned canvas",
                    streaming_api.front_frame,
                    lambda frame: frame.raw != red_frame,
                    predicate=lambda frame: frame.raw != red_frame,
                    stable_samples=3,
                    timeout=APP_EXIT_RENDER_TIMEOUT,
                    interval=0.2,
                )
                cleared_frame.attach("Front screen after app quit")
        finally:
            _stop_launcher_if_running(
                apps_api,
                persistent_cli_connection,
            )
            assets_api.clear_display_by_app(test_app_id)
            apps_api.delete_app_raw(test_app_id)
            storage_api.remove_raw(storage_path)

    @allure.title("POST /api/apps/launch validates application IDs")
    @pytest.mark.parametrize(
        "app_id",
        [pytest.param(None, id="missing"), *INVALID_APP_IDS],
    )
    def test_launch_validation(
        self,
        apps_api: AppsAPI,
        app_id: str | None,
    ):
        response = apps_api.launch_raw(app_id)

        with allure.step("Verify the invalid app id is rejected"):
            assert response.status_code == 400, (
                f"Launch with app_id={app_id!r} returned HTTP "
                f"{response.status_code}: {response.text[:200]!r}"
            )

    @allure.title("POST /api/apps/launch rejects an unknown application")
    @pytest.mark.regression
    def test_launch_unknown_app(
        self,
        apps_api: AppsAPI,
        test_app_id: str,
    ):
        response = apps_api.launch_raw(test_app_id)

        with allure.step("Verify the missing app returns HTTP 404"):
            assert response.status_code == 404, (
                f"Unknown app launch returned HTTP {response.status_code}: "
                f"{response.text[:200]!r}"
            )

    @allure.title("POST /api/apps/launch accepts a 63-character app id")
    @pytest.mark.regression
    def test_launch_max_length_app_id(
        self,
        apps_api: AppsAPI,
        streaming_api,
        persistent_cli_connection: SimpleCLIConnection,
    ):
        control_app_id = build_app_id(62)
        max_length_app_id = control_app_id + "b"
        assert len(control_app_id) == 62, f"Unexpected control id: {control_app_id!r}"
        assert (
            len(max_length_app_id) == 63
        ), f"Unexpected boundary id: {max_length_app_id!r}"

        try:
            with allure.step("Install equivalent 62- and 63-character apps"):
                _install_app(
                    apps_api,
                    control_app_id,
                    _idle_app_script(),
                )
                _install_app(
                    apps_api,
                    max_length_app_id,
                    _idle_app_script(),
                )

            with allure.step("Capture the running screen for the control app"):
                initial_frame = streaming_api.front_frame()
                control_launch = apps_api.launch(control_app_id)
                assert control_launch.result == "OK", (
                    f"Unexpected control launch: {control_launch.result!r}"
                )
                control_frame = wait_for_stable(
                    "stable running screen for the 62-character app",
                    streaming_api.front_frame,
                    lambda frame: frame.digest(),
                    predicate=lambda frame: (frame.digest() != initial_frame.digest()),
                    stable_samples=4,
                    timeout=5,
                    interval=0.2,
                )
                control_frame.attach("62-character app running")
                _assert_running_app(apps_api, control_app_id)
                control_stop = apps_api.quit()
                assert control_stop.result == "OK", (
                    f"Unexpected control quit: {control_stop.result!r}"
                )
                _wait_for_launcher_exit(persistent_cli_connection)

            with allure.step("Launch the boundary-length application"):
                initial_frame = streaming_api.front_frame()
                launched = apps_api.launch(max_length_app_id)
                assert launched.result == "OK", (
                    f"Unexpected launch result: {launched.result!r}"
                )
                boundary_frame = wait_for_stable(
                    "stable running screen for the 63-character app",
                    streaming_api.front_frame,
                    lambda frame: frame.digest(),
                    predicate=lambda frame: (frame.digest() != initial_frame.digest()),
                    stable_samples=4,
                    timeout=5,
                    interval=0.2,
                )
                boundary_frame.attach("63-character app launch result")
                assert boundary_frame.digest() == control_frame.digest(), (
                    "The maximum-length app did not reach the running screen: "
                    f"control={control_frame.digest()}, "
                    f"boundary={boundary_frame.digest()}"
                )
                _assert_running_app(apps_api, max_length_app_id)

            with allure.step("Stop the boundary-length application"):
                stopped = apps_api.quit()
                assert stopped.result == "OK", (
                    f"Unexpected quit result: {stopped.result!r}"
                )
                _wait_for_launcher_exit(persistent_cli_connection)
        finally:
            _stop_launcher_if_running(
                apps_api,
                persistent_cli_connection,
            )
            apps_api.delete_app_raw(control_app_id)
            apps_api.delete_app_raw(max_length_app_id)

    @allure.title("POST /api/apps/launch replaces a running JS app")
    @pytest.mark.regression
    def test_launch_replaces_running_app(
        self,
        apps_api: AppsAPI,
        storage_api: StorageAPI,
        persistent_cli_connection: SimpleCLIConnection,
    ):
        first_app_id = f"test.apps.{uuid.uuid4().hex[:12]}"
        second_app_id = f"test.apps.{uuid.uuid4().hex[:12]}"
        first_token = uuid.uuid4().hex
        second_token = uuid.uuid4().hex
        first_storage_path = _local_storage_path(first_app_id)
        second_storage_path = _local_storage_path(second_app_id)

        try:
            with allure.step("Install two observable JavaScript apps"):
                first_storage_path = _install_observable_app(
                    apps_api,
                    storage_api,
                    first_app_id,
                    first_token,
                )
                second_storage_path = _install_observable_app(
                    apps_api,
                    storage_api,
                    second_app_id,
                    second_token,
                )

            with allure.step("Launch the first application"):
                first_launch = apps_api.launch(first_app_id)
                assert first_launch.result == "OK", (
                    f"Unexpected first launch result: {first_launch.result!r}"
                )
                first_payload = _wait_for_launch_marker(
                    storage_api,
                    first_storage_path,
                    first_token,
                )
                assert first_payload["data"][
                    "integration_launch_count"
                ] == "1", f"Unexpected first launch: {first_payload!r}"
                _assert_running_app(apps_api, first_app_id)

            with allure.step("Replace it with the second application"):
                second_launch = apps_api.launch(second_app_id)
                assert second_launch.result == "OK", (
                    "Unexpected replacement launch result: "
                    f"{second_launch.result!r}"
                )
                second_payload = _wait_for_launch_marker(
                    storage_api,
                    second_storage_path,
                    second_token,
                )
                assert second_payload["data"][
                    "integration_launch_count"
                ] == "1", f"Unexpected replacement launch: {second_payload!r}"
                _assert_running_app(apps_api, second_app_id)

                first_payload = _read_local_storage(
                    storage_api,
                    first_storage_path,
                )
                assert first_payload is not None
                assert first_payload["data"][
                    "integration_launch_count"
                ] == "1", (
                    "The first application was unexpectedly relaunched: "
                    f"{first_payload!r}"
                )

            with allure.step("Quit the replacement application"):
                stopped = apps_api.quit()
                assert stopped.result == "OK", (
                    f"Unexpected quit result: {stopped.result!r}"
                )
                _wait_for_launcher_exit(persistent_cli_connection)
                _assert_no_running_app(apps_api)
        finally:
            _cleanup_observable_app(
                apps_api,
                storage_api,
                persistent_cli_connection,
                first_app_id,
                first_storage_path,
            )
            _cleanup_observable_app(
                apps_api,
                storage_api,
                persistent_cli_connection,
                second_app_id,
                second_storage_path,
            )

    @allure.title("An installed application is available to launch")
    @pytest.mark.cli
    def test_installed_app_can_be_launched(
        self,
        apps_api: AppsAPI,
        storage_api: StorageAPI,
        streaming_api,
        persistent_cli_connection,
        test_app_id: str,
    ):
        launch_token = uuid.uuid4().hex
        storage_path = (
            "/ext/apps_data/jsrunner/"
            f"{test_app_id}.localstorage.json"
        )
        script = (
            "localStorage.setItem("
            f"'integration_launch', '{launch_token}'"
            ");\n"
        ).encode("utf-8")
        package, _ = _build_app_package(
            test_app_id,
            main_script=script,
        )

        storage_api.remove_raw(storage_path)
        try:
            with allure.step(
                "Install an application with an observable script"
            ):
                staged = apps_api.stage(package)
                apps_api.install(staged.install_key)

            with allure.step("Open the installed app in the device launcher"):
                initial_frame = streaming_api.front_frame()
                output = persistent_cli_connection.execute_command(
                    f"loader open js_app_launcher {test_app_id}"
                )
                assert "Failed to launch" not in output, (
                    f"Launcher rejected the installed app: {output!r}"
                )

                initial_digest = initial_frame.digest()
                launcher_frame = wait_for_stable(
                    "stable JS app launcher screen",
                    streaming_api.front_frame,
                    lambda frame: frame.digest(),
                    predicate=lambda frame: frame.digest() != initial_digest,
                    stable_samples=3,
                    timeout=5,
                    interval=0.2,
                )
                launcher_frame.attach("Installed JS app launcher")

            with allure.step("Start the application and observe main.js"):
                start_output = persistent_cli_connection.execute_command(
                    "input send InputKeyStart InputTypeShort"
                )
                assert "Usage:" not in start_output, (
                    f"Failed to inject Start selection: {start_output!r}"
                )
                marker_response = wait_for(
                    "installed main.js launch marker",
                    lambda: storage_api.read(storage_path),
                    lambda response: response.status_code == 200,
                    timeout=10,
                    interval=0.2,
                )
                payload = marker_response.json()
                assert payload == {
                    "format_version": 1,
                    "data": {"integration_launch": launch_token},
                }, f"Unexpected launch marker: {payload!r}"
        finally:
            persistent_cli_connection.execute_command("loader kill")
            storage_api.remove_raw(storage_path)

    @allure.title("A plain TAR application package can be installed")
    @pytest.mark.regression
    def test_plain_tar_package(
        self,
        apps_api: AppsAPI,
        test_app_id: str,
    ):
        package, _ = _build_app_package(test_app_id, gzip=False)

        with allure.step("Stage and install a plain TAR package"):
            staged = apps_api.stage(package)
            assert staged.staged.id == test_app_id, (
                f"Unexpected staged app: {staged.staged!r}"
            )
            installed = apps_api.install(staged.install_key)
            assert installed.result == "OK", (
                f"Unexpected install result: {installed.result!r}"
            )

        with allure.step("Verify the TAR application is listed"):
            listed = _find_app(
                apps_api.list_apps().apps,
                test_app_id,
            )
            assert listed is not None, (
                "Application installed from plain TAR is absent"
            )

    @allure.title("Staging an update reports and replaces the installed app")
    def test_replace_installed_app(
        self,
        apps_api: AppsAPI,
        test_app_id: str,
    ):
        version_one, _ = _build_app_package(
            test_app_id,
            version="1.0.0",
        )
        version_two, _ = _build_app_package(
            test_app_id,
            version="2.0.0",
        )

        with allure.step("Install version 1"):
            first_stage = apps_api.stage(version_one)
            apps_api.install(first_stage.install_key)

        with allure.step("Stage version 2 and inspect replacement metadata"):
            second_stage = apps_api.stage(version_two)
            _assert_app_metadata(
                second_stage.staged,
                test_app_id,
                "2.0.0",
            )
            assert second_stage.installed is not None, (
                "Stage response omitted metadata for the installed version"
            )
            _assert_app_metadata(
                second_stage.installed,
                test_app_id,
                "1.0.0",
            )

            before_install = _find_app(
                apps_api.list_apps().apps,
                test_app_id,
            )
            assert before_install is not None, (
                "Installed version disappeared while update was staged"
            )
            assert before_install.version == "1.0.0", (
                f"Staging changed installed version: {before_install!r}"
            )

        with allure.step("Install and verify version 2"):
            apps_api.install(second_stage.install_key)
            after_install = _find_app(
                apps_api.list_apps().apps,
                test_app_id,
            )
            assert after_install is not None, (
                "Updated application is absent from the registry"
            )
            _assert_app_metadata(
                after_install,
                test_app_id,
                "2.0.0",
            )

    @allure.title("Install allows a same or older application version")
    @pytest.mark.parametrize("candidate_version", ["2.0.0", "1.9.9"])
    @pytest.mark.regression
    def test_install_allows_non_newer_version(
        self,
        apps_api: AppsAPI,
        test_app_id: str,
        candidate_version: str,
    ):
        baseline_package, _ = _build_app_package(
            test_app_id,
            version="2.0.0",
        )
        candidate_package, _ = _build_app_package(
            test_app_id,
            version=candidate_version,
        )

        with allure.step("Install the current application version"):
            baseline_stage = apps_api.stage(baseline_package)
            apps_api.install(baseline_stage.install_key)

        with allure.step(
            f"Install non-newer version {candidate_version}"
        ):
            candidate_stage = apps_api.stage(candidate_package)
            response = apps_api.install(candidate_stage.install_key)
            assert response.result == "OK", (
                f"Unexpected install result: {response.result!r}"
            )

        with allure.step("Verify the selected version replaced the app"):
            installed = _find_app(
                apps_api.list_apps().apps,
                test_app_id,
            )
            assert installed is not None, (
                "Application disappeared after replacing its version"
            )
            assert installed.version == candidate_version, (
                f"Installed version is {installed.version!r}, "
                f"expected {candidate_version!r}"
            )

    @allure.title("Invalid update keeps the installed application intact")
    def test_invalid_update_preserves_installed_app(
        self,
        apps_api: AppsAPI,
        storage_api: StorageAPI,
        test_app_id: str,
    ):
        baseline_package, baseline_script = _build_app_package(
            test_app_id,
            version="1.0.0",
        )
        invalid_update, _ = _build_app_package(
            test_app_id,
            version="2.0.0",
            include_main=False,
        )

        with allure.step("Install a valid baseline application"):
            baseline_stage = apps_api.stage(baseline_package)
            apps_api.install(baseline_stage.install_key)

        with allure.step("Reject an invalid update package"):
            response = apps_api.stage_raw(invalid_update)
            assert response.status_code == 400, (
                f"Invalid update returned HTTP {response.status_code}: "
                f"{response.text[:200]!r}"
            )

        with allure.step("Verify the baseline metadata and script remain"):
            installed = _find_app(
                apps_api.list_apps().apps,
                test_app_id,
            )
            assert installed is not None, (
                "Installed application disappeared after invalid update"
            )
            assert installed.version == "1.0.0", (
                f"Installed version changed after invalid update: "
                f"{installed.version!r}"
            )
            script_response = storage_api.read(
                f"/ext/user_assets/{test_app_id}/scripts/main.js"
            )
            assert script_response.status_code == 200, (
                f"Baseline main.js returned HTTP "
                f"{script_response.status_code}: "
                f"{script_response.text[:200]!r}"
            )
            assert script_response.content == baseline_script, (
                "Baseline main.js changed after invalid update: "
                f"{script_response.content!r}"
            )

    @allure.title("Optional manifest fields use documented defaults")
    @pytest.mark.regression
    def test_optional_manifest_defaults(
        self,
        apps_api: AppsAPI,
        test_app_id: str,
    ):
        package, _ = _build_app_package(
            test_app_id,
            include_optional_manifest_fields=False,
        )

        with allure.step("Stage a manifest containing required fields only"):
            staged = apps_api.stage(package)
            assert staged.staged.author == "", (
                f"Unexpected default author: {staged.staged.author!r}"
            )
            assert staged.staged.description == "", (
                "Unexpected default description: "
                f"{staged.staged.description!r}"
            )
            assert staged.staged.is_debug is False, (
                f"Unexpected default debug flag: {staged.staged.is_debug!r}"
            )

        with allure.step("Install and verify the default metadata"):
            apps_api.install(staged.install_key)
            installed = _find_app(
                apps_api.list_apps().apps,
                test_app_id,
            )
            assert installed is not None, (
                "Application with a minimal manifest was not installed"
            )
            assert installed.author == "", (
                f"Unexpected installed author: {installed.author!r}"
            )
            assert installed.description == "", (
                "Unexpected installed description: "
                f"{installed.description!r}"
            )
            assert installed.is_debug is False, (
                f"Unexpected installed debug flag: {installed.is_debug!r}"
            )

    @allure.title("A newer staged package invalidates the previous key")
    @pytest.mark.regression
    def test_new_stage_invalidates_previous_install_key(
        self,
        apps_api: AppsAPI,
    ):
        first_id = f"test.stage.{uuid.uuid4().hex[:12]}"
        second_id = f"test.stage.{uuid.uuid4().hex[:12]}"
        first_package, _ = _build_app_package(first_id)
        second_package, _ = _build_app_package(second_id)

        try:
            with allure.step("Stage two different packages"):
                first_stage = apps_api.stage(first_package)
                second_stage = apps_api.stage(second_package)
                assert first_stage.install_key != second_stage.install_key, (
                    "Consecutive stages returned the same install key: "
                    f"{first_stage.install_key}"
                )

            with allure.step("Reject the superseded key"):
                superseded = apps_api.install_raw(
                    first_stage.install_key
                )
                assert superseded.status_code == 400, (
                    f"Superseded key returned HTTP "
                    f"{superseded.status_code}: "
                    f"{superseded.text[:200]!r}"
                )

            with allure.step("Accept the current key only"):
                apps_api.install(second_stage.install_key)
                app_ids = {
                    app.id for app in apps_api.list_apps().apps
                }
                assert first_id not in app_ids, (
                    f"Superseded app was installed: {app_ids!r}"
                )
                assert second_id in app_ids, (
                    f"Current staged app was not installed: {app_ids!r}"
                )
        finally:
            for app_id in (first_id, second_id):
                cleanup = apps_api.delete_app_raw(app_id)
                assert cleanup.status_code in {200, 404}, (
                    f"Failed to clean up {app_id!r}: "
                    f"HTTP {cleanup.status_code}, "
                    f"body={cleanup.text[:200]!r}"
                )

    @allure.title("POST /api/apps/install validates the installation key")
    @pytest.mark.parametrize(
        "install_key",
        [None, 0, -1, "not-a-number", "123suffix", "4294967296"],
    )
    @pytest.mark.regression
    def test_install_key_validation(
        self,
        apps_api: AppsAPI,
        install_key: int | str | None,
    ):
        response = apps_api.install_raw(install_key)

        assert response.status_code == 400, (
            f"install_key={install_key!r} returned HTTP "
            f"{response.status_code}: {response.text[:200]!r}"
        )

    @allure.title("A wrong key does not invalidate the current staged app")
    def test_wrong_key_preserves_current_install_key(
        self,
        apps_api: AppsAPI,
        test_app_id: str,
    ):
        package, _ = _build_app_package(test_app_id)
        staged = apps_api.stage(package)
        wrong_key = staged.install_key + 1

        with allure.step("Reject a key that does not match the staged app"):
            rejected = apps_api.install_raw(wrong_key)
            assert rejected.status_code == 400, (
                f"Wrong key returned HTTP {rejected.status_code}: "
                f"{rejected.text[:200]!r}"
            )

        with allure.step("Accept the original installation key"):
            installed = apps_api.install(staged.install_key)
            assert installed.result == "OK", (
                f"Original key was not accepted: {installed!r}"
            )
            app_ids = {app.id for app in apps_api.list_apps().apps}
            assert test_app_id in app_ids, (
                f"Installed app is absent from list: {app_ids!r}"
            )

    @allure.title("A failed stage invalidates the previous install key")
    @pytest.mark.regression
    def test_failed_stage_invalidates_previous_key(
        self,
        apps_api: AppsAPI,
    ):
        app_id = f"test.failed.stage.{uuid.uuid4().hex[:7]}"
        package, _ = _build_app_package(app_id)

        with allure.step("Stage a valid application"):
            staged = apps_api.stage(package)

        with allure.step("Start a new stage operation that fails"):
            failed_stage = apps_api.stage_raw(b"invalid replacement archive")
            assert failed_stage.status_code == 400, (
                f"Invalid stage returned HTTP {failed_stage.status_code}: "
                f"{failed_stage.text[:200]!r}"
            )

        with allure.step("Reject the key belonging to cleared staging data"):
            stale_key = apps_api.install_raw(staged.install_key)
            assert stale_key.status_code == 400, (
                f"Stale key returned HTTP {stale_key.status_code}: "
                f"{stale_key.text[:200]!r}"
            )
            app_ids = {app.id for app in apps_api.list_apps().apps}
            assert app_id not in app_ids, (
                f"App from a cleared stage was installed: {app_ids!r}"
            )

    @allure.title("POST /api/apps/stage rejects invalid packages")
    @pytest.mark.parametrize(
        "case",
        [
            "empty",
            "not_archive",
            "no_application",
            "missing_main",
            "mismatched_id",
            "invalid_id",
            # TODO: Re-enable with the separate manifest validation work.
            # "invalid_version",
        ],
    )
    @pytest.mark.regression
    def test_stage_rejects_invalid_package(
        self,
        apps_api: AppsAPI,
        case: str,
    ):
        valid_id = f"test.invalid.{uuid.uuid4().hex[:10]}"
        if case == "empty":
            package = b""
            expected_error_code = None
        elif case == "not_archive":
            package = b"this is not a tar archive"
            expected_error_code = "unpack_error"
        elif case == "no_application":
            package = _build_non_app_package()
            expected_error_code = "manifest_error"
        elif case == "missing_main":
            package, _ = _build_app_package(
                valid_id,
                include_main=False,
            )
            expected_error_code = "manifest_error"
        elif case == "mismatched_id":
            package, _ = _build_app_package(
                valid_id,
                manifest_id=f"other.apps.{uuid.uuid4().hex[:10]}",
            )
            expected_error_code = "manifest_error"
        elif case == "invalid_id":
            package, _ = _build_app_package(".hidden")
            expected_error_code = "manifest_error"
        elif case == "invalid_version":
            package, _ = _build_app_package(
                valid_id,
                version="not-semver",
            )
            expected_error_code = "manifest_error"
        else:
            raise AssertionError(f"Unknown invalid package case: {case!r}")

        response = None
        try:
            response = apps_api.stage_raw(package)

            with allure.step(f"Verify rejection for {case}"):
                assert response.status_code == 400, (
                    f"Invalid package {case!r} returned HTTP "
                    f"{response.status_code}: {response.text[:200]!r}"
                )
                payload = response.json()
                assert payload.get("error"), (
                    f"Invalid package response has no error: {payload!r}"
                )
                if expected_error_code is not None:
                    assert payload.get("error_code") == expected_error_code, (
                        f"Unexpected error code for {case!r}: {payload!r}"
                    )
        finally:
            if response is not None and response.status_code == 200:
                apps_api.stage_raw(b"cleanup invalid archive")

    @allure.title("Manifest requires every mandatory field")
    @pytest.mark.parametrize(
        "missing_field",
        ["format_version", "id", "name", "version"],
    )
    @pytest.mark.regression
    def test_manifest_required_fields(
        self,
        apps_api: AppsAPI,
        missing_field: str,
    ):
        app_id = f"test.required.{uuid.uuid4().hex[:9]}"
        package, _ = _build_app_package(
            app_id,
            missing_manifest_fields=(missing_field,),
        )

        response = apps_api.stage_raw(package)

        assert response.status_code == 400, (
            f"Manifest without {missing_field!r} returned HTTP "
            f"{response.status_code}: {response.text[:200]!r}"
        )
        assert response.json().get("error_code") == "manifest_error", (
            f"Unexpected response for missing {missing_field!r}: "
            f"{response.text[:200]!r}"
        )

    @allure.title("Manifest heap size enforces the documented boundaries")
    @pytest.mark.parametrize(
        ("heap_size_kib", "expected_status"),
        [(1, 200), (512, 200), (0, 400), (513, 400)],
    )
    @pytest.mark.regression
    def test_manifest_heap_size_boundaries(
        self,
        apps_api: AppsAPI,
        heap_size_kib: int,
        expected_status: int,
    ):
        app_id = f"test.heap.{uuid.uuid4().hex[:12]}"
        package, _ = _build_app_package(
            app_id,
            manifest_updates={"heap_size_kib": heap_size_kib},
        )

        try:
            response = apps_api.stage_raw(package)

            assert response.status_code == expected_status, (
                f"heap_size_kib={heap_size_kib} returned HTTP "
                f"{response.status_code}, expected {expected_status}: "
                f"{response.text[:200]!r}"
            )
            if expected_status == 400:
                assert response.json().get("error_code") == (
                    "manifest_error"
                ), f"Unexpected rejection: {response.text[:200]!r}"
        finally:
            # Clear a successfully staged boundary package.
            apps_api.stage_raw(b"cleanup invalid archive")

    @allure.title("POST /api/apps/stage rejects parent path segments")
    def test_stage_rejects_parent_path_segments(
        self,
        apps_api: AppsAPI,
        storage_api: StorageAPI,
    ):
        app_id = f"test.traversal.{uuid.uuid4().hex[:8]}"
        marker_name = f"traversal-{uuid.uuid4().hex[:12]}.txt"
        marker_path = f"/ext/js_app_installer/{marker_name}"
        archive_path = f"{app_id}/../../{marker_name}"
        marker_content = b"integration traversal marker"
        package, _ = _build_app_package(
            app_id,
            extra_files={archive_path: marker_content},
        )

        try:
            with allure.step(
                "Verify the marker does not exist before staging"
            ):
                before = storage_api.read(marker_path)
                assert before.status_code == 400, (
                    f"Traversal marker already exists at {marker_path!r}: "
                    f"HTTP {before.status_code}"
                )

            response = apps_api.stage_raw(package)

            with allure.step("Verify ../../ cannot escape the staging folder"):
                marker = storage_api.read(marker_path)
                issues = []
                if response.status_code != 400:
                    issues.append(
                        f"archive path {archive_path!r} returned HTTP "
                        f"{response.status_code}; body={response.text[:200]!r}"
                    )
                if marker.status_code == 200:
                    issues.append(
                        f"archive created {marker_path!r} outside staging "
                        f"with content {marker.content!r}"
                    )
                elif marker.status_code != 400:
                    issues.append(
                        f"marker lookup returned unexpected HTTP "
                        f"{marker.status_code}: {marker.text[:200]!r}"
                    )
                assert not issues, (
                    "Archive path traversal was not safely rejected:\n- "
                    + "\n- ".join(issues)
                )
        finally:
            storage_api.remove_raw(marker_path)
            apps_api.stage_raw(b"cleanup invalid archive")

    @allure.title("Application IDs enforce the documented 63-char limit")
    def test_app_id_length_boundary(self, apps_api: AppsAPI):
        valid_id = build_app_id(63)
        invalid_id = f"{valid_id}x"
        valid_package, _ = _build_app_package(valid_id)
        invalid_package, _ = _build_app_package(invalid_id)

        try:
            with allure.step("Accept a 63-character application ID"):
                accepted = apps_api.stage(valid_package)
                assert accepted.staged.id == valid_id, (
                    f"Unexpected staged ID: {accepted.staged.id!r}"
                )
                apps_api.install(accepted.install_key)

            with allure.step("Reject a 64-character application ID"):
                rejected = apps_api.stage_raw(invalid_package)
                assert rejected.status_code == 400, (
                    f"64-character ID returned HTTP "
                    f"{rejected.status_code}: {rejected.text[:200]!r}"
                )
                assert rejected.json().get("error_code") == (
                    "manifest_error"
                ), f"Unexpected rejection: {rejected.text[:200]!r}"
        finally:
            cleanup = apps_api.delete_app_raw(valid_id)
            assert cleanup.status_code in {200, 404}, (
                f"Failed to clean up {valid_id!r}: "
                f"HTTP {cleanup.status_code}, "
                f"body={cleanup.text[:200]!r}"
            )

    @allure.title("Staging rejects invalid IDs with matching archive roots")
    @pytest.mark.parametrize("app_id", INVALID_ARCHIVE_APP_IDS)
    def test_stage_rejects_invalid_app_id(self, apps_api: AppsAPI, app_id: str):
        package, _ = _build_app_package(app_id)
        response = apps_api.stage_raw(package)
        try:
            with allure.step(f"Reject manifest ID {app_id!r}"):
                assert response.status_code == 400, (
                    f"Staging ID {app_id!r} returned HTTP "
                    f"{response.status_code}: {response.text[:200]!r}"
                )
                assert (
                    response.json().get("error_code") == "manifest_error"
                ), f"Unexpected stage rejection: {response.text[:200]!r}"
        finally:
            if response.status_code == 200:
                apps_api.stage_raw(b"cleanup invalid archive")

    @allure.title("DELETE /api/apps validates IDs and missing applications")
    @pytest.mark.regression
    def test_delete_validation(self, apps_api: AppsAPI):
        cases = (
            (None, 400, "missing id"),
            (".hidden", 404, "leading period"),
            ("bad/id", 404, "path separator"),
            ("a.b." + "x" * 60, 404, "id longer than 63 characters"),
            (
                f"test.absent.{uuid.uuid4().hex[:10]}",
                404,
                "valid missing id",
            ),
        )

        for app_id, expected_status, reason in cases:
            with allure.step(f"Delete rejects {reason}"):
                response = apps_api.delete_app_raw(app_id)
                assert response.status_code == expected_status, (
                    f"DELETE app_id={app_id!r} returned HTTP "
                    f"{response.status_code}, expected {expected_status}: "
                    f"{response.text[:200]!r}"
                )
