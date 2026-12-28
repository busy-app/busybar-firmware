import base64
import binascii

import allure
import pytest
import yaml

from clients.api import StreamingAPI
from clients.api.streaming import (
    BACK_DISPLAY_HEIGHT,
    BACK_DISPLAY_WIDTH,
    FRONT_DISPLAY_BPP,
    FRONT_DISPLAY_HEIGHT,
    FRONT_DISPLAY_WIDTH,
    raw_to_png,
)
from utils.simple_websocket import websocket_upgrade, websocket_url


FRAME_SIZES = {
    0: FRONT_DISPLAY_WIDTH * FRONT_DISPLAY_HEIGHT * FRONT_DISPLAY_BPP,
    1: BACK_DISPLAY_WIDTH * BACK_DISPLAY_HEIGHT // 2,
}


pytestmark = [
    pytest.mark.bsb_metadata(
        suite="Integration",
        level="Integration",
        intent="Product",
        interfaces=("Device API",),
        transports=("LAN REST",),
    ),
]


def _assert_screen_frame(response, display):
    expected_size = FRAME_SIZES[display]
    with allure.step("Verify text/plain response and HTTP body length"):
        assert (
            response.status_code == 200
        ), f"Display {display}: got {response.status_code}: {response.text[:200]}"
        content_type = response.headers.get("Content-Type", "")
        media_type = content_type.partition(";")[0].strip().lower()
        assert media_type == "text/plain", f"Expected text/plain, got {content_type!r}"
        expected_encoded_size = 4 * ((expected_size + 2) // 3)
        assert len(response.content) == expected_encoded_size, (
            f"Display {display}: expected {expected_encoded_size} base64 bytes, "
            f"got {len(response.content)}"
        )
        content_length = response.headers.get("Content-Length", "")
        length_value = content_length.strip(" \t")
        assert (
            length_value.isascii() and length_value.isdecimal()
        ), f"Invalid Content-Length: {content_length!r}"
        assert int(length_value) == len(
            response.content
        ), f"Content-Length={content_length!r}, received {len(response.content)} bytes"
    with allure.step("Decode strict base64 and verify the raw framebuffer size"):
        try:
            raw = base64.b64decode(response.content, validate=True)
        except binascii.Error as error:
            pytest.fail(f"Display {display}: invalid base64: {error}")
        assert (
            len(raw) == expected_size
        ), f"Display {display}: expected {expected_size} raw bytes, got {len(raw)}"
        allure.attach(
            raw_to_png(raw, display),
            name=f"Display {display} frame",
            attachment_type=allure.attachment_type.PNG,
        )


def _assert_display_error(response):
    with allure.step("Verify invalid display returns a JSON error"):
        assert (
            response.status_code == 400
        ), f"Expected 400, got {response.status_code}: {response.text[:200]}"
        content_type = response.headers.get("Content-Type", "")
        media_type = content_type.partition(";")[0].strip().lower()
        assert (
            media_type == "application/json"
        ), f"Expected application/json, got {content_type!r}"
        body = response.json()
        assert isinstance(body, dict), f"Expected a JSON object, got {body!r}"
        assert (
            isinstance(body.get("error"), str) and body["error"]
        ), f"Expected a nonempty error message, got {body!r}"


@allure.epic("BusyBar & Local Control")
@allure.feature("Display/assets/screen")
@allure.story("Streaming")
class TestStreamingAPI:
    """Test cases for Streaming API endpoints"""

    @allure.title("GET /api/screen (front display)")
    @pytest.mark.api
    @pytest.mark.frontend
    def test_api_screen_front_display(self, streaming_api: StreamingAPI):
        """Front framebuffer is text/plain base64 containing 72x16 BGR pixels."""
        response = streaming_api.get_front_display()
        _assert_screen_frame(response, display=0)

    @allure.title("GET /api/screen (back display)")
    @pytest.mark.api
    @pytest.mark.frontend
    def test_api_screen_back_display(self, streaming_api: StreamingAPI):
        """Back framebuffer is text/plain base64 containing 160x80 packed pixels."""
        response = streaming_api.get_back_display()
        _assert_screen_frame(response, display=1)

    @allure.title("GET /api/screen (invalid display)")
    @pytest.mark.api
    @pytest.mark.frontend
    @pytest.mark.parametrize(
        "display",
        [
            pytest.param(-1, id="negative"),
            pytest.param(2, id="out-of-range"),
            pytest.param("10", id="multiple-digits"),
            pytest.param("01", id="leading-zero"),
            pytest.param("invalid", id="not-a-number"),
            pytest.param("0.0", id="fraction"),
            pytest.param("", id="empty"),
        ],
    )
    def test_api_screen_invalid_display(self, web_session, web_base_url, display):
        response = web_session.get(
            f"{web_base_url}/api/screen", params={"display": display}
        )
        _assert_display_error(response)

    @allure.title("GET /api/screen (missing display)")
    @pytest.mark.api
    @pytest.mark.frontend
    def test_api_screen_missing_display(self, web_session, web_base_url):
        response = web_session.get(f"{web_base_url}/api/screen")
        _assert_display_error(response)

    @allure.title("GET /api/screen (OpenAPI response format)")
    @pytest.mark.api
    @pytest.mark.frontend
    def test_api_screen_openapi_format(self, web_session, web_base_url, system_api):
        with allure.step("Read the OpenAPI contract served by the device"):
            response = web_session.get(f"{web_base_url}/openapi.yaml")
            assert (
                response.status_code == 200
            ), f"Expected 200, got {response.status_code}: {response.text[:200]}"
            specification = yaml.safe_load(response.text)
        with allure.step("Verify text/plain base64 and matching API versions"):
            content = specification["paths"]["/api/screen"]["get"]["responses"]["200"][
                "content"
            ]
            assert set(content) == {"text/plain"}, f"Unexpected media types: {content}"
            frame_schema = specification["components"]["schemas"]["ScreenResponse"]
            assert (frame_schema.get("type"), frame_schema.get("format")) == (
                "string",
                "base64",
            ), f"Unexpected framebuffer schema: {frame_schema}"
            version = system_api.get_version().api_semver
            schema_version = specification["info"]["version"]
            assert (
                schema_version == version
            ), f"OpenAPI version {schema_version!r} differs from device API {version!r}"
