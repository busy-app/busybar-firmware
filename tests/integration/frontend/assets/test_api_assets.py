from pathlib import Path
from time import sleep
import string
import uuid

import allure
import pytest
import requests

from clients.api import AssetsAPI, SettingsAPI, StorageAPI


pytestmark = [
    pytest.mark.bsb_metadata(
        suite="Integration",
        level="Integration",
        intent="Product",
        interfaces=("Device API",),
        transports=("LAN REST",),
    ),
]

ASSETS_DIR = Path(__file__).resolve().parents[2] / "assets"
REQUIRED_SHARED_FONTS = [
    "busy_bold_10.font",
    "busy_bold_7.font",
    "busy_condensed_7.font",
    "busy_regular_14.font",
    "busy_regular_5.font",
    "busy_regular_7.font",
    "busy_regular_9.font",
    "busy_superscript_7.font",
    "busy_tiny.font",
]


@pytest.fixture
def low_volume(settings_api: SettingsAPI):
    """Set volume to a low level (10) so audio tests don't blast the room."""
    settings_api.set_volume(10)


@pytest.fixture
def asset_cleanup(assets_api: AssetsAPI):
    """Track app_ids and delete their assets in teardown."""
    app_ids: list[str] = []

    def register(app_id: str) -> str:
        app_ids.append(app_id)
        return app_id

    yield register

    for registered_id in app_ids:
        try:
            assets_api.delete_assets(registered_id)
        except requests.exceptions.RequestException as exc:
            allure.attach(
                f"Asset cleanup failed for {registered_id}: {exc}",
                name="Asset Cleanup Error",
                attachment_type=allure.attachment_type.TEXT,
            )


@allure.epic("BusyBar & Local Control")
@allure.feature("Display/assets/screen")
@allure.story("Assets")
@pytest.mark.api
@pytest.mark.frontend
class TestAssetsManagement:
    """Test cases for asset upload and deletion endpoints."""

    @allure.title("POST /api/assets/upload")
    def test_api_assets_upload(self, assets_api: AssetsAPI):
        """Test POST /api/assets/upload endpoint"""
        test_app_id = "test_app"
        test_filename = "test_asset.txt"
        test_content = b"Test asset content"

        assets_api.upload_asset(test_app_id, test_filename, test_content)

    @allure.title("DELETE /api/assets/upload")
    def test_api_assets_delete(self, assets_api: AssetsAPI):
        """Test DELETE /api/assets/upload endpoint"""
        test_app_id = "test_app"

        assets_api.delete_assets(test_app_id)

    @allure.title("Assets accept application names up to 63 characters")
    @pytest.mark.parametrize("length", [1, 32, 33, 63])
    def test_application_name_boundaries(
        self, assets_api: AssetsAPI, storage_api: StorageAPI, length: int
    ):
        existing = {item.name for item in storage_api.list("/ext/user_assets").list}
        app_name = (
            next(value for value in string.ascii_letters if value not in existing)
            if length == 1
            else ("Test_assets_" + uuid.uuid4().hex).ljust(length, "a")[:length]
        )
        directory = f"/ext/user_assets/{app_name}"
        filename = "boundary.txt"
        content = f"Asset for {app_name}".encode()
        try:
            with allure.step(
                f"Upload and read an asset under a {length}-character name"
            ):
                assets_api.upload_asset(app_name, filename, content)
                actual = storage_api.read(f"{directory}/{filename}")
                assert actual.status_code == 200, (
                    f"Asset read returned HTTP {actual.status_code}: {actual.text[:200]!r}"
                )
                assert (
                    actual.content == content
                ), f"Unexpected asset content: {actual.content!r}, expected {content!r}"
            with allure.step("Delete assets using the complete application name"):
                assets_api.delete_assets(app_name)
                remaining = {
                    item.name for item in storage_api.list("/ext/user_assets").list
                }
                assert (
                    app_name not in remaining
                ), f"Deleted application assets remain: {app_name!r}, entries={remaining!r}"
        finally:
            storage_api.remove_raw(directory)

    @allure.title("Assets reject 64-character names without truncating them")
    @pytest.mark.parametrize("method", ["POST", "DELETE"])
    def test_application_name_overflow(
        self,
        assets_api: AssetsAPI,
        storage_api: StorageAPI,
        web_session,
        web_base_url: str,
        method: str,
    ):
        control_name = ("Test_assets_" + uuid.uuid4().hex).ljust(63, "a")
        invalid_name = control_name + "x"
        filename = "boundary.txt"
        content = b"The valid 63-character asset must remain unchanged"
        try:
            assets_api.upload_asset(control_name, filename, content)
            with allure.step(f"Reject {method} with a 64-character application name"):
                response = web_session.request(
                    method,
                    f"{web_base_url}/api/assets/upload",
                    params={"application_name": invalid_name, "file": filename},
                    data=b"Invalid replacement" if method == "POST" else None,
                    headers={"Content-Type": "application/octet-stream"},
                )
                assert response.status_code == 400, (
                    f"{method} accepted a 64-character name: "
                    f"HTTP {response.status_code}, {response.text[:200]!r}"
                )
            with allure.step(
                "Verify the valid prefix was neither overwritten nor deleted"
            ):
                actual = storage_api.read(f"/ext/user_assets/{control_name}/{filename}")
                assert actual.status_code == 200, (
                    f"Valid prefix asset read returned HTTP {actual.status_code}: "
                    f"{actual.text[:200]!r}"
                )
                assert (
                    actual.content == content
                ), f"Valid prefix asset changed: {actual.content!r}, expected {content!r}"
                remaining = {
                    item.name for item in storage_api.list("/ext/user_assets").list
                }
                assert (
                    invalid_name not in remaining
                ), f"Rejected name created an asset directory: {invalid_name!r}"
        finally:
            storage_api.remove_raw(f"/ext/user_assets/{invalid_name}")
            storage_api.remove_raw(f"/ext/user_assets/{control_name}")

    @allure.title("POST /api/assets/upload (re-upload replaces the file)")
    @pytest.mark.regression
    def test_api_assets_reupload_replaces(
        self, assets_api: AssetsAPI, storage_api: StorageAPI, asset_cleanup
    ):
        """Uploading the same asset twice replaces the previous content"""
        test_app_id = asset_cleanup("test_asset_reupload")
        test_filename = "reupload_test.txt"
        asset_path = f"/ext/user_assets/{test_app_id}/{test_filename}"
        first_content = b"First upload content, long enough to detect leftovers"
        # Shorter than the first upload: appending or a partial
        # overwrite would leave the file longer than this.
        second_content = b"Second upload"

        with allure.step(f"Upload asset: {asset_path}"):
            assets_api.upload_asset(test_app_id, test_filename, first_content)

        with allure.step("Upload the same asset again with different content"):
            assets_api.upload_asset(test_app_id, test_filename, second_content)

        with allure.step("Verify the asset holds only the second content"):
            read_response = storage_api.read(asset_path)
            assert read_response.status_code == 200, (
                f"Expected 200, got {read_response.status_code}"
            )
            assert read_response.content == second_content, (
                f"Expected {second_content!r}, got {read_response.content!r}"
            )


@allure.epic("BusyBar & Local Control")
@allure.feature("Display/assets/screen")
@allure.story("Assets")
@pytest.mark.api
@pytest.mark.frontend
class TestDisplayDraw:
    """Test cases for display draw and clear endpoints."""

    @allure.title("POST /api/display/draw")
    def test_api_display_draw(self, assets_api: AssetsAPI):
        """Test POST /api/display/draw endpoint"""
        elements = [
            {
                "id": "1",
                "timeout": 5,
                "type": "text",
                "text": "Hello API Test",
                "x": 36,
                "y": 10,
                "align": "center",
                "font": "normal",
                "color": "#FFFFFFFF",
                "display": "front",
            }
        ]

        assets_api.draw("test_app", elements)
        assets_api.clear_display()

    @allure.title("POST /api/display/draw (image)")
    @pytest.mark.regression
    def test_api_display_draw_image(
        self, assets_api: AssetsAPI, asset_cleanup
    ):
        """Test POST /api/display/draw endpoint with image element"""
        test_app_id = asset_cleanup("test_display_img")
        test_image_file = "img.png"
        image_path = ASSETS_DIR / test_image_file

        assert image_path.exists(), f"Test image not found: {image_path}"

        with allure.step(f"Upload test image: {test_image_file}"):
            with open(image_path, "rb") as f:
                image_content = f.read()

            assets_api.upload_asset(
                test_app_id, test_image_file, image_content, timeout=5
            )

        sleep(5)

        elements = [
            {
                "id": "img",
                "type": "image",
                "path": test_image_file,
                "x": 0,
                "y": 0,
            }
        ]

        assets_api.draw(test_app_id, elements)
        assets_api.clear_display()

    @allure.title("DELETE /api/display/draw")
    @pytest.mark.regression
    def test_api_display_clear(self, assets_api: AssetsAPI):
        """Test DELETE /api/display/draw endpoint"""
        assets_api.clear_display()

    @allure.title("POST /api/display/draw (malformed JSON)")
    @pytest.mark.regression
    def test_api_malformed_json(self, api_session, web_base_url):
        """Test API endpoints with malformed JSON"""
        malformed_json = '{"invalid": "json", "missing": quote}'

        with allure.step("Send malformed JSON to display/draw"):
            response = api_session.post(
                f"{web_base_url}/api/display/draw",
                data=malformed_json,
                headers={"Content-Type": "application/json"},
                timeout=10,
            )

        assert response.status_code == 400


@allure.epic("BusyBar & Local Control")
@allure.feature("Audio playback")
@allure.story("Playback lifecycle")
@pytest.mark.api
@pytest.mark.frontend
class TestAudioPlay:
    """Test cases for audio playback control endpoints."""

    @allure.title("POST /api/audio/play ({audio_format})")
    @pytest.mark.parametrize("audio_format", ["snd", "wav", "mp3"])
    def test_api_audio_play(
        self, assets_api: AssetsAPI, low_volume, asset_cleanup, audio_format: str
    ):
        """Uploaded audio should still be playing after amplifier warmup."""
        test_app_id = asset_cleanup("test_audio_play1")
        audio_path = ASSETS_DIR / f"smb_powerup.{audio_format}"

        with allure.step(f"Upload {audio_path.name}"):
            assets_api.upload_asset(
                test_app_id, audio_path.name, audio_path.read_bytes()
            )

        with allure.step(f"Play {audio_path.name}"):
            # Let the volume-change tone from low_volume finish first.
            sleep(0.5)
            assets_api.play_audio(test_app_id, audio_path.name)

        with allure.step("Verify playback is active after warmup"):
            # Stop also succeeds during the 100 ms warmup. Each clip lasts about 1 s.
            sleep(0.3)
            result = assets_api.stop_audio()
            assert result.result == "OK", f"Unexpected stop result: {result.result}"

    @allure.title("DELETE /api/audio/play")
    def test_api_audio_stop(self, assets_api: AssetsAPI):
        """Test DELETE /api/audio/play endpoint"""
        with allure.step("Ensure audio is stopped"):
            response = assets_api.stop_audio_raw()
            assert response.status_code in {200, 410}

        with allure.step("Stop audio while idle returns 410"):
            response = assets_api.stop_audio_raw()
            assert response.status_code == 410

    @allure.title("DELETE /api/audio/play during holdoff period")
    @pytest.mark.regression
    def test_api_audio_stop_holdoff_period(
        self, assets_api: AssetsAPI, low_volume, asset_cleanup
    ):
        """
        Test that DELETE /api/audio/play returns 200 when audio is playing.

        The connection is held by the server until AudioEventPlayEnd fires (async),
        so this also verifies the async stop mechanism end-to-end.
        Stop is issued during the 100ms holdoff period, exercising the holdoff
        cancellation path added to audio.c.
        """
        test_app_id = asset_cleanup("test_audio_stop_holdoff")
        test_audio_file = "ping.snd"
        audio_path = ASSETS_DIR / test_audio_file

        assert audio_path.exists(), f"Test audio file not found: {audio_path}"

        with allure.step(f"Upload {test_audio_file}"):
            with open(audio_path, "rb") as f:
                assets_api.upload_asset(test_app_id, test_audio_file, f.read())

        with allure.step("Play audio"):
            assets_api.play_audio(test_app_id, test_audio_file)

        with allure.step("Stop audio within holdoff window and assert 200"):
            # Called within the 100ms holdoff window; the server holds the
            # connection until PlayEnd fires, then responds 200.
            assets_api.stop_audio()

    @allure.title("DELETE /api/audio/play while audio is playing")
    @pytest.mark.regression
    def test_api_audio_stop_while_playing(
        self, assets_api: AssetsAPI, low_volume, asset_cleanup
    ):
        """
        DELETE /api/audio/play returns 200 when audio is actively playing.

        Uses a 10-second sample so stop is guaranteed to arrive mid-playback.
        """
        test_app_id = asset_cleanup("test_audio_stop_playing")
        test_audio_file = "dooms_gate.snd"
        audio_path = ASSETS_DIR / test_audio_file

        assert audio_path.exists(), f"Test audio file not found: {audio_path}"

        with allure.step(f"Upload {test_audio_file}"):
            with open(audio_path, "rb") as f:
                assets_api.upload_asset(test_app_id, test_audio_file, f.read())

        with allure.step("Play audio"):
            assets_api.play_audio(test_app_id, test_audio_file)
        sleep(3)
        with allure.step("Stop audio while playing and assert 200"):
            result = assets_api.stop_audio()
            assert result.result == "OK"

    @allure.title("POST /api/audio/play (stock_path)")
    @pytest.mark.regression
    def test_api_audio_play_stock_path(
        self, assets_api: AssetsAPI, low_volume
    ):
        """Test POST /api/audio/play with stock_path plays a built-in sound."""
        with allure.step("Play stock sound shared/volume_change.snd"):
            result = assets_api.play_audio(
                "test_audio_stock", stock_path="shared/volume_change.snd"
            )
        assert result.result == "OK"

        # cleanup — audio may already be done; either 200 or 410 is acceptable
        with allure.step("Stop audio if it is still playing"):
            response = assets_api.stop_audio_raw()
            assert response.status_code in {200, 410}


@allure.epic("BusyBar & Local Control")
@allure.feature("Display/assets/screen")
@allure.story("Assets")
@pytest.mark.api
@pytest.mark.frontend
class TestSharedAssetRegressions:
    @allure.title("External shared font assets are deployed")
    @pytest.mark.parametrize("font_name", REQUIRED_SHARED_FONTS)
    @pytest.mark.regression
    def test_shared_font_asset_exists(self, storage_api: StorageAPI, font_name: str):
        response = storage_api.read(f"/ext/apps_assets/shared/fonts/{font_name}")

        assert response.status_code == 200
        assert len(response.content) > 0

    @allure.title("External shared font assets have plausible binary content")
    @pytest.mark.parametrize("font_name", REQUIRED_SHARED_FONTS)
    @pytest.mark.regression
    def test_shared_font_asset_has_plausible_content(
        self, storage_api: StorageAPI, font_name: str
    ):
        response = storage_api.read(f"/ext/apps_assets/shared/fonts/{font_name}")

        assert response.status_code == 200
        assert 8 <= len(response.content) < 65536
        assert len(set(response.content[:64])) > 1

    @allure.title("Text draw smoke covers deployed font renderer path")
    def test_text_draw_font_renderer_smoke(self, assets_api: AssetsAPI, streaming_api):
        elements = [
            {
                "id": "font_smoke",
                "timeout": 5,
                "type": "text",
                "text": "FONT",
                "x": 36,
                "y": 8,
                "align": "center",
                "font": "small",
                "color": "#FFFFFFFF",
                "display": "front",
            }
        ]

        try:
            assets_api.draw("font_renderer_regression", elements, priority=90)
            sleep(1)
            frame = streaming_api.get_screen_bytes(display=0)
            assert any(frame)
        finally:
            assets_api.clear_display_by_app("font_renderer_regression")
