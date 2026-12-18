"""JavaScript Fetch API checks for JS Apps."""

import json
import queue
import re
import time
from pathlib import Path
from textwrap import dedent

import allure
import pytest
import requests
import yaml

from utils.fetch_http_server import (
    CHUNKED_JSON_PAYLOAD,
    FETCH_HTTP11_TIMEOUT_S,
    GC_READER_PAYLOAD,
    HEADERS_PAYLOAD,
    HTTP11_ERROR_RESPONSES,
    HTTP11_HEADER_ERROR_RESPONSES,
    HTTP11_INCOMPLETE_TRAILER_CASES,
    HTTP11_INFORMATIONAL_RESPONSES,
    HTTP11_SUCCESS_RESPONSES,
    NON_BMP_UNICODE_TEXT,
    NOT_FOUND_PAYLOAD,
    REQUEST_RESPONSE,
    TEXT_PAYLOAD,
    UNICODE_TEXT,
)
from utils.js_app_package import build_app_id, build_app_package

pytestmark = [
    pytest.mark.cli,
    pytest.mark.bsb_metadata(
        suite="Integration",
        level="Integration",
        intent="Product",
        interfaces=("CLI", "Device API"),
        transports=("Telnet", "LAN REST"),
    ),
]

UPDATE_DIRECTORY_URL = "https://update.busy.app/busybar-firmware/directory.json"
FETCH_JOB_CAPACITY = 16
FETCH_QUEUE_RECOVERY_BATCHES = 2
FETCH_QUEUE_RECOVERY_TIMEOUT_S = 90
JS_FETCH_HEADER = "X-busybar-fetch"
JS_FETCH_HEADER_VALUE = "js"
LOCAL_API_URL = "http://127.0.0.1/api"
OPENAPI_METHODS = {"GET", "POST", "PUT", "PATCH", "DELETE", "HEAD"}
JS_API_EXACT_OPERATIONS = {
    ("GET", "/api/apps/settings"),
    ("POST", "/api/display/draw"),
    ("DELETE", "/api/display/draw"),
    ("POST", "/api/audio/play"),
    ("DELETE", "/api/audio/play"),
    ("GET", "/api/name"),
    ("GET", "/api/access"),
    ("GET", "/api/wifi/status"),
}
JS_API_FULL_ACCESS_PATHS = {
    "/api/display/brightness",
    "/api/audio/volume",
}
JS_API_FULL_ACCESS_TAGS = {"Busy", "Storage"}
JS_API_GET_ACCESS_TAGS = {"System", "Time"}


@pytest.fixture(scope="class", autouse=True)
def ensure_js_cli_available(request):
    if request.config.getoption("export_js_only"):
        return

    web_base_url = request.getfixturevalue("web_base_url")
    with requests.post(
        f"{web_base_url}/api/apps/quit",
        data=b"",
        timeout=5,
    ) as response:
        assert response.status_code in {200, 409}, (
            f"Failed to release the JS runner: HTTP {response.status_code}, "
            f"body={response.text!r}"
        )


@pytest.fixture(scope="class")
def openapi_operations(request):
    if request.config.getoption("export_js_only"):
        openapi_dir = (
            Path(__file__).resolve().parents[3]
            / "applications"
            / "services"
            / "web_server"
            / "openapi"
        )
        paths = {}
        for fragment_path in openapi_dir.glob("*.yaml"):
            if fragment_path.name == "openapi.yaml":
                continue
            fragment = yaml.safe_load(fragment_path.read_text(encoding="utf-8"))
            paths.update(fragment.get("paths", {}))
        schema = {"paths": paths}
    else:
        web_base_url = request.getfixturevalue("web_base_url")
        response = requests.get(f"{web_base_url}/openapi.yaml", timeout=10)
        response.raise_for_status()
        schema = yaml.safe_load(response.text)
    operations = {
        (method.upper(), path): frozenset(operation.get("tags", []))
        for path, path_item in schema.get("paths", {}).items()
        for method, operation in path_item.items()
        if method.upper() in OPENAPI_METHODS
    }
    assert operations, "OpenAPI schema contains no HTTP operations"

    undocumented_allowed = JS_API_EXACT_OPERATIONS - operations.keys()
    assert not undocumented_allowed, (
        "JS API allowlist contains operations missing from OpenAPI: "
        f"{sorted(undocumented_allowed)!r}"
    )
    undocumented_full_access_paths = JS_API_FULL_ACCESS_PATHS - {
        path for _, path in operations
    }
    assert not undocumented_full_access_paths, (
        "JS API full-access paths are missing from OpenAPI: "
        f"{sorted(undocumented_full_access_paths)!r}"
    )
    return operations


def captured_request(http_server, output, description):
    """Return the request observed by the host or fail with useful context."""
    try:
        return http_server.requests.get(timeout=1)
    except queue.Empty:
        pytest.fail(f"host server captured no {description}; output={output!r}")


def assert_js_fetch_header(captured):
    """Verify that the reserved JS marker occurs exactly once on the wire."""
    marker_items = [
        (name, value)
        for name, value in captured["header_items"]
        if name.lower() == JS_FETCH_HEADER.lower()
    ]
    marker_values = [value for _, value in marker_items]
    assert marker_values == [JS_FETCH_HEADER_VALUE], (
        f"expected one {JS_FETCH_HEADER}: {JS_FETCH_HEADER_VALUE} header, "
        f"got {marker_items!r}"
    )


def concrete_openapi_path(path):
    """Replace path parameters with harmless values suitable for an auth probe."""
    return re.sub(r"\{[^}]+\}", "1", path)


def js_api_operation_is_allowed(operation, tags):
    method, path = operation
    return (
        operation in JS_API_EXACT_OPERATIONS
        or path in JS_API_FULL_ACCESS_PATHS
        or bool(tags & JS_API_FULL_ACCESS_TAGS)
        or (method == "GET" and bool(tags & JS_API_GET_ACCESS_TAGS))
    )


def openapi_access_cases(operations):
    cases = []
    for method, schema_path in sorted(operations):
        case = {
            "method": method,
            "path": concrete_openapi_path(schema_path).removeprefix("/api"),
            "operation": f"{method} {schema_path}",
        }
        if method in {"POST", "PUT"}:
            case["body"] = {}
        cases.append(case)
    return cases


def build_api_access_case(cases, *, forbidden):
    """Build a JS case that verifies the local API authorization decision."""
    failure_condition = "!== 403" if forbidden else "=== 403"
    expectation = "be forbidden" if forbidden else "pass the JS whitelist"
    return dedent(
        f"""
            const cases = {json.dumps(cases)};
            const failures = [];
            for (const testCase of cases) {{
                const options = {{
                    method: testCase.method,
                    headers: {{"X-API-Sem-Ver": "invalid"}}
                }};
                if (testCase.body !== undefined) {{
                    options.headers["Content-Type"] = "application/json";
                    options.body = JSON.stringify(testCase.body);
                }}
                const response = await fetch(
                    {json.dumps(LOCAL_API_URL)} + testCase.path,
                    options
                );
                await response.text();
                if (response.status {failure_condition}) {{
                    failures.push(
                        (testCase.operation ||
                            testCase.method + " " + testCase.path) +
                            " should {expectation}, status=" + response.status
                    );
                }}
            }}
            assert(failures.length === 0, failures.join("; "));
        """
    ).strip()


def build_promise_rejection_check(
    expression, error_type="TypeError", expected_message=None
):
    """Check that an expression returns a Promise rejected with an error object."""
    body = dedent(
        f"""
            const promise = {expression};
            assert(promise instanceof Promise, "expected Promise, got=" + promise);
            let rejection;
            try {{
                await promise;
            }} catch (error) {{
                rejection = error;
            }}
            assert(rejection instanceof {error_type},
                "expected {error_type} rejection, got=" + rejection);
            assert(typeof rejection.message === "string" &&
                rejection.message.length > 0,
                "missing error message: " + rejection);
        """
    ).strip()
    if expected_message is not None:
        body += (
            f"\nassert(rejection.message === {json.dumps(expected_message)},\n"
            '    "error message=" + rejection.message);'
        )
    return body


def build_bytes_check(expression, payload):
    return dedent(
        f"""
            const actual = {expression};
            const expected = {json.dumps(list(payload))};
            assert(actual.length === expected.length,
                "byte count=" + actual.length + ", expected=" + expected.length);
            for (let index = 0; index < expected.length; index++) {{
                assert(actual[index] === expected[index],
                    "byte " + index + "=" + actual[index] +
                    ", expected=" + expected[index]);
            }}
        """
    ).strip()


def build_reader_completion_check(has_error):
    return dedent(
        f"""
            const reader = response.body.getReader();
            const closed = reader.closed.then(
                function() {{ return {{rejected: false}}; }},
                function(error) {{ return {{rejected: true, error: error}}; }}
            );
            const received = [];
            let chunk;
            do {{
                chunk = await reader.read();
                if (!chunk.done) {{
                    assert(chunk.value instanceof Uint8Array,
                        "expected Uint8Array, got=" + chunk.value);
                    for (let index = 0; index < chunk.value.length; index++) {{
                        received.push(chunk.value[index]);
                    }}
                }}
            }} while (!chunk.done);
            const outcome = await closed;
            assert(outcome.rejected === {json.dumps(has_error)},
                "reader.closed=" + JSON.stringify(outcome));
            if (outcome.rejected) {{
                assert(outcome.error instanceof TypeError,
                    "expected TypeError, got=" + outcome.error);
                assert(outcome.error.message === "Stream error",
                    "reader.closed error=" + outcome.error.message);
            }}
            const end = await reader.read();
            assert(end.done === true, "read after completion=" + JSON.stringify(end));
        """
    ).strip()


@allure.epic("BusyBar & Local Control")
@allure.feature("JavaScript applications")
@allure.story("JavaScript Fetch API")
class TestJSFetch:
    """Exercise JS Apps fetch semantics through the real device network."""

    @allure.title("JavaScript fetch performs a GET without a request body.")
    def test_get_text_response(self, js_case_runner, http_server):
        case_name = "get_text_response"
        url = json.dumps(http_server.url("/text"))
        expected_text = json.dumps(TEXT_PAYLOAD.decode("utf-8"))
        body = dedent(
            f"""
                const response = await fetch({url});
                assert(response.status === 200, "status=" + response.status);
                assert(response.statusText === "OK",
                    "statusText=" + response.statusText);
                assert(response.ok === true, "ok=" + response.ok);
                assert(response.type === "basic", "type=" + response.type);
                assert(response.bodyUsed === false, "bodyUsed before read");
                assert(response.headers.has("Content-Type"), "Content-Type missing");
                const text = await response.text();
                assert(text === {expected_text}, "unexpected response text");
                assert(response.bodyUsed === true, "bodyUsed after read");
            """
        ).strip()

        output = js_case_runner(case_name, body)

        with allure.step("Verify the host received a GET without a body"):
            captured = captured_request(http_server, output, "GET request")
            assert captured["version"] == "HTTP/1.1", f"captured={captured!r}"
            assert captured["method"] == "GET", f"captured={captured!r}"
            assert captured["path"] == "/text", f"captured={captured!r}"
            assert captured["body"] == b"", f"captured={captured!r}"

    @allure.title("JavaScript fetch adds one reserved marker header.")
    @pytest.mark.regression
    def test_adds_reserved_marker_header(self, js_case_runner, http_server):
        case_name = "reserved_marker_header"
        url = json.dumps(http_server.url("/request"))
        body = dedent(
            f"""
                const response = await fetch({url});
                assert(response.status === 200, "status=" + response.status);
                await response.text();
            """
        ).strip()

        output = js_case_runner(case_name, body)

        with allure.step("Verify the host received one trusted JS marker"):
            captured = captured_request(http_server, output, "marked request")
            assert_js_fetch_header(captured)

    @allure.title("JavaScript cannot override the reserved fetch marker header.")
    @pytest.mark.parametrize(
        "header_name, expected_error",
        [
            ("X-busybar-fetch", ""),
            ("x-busybar-fetch", ""),
            ("X-BUSYBAR-FETCH", ""),
            ("  X-busybar-fetch", "Invalid header"),
        ],
        ids=["canonical", "lowercase", "uppercase", "lead_spaces"],
    )
    def test_reserved_marker_cannot_be_overridden(
        self,
        js_case_runner,
        http_server,
        header_name,
        expected_error,
    ):
        case_name = f"reserved_marker_override_{header_name.strip(" ")}"
        url = json.dumps(http_server.url("/request"))
        headers = json.dumps({header_name: "untrusted"})
        body = dedent(
            f"""
                let error_message = "";
                try {{
                    const response = await fetch({url}, {{headers: {headers}}});
                    assert(response.status === 200, "status=" + response.status);
                    await response.text();
                }} catch (error) {{
                    error_message = String(error);
                }}
                assert(error_message === {json.dumps(expected_error)},
                    "error=" + error_message);
            """
        ).strip()

        output = js_case_runner(case_name, body)

        if expected_error:
            with allure.step("Verify an invalid header name sends no HTTP request"):
                assert http_server.requests.empty(), (
                    "host received a request with an invalid header name; "
                    f"queue size={http_server.requests.qsize()}, output={output!r}"
                )
        else:
            with allure.step("Verify the user value was replaced, not duplicated"):
                captured = captured_request(http_server, output, "override request")
                assert_js_fetch_header(captured)

    @allure.title("JavaScript fetch permits a colon in a header value.")
    @pytest.mark.regression
    def test_reserved_marker_value_allows_colon(self, js_case_runner, http_server):
        case_name = "reserved_marker_value_colon"
        url = json.dumps(http_server.url("/request"))
        headers = json.dumps({JS_FETCH_HEADER: "localhost:8080"})
        body = dedent(
            f"""
                const response = await fetch({url}, {{headers: {headers}}});
                assert(response.status === 200, "status=" + response.status);
                await response.text();
            """
        ).strip()

        output = js_case_runner(case_name, body)

        with allure.step(
            "Verify the reserved marker was replaced with the trusted value"
        ):
            captured = captured_request(http_server, output, "colon-value request")
            assert_js_fetch_header(captured)

    @allure.title("JavaScript fetch rejects a colon in a header name.")
    @pytest.mark.regression
    def test_header_name_with_colon_rejects(self, js_case_runner, http_server):
        case_name = "header_name_colon_rejects"
        url = json.dumps(http_server.url("/request"))
        headers = json.dumps({f"{JS_FETCH_HEADER}:": "spoofed"})
        body = dedent(
            f"""
                let error_message = "";
                try {{
                    await fetch({url}, {{headers: {headers}}});
                }} catch (error) {{
                    error_message = String(error);
                }}
                assert(error_message === "Invalid header",
                    "error=" + error_message);
            """
        ).strip()

        js_case_runner(case_name, body)

    @allure.title("JavaScript fetch encodes CRLF in a URL without injecting headers.")
    @pytest.mark.parametrize(
        "request_target, encoded_target",
        [
            (
                "/api/apps/list HTTP/1.0\r\n" "X-busybar-fetch: spoofed\r\nX-junk:",
                "/api/apps/list%20HTTP/1.0%0D%0A"
                "X-busybar-fetch:%20spoofed%0D%0AX-junk:",
            ),
            (
                "/query?value=HTTP/1.0\r\n" "X-busybar-fetch: spoofed\r\nX-junk:",
                "/query?value=HTTP/1.0%0D%0A" "X-busybar-fetch:%20spoofed%0D%0AX-junk:",
            ),
        ],
        ids=["path", "query"],
    )
    @pytest.mark.regression
    def test_url_with_http_request_line_is_encoded(
        self, js_case_runner, http_server, request_target, encoded_target
    ):
        case_name = "url_with_request_line_is_encoded"
        url = json.dumps(http_server.url(request_target))
        body = dedent(
            f"""
                const response = await fetch({url});
                await response.text();
            """
        ).strip()

        output = js_case_runner(case_name, body)

        with allure.step("Verify the encoded target and trusted headers on the wire"):
            captured = captured_request(http_server, output, "encoded URL request")
            assert captured["method"] == "GET", f"captured={captured!r}"
            assert captured["path"] == encoded_target, f"captured={captured!r}"
            assert captured["body"] == b"", f"captured={captured!r}"
            assert_js_fetch_header(captured)
            assert "x-junk" not in captured["headers"], f"captured={captured!r}"

    @allure.title("JavaScript fetch rejects an HTTP request line as a method.")
    @pytest.mark.regression
    def test_method_with_http_request_line_rejects(self, js_case_runner):
        case_name = "method_with_request_line_rejects"
        method = "GET /api/apps/list HTTP/1.0\r\n"
        method += "X-busybar-fetch: spoofed\r\nX-junk:"
        body = dedent(
            f"""
                let error_message = "";
                try {{
                    await fetch({json.dumps(LOCAL_API_URL + "/apps/list")},
                        {{method: {json.dumps(method)}}});
                }} catch (error) {{
                    error_message = String(error);
                }}
                assert(error_message === "Invalid method",
                    "error=" + error_message);
            """
        ).strip()

        js_case_runner(case_name, body)

    @allure.title("A spoofed JavaScript marker cannot authorize a local API request.")
    @pytest.mark.parametrize(
        "header_name, expected_error",
        [
            ("X-busybar-fetch", ""),
            ("x-busybar-fetch", ""),
            ("X-BUSYBAR-FETCH", ""),
            ("  X-busybar-fetch", "Invalid header"),
        ],
        ids=["canonical", "lowercase", "uppercase", "lead_spaces"],
    )
    def test_reserved_marker_does_not_authorize_local_api(
        self, js_case_runner, header_name, expected_error
    ):
        case_name = f"reserved_marker_local_api_{header_name.strip(' ')}"
        headers = json.dumps({header_name: "spoofed"})
        body = dedent(
            f"""
                let error_message = "";
                try {{
                    const response = await fetch(
                        {json.dumps(LOCAL_API_URL + "/apps/list")},
                        {{headers: {headers}}}
                    );
                    assert(response.status === 403, "status=" + response.status);
                    await response.text();
                }} catch (error) {{
                    error_message = String(error);
                }}
                assert(error_message === {json.dumps(expected_error)},
                    "error=" + error_message);
            """
        ).strip()

        js_case_runner(case_name, body)

    @allure.title("JavaScript fetch preserves encoded query parameters.")
    @pytest.mark.regression
    def test_get_query_parameters(self, js_case_runner, http_server):
        case_name = "get_query_parameters"
        request_path = (
            "/query?plain=busybar&space=hello%20world&symbols=%26%3D"
            "&unicode=%D0%BF%D1%80%D0%B8%D0%B2%D0%B5%D1%82"
        )
        url = json.dumps(http_server.url(request_path))
        expected_unicode = json.dumps("привет")
        body = dedent(
            f"""
                const response = await fetch({url});
                assert(response.status === 200, "status=" + response.status);
                const data = await response.json();
                assert(data.plain === "busybar", "plain=" + data.plain);
                assert(data.space === "hello world", "space=" + data.space);
                assert(data.symbols === "&=", "symbols=" + data.symbols);
                assert(data.unicode === {expected_unicode},
                    "unicode=" + data.unicode);
            """
        ).strip()

        output = js_case_runner(case_name, body)

        with allure.step("Verify the encoded query reached the host unchanged"):
            captured = captured_request(http_server, output, "query request")
            assert captured["method"] == "GET", f"captured={captured!r}"
            assert captured["path"] == request_path, f"captured={captured!r}"

    @allure.title("JavaScript fetch decodes a Unicode text response.")
    @pytest.mark.regression
    def test_get_unicode_text_response(self, js_case_runner, http_server):
        case_name = "get_unicode_text_response"
        url = json.dumps(http_server.url("/unicode"))
        expected_text = json.dumps(UNICODE_TEXT)
        body = dedent(
            f"""
                const response = await fetch({url});
                assert(response.status === 200, "status=" + response.status);
                assert(await response.text() === {expected_text},
                    "unexpected Unicode response");
            """
        ).strip()

        js_case_runner(case_name, body)

    @allure.title("JavaScript fetch decodes a non-BMP Unicode text response.")
    @pytest.mark.regression
    def test_get_non_bmp_unicode_text_response(self, js_case_runner, http_server):
        case_name = "get_non_bmp_unicode_text_response"
        url = json.dumps(http_server.url("/unicode-non-bmp"))
        expected_text = json.dumps(NON_BMP_UNICODE_TEXT)
        body = dedent(
            f"""
                const response = await fetch({url});
                assert(response.status === 200, "status=" + response.status);
                assert(await response.text() === {expected_text},
                    "unexpected non-BMP Unicode response");
            """
        ).strip()

        js_case_runner(case_name, body)

    @allure.title("JavaScript Request constructor requires new.")
    @pytest.mark.regression
    def test_request_constructor_requires_new(self, js_case_runner):
        case_name = "request_requires_new"
        body = dedent(
            """
                let rejected = false;
                try {
                    Request("http://unused.invalid/");
                } catch (error) {
                    rejected = true;
                }
                assert(rejected, "Request() without new did not throw");
            """
        ).strip()

        js_case_runner(case_name, body)

    @allure.title("JavaScript fetch init overrides a Request object.")
    @pytest.mark.regression
    def test_request_init_overrides_request(self, js_case_runner, http_server):
        case_name = "request_init_override"
        url = json.dumps(http_server.url("/request"))
        payload = {"source": "override", "value": 7}
        body = dedent(
            f"""
                const request = new Request({url}, {{
                    method: "GET",
                    headers: {{"X-JS-Original": "original"}}
                }});
                const response = await fetch(request, {{
                    method: "POST",
                    headers: {{
                        "Content-Type": "application/json",
                        "X-JS-Override": "override"
                    }},
                    body: JSON.stringify({json.dumps(payload)})
                }});
                assert(response.status === 200, "status=" + response.status);
                await response.text();
            """
        ).strip()

        output = js_case_runner(case_name, body)

        with allure.step("Verify fetch init replaced the Request values"):
            captured = captured_request(http_server, output, "override request")
            assert captured["method"] == "POST", f"captured={captured!r}"
            assert json.loads(captured["body"]) == payload, f"captured={captured!r}"
            assert (
                captured["headers"].get("content-type") == "application/json"
            ), f"captured={captured!r}"
            assert (
                captured["headers"].get("x-js-override") == "override"
            ), f"captured={captured!r}"
            assert "x-js-original" not in captured["headers"], f"captured={captured!r}"

    @allure.title("JavaScript fetch performs a POST without a body.")
    @pytest.mark.regression
    def test_post_without_body(self, js_case_runner, http_server):
        case_name = "post_without_body"
        url = json.dumps(http_server.url("/request"))
        expected_response = json.dumps(REQUEST_RESPONSE.decode("utf-8"))
        body = dedent(
            f"""
                const response = await fetch({url}, {{method: "POST"}});
                assert(response.status === 200, "status=" + response.status);
                assert(await response.text() === {expected_response}, "response body");
            """
        ).strip()

        output = js_case_runner(case_name, body)

        with allure.step("Verify the host received an empty POST"):
            captured = captured_request(http_server, output, "empty POST request")
            assert captured["method"] == "POST", f"captured={captured!r}"
            assert captured["path"] == "/request", f"captured={captured!r}"
            assert captured["body"] == b"", f"captured={captured!r}"

    @allure.title("JavaScript fetch sends a JSON POST body and headers.")
    def test_post_json_request(self, js_case_runner, http_server):
        case_name = "post_json_request"
        url = json.dumps(http_server.url("/request"))
        payload = {
            "message": "Привет из JS App",
            "city": "Москва",
            "emoji": "👋",
            "value": 42,
        }
        expected_response = json.dumps(REQUEST_RESPONSE.decode("utf-8"))
        body = dedent(
            f"""
                const payload = {json.dumps(payload)};
                const response = await fetch({url}, {{
                    method: "POST",
                    headers: {{
                        "Content-Type": "application/json",
                        "X-JS-Fetch-Test": "json-post"
                    }},
                    body: JSON.stringify(payload)
                }});
                assert(response.status === 200, "status=" + response.status);
                assert(await response.text() === {expected_response}, "response body");
            """
        ).strip()

        output = js_case_runner(case_name, body)

        with allure.step("Verify the JSON POST captured by the host"):
            captured = captured_request(http_server, output, "JSON POST request")
            assert captured["method"] == "POST", f"captured={captured!r}"
            assert captured["path"] == "/request", f"captured={captured!r}"
            assert json.loads(captured["body"]) == payload, f"captured={captured!r}"
            assert (
                captured["headers"].get("content-type") == "application/json"
            ), f"captured={captured!r}"
            assert (
                captured["headers"].get("x-js-fetch-test") == "json-post"
            ), f"captured={captured!r}"

    @allure.title("JavaScript fetch sends a plain-text POST body.")
    @pytest.mark.regression
    def test_post_text_request(self, js_case_runner, http_server):
        case_name = "post_text_request"
        url = json.dumps(http_server.url("/request"))
        request_body = "plain text from JS App"
        expected_response = json.dumps(REQUEST_RESPONSE.decode("utf-8"))
        body = dedent(
            f"""
                const response = await fetch({url}, {{
                    method: "POST",
                    headers: {{"Content-Type": "text/plain"}},
                    body: {json.dumps(request_body)}
                }});
                assert(response.status === 200, "status=" + response.status);
                assert(await response.text() === {expected_response}, "response body");
            """
        ).strip()

        output = js_case_runner(case_name, body)

        with allure.step("Verify the plain-text POST captured by the host"):
            captured = captured_request(http_server, output, "plain-text POST request")
            assert captured["method"] == "POST", f"captured={captured!r}"
            assert captured["body"] == request_body.encode(), f"captured={captured!r}"
            assert (
                captured["headers"].get("content-type") == "text/plain"
            ), f"captured={captured!r}"

    @allure.title("JavaScript fetch parses a JSON response.")
    def test_get_json_response(self, js_case_runner, http_server):
        case_name = "get_json_response"
        url = json.dumps(http_server.url("/json"))
        body = dedent(
            f"""
                const response = await fetch({url});
                assert(response.status === 200, "status=" + response.status);
                assert(response.headers.has("Content-Type"), "Content-Type missing");
                const data = await response.json();
                assert(data.message === "busybar-js-fetch", "message=" + data.message);
                assert(data.value === 42, "value=" + data.value);
            """
        ).strip()

        js_case_runner(case_name, body)

    @allure.title("JavaScript fetch reads the production update directory over HTTPS.")
    @pytest.mark.external_service
    @pytest.mark.regression
    def test_https_get_json(
        self,
        js_case_runner,
        device_wifi_ready,
    ):
        case_name = "https_get_json"
        url = json.dumps(UPDATE_DIRECTORY_URL)
        body = dedent(
            f"""
                async function fetchExternalJson(url) {{
                    const transientErrors = [];
                    for (let attempt = 1; attempt <= 4; attempt++) {{
                        try {{
                            const response = await fetch(url);
                            const directory = await response.json();
                            return {{response: response, directory: directory}};
                        }} catch (error) {{
                            const message = error.message;
                            transientErrors.push(String(error));
                            if (!(error instanceof TypeError) ||
                                (message !== "DNS error" &&
                                    message !== "Inactivity timeout")) {{
                                throw error;
                            }}
                            if (attempt < 4) {{
                                await new Promise(function(resolve) {{
                                    setTimeout(resolve, 2000);
                                }});
                            }}
                        }}
                    }}
                    throw new Error(
                        "external fetch retries exhausted: " +
                        transientErrors.join(", ")
                    );
                }}

                const result = await fetchExternalJson({url});
                const response = result.response;
                const directory = result.directory;
                assert(response.status === 200, "status=" + response.status);
                assert(response.ok === true, "ok=" + response.ok);
                assert(Array.isArray(directory.channels), "channels is not an array");
                assert(directory.channels.length > 0, "channels is empty");
                const channel = directory.channels[0];
                assert(typeof channel.id === "string", "channel.id is not a string");
                assert(Array.isArray(channel.versions), "versions is not an array");
            """
        ).strip()

        js_case_runner(case_name, body, timeout=60)

    @allure.title("JavaScript fetch rejects json() for malformed JSON.")
    @pytest.mark.regression
    def test_invalid_json_rejects(self, js_case_runner, http_server):
        case_name = "invalid_json"
        url = json.dumps(http_server.url("/invalid-json"))
        body = (
            f"const response = await fetch({url});\n"
            + build_promise_rejection_check("response.json()", "SyntaxError")
            + '\nassert(response.bodyUsed === true, "bodyUsed after json()");'
        )

        js_case_runner(case_name, body)

    @allure.title("JavaScript fetch rejects text() for invalid UTF-8 with TypeError.")
    @pytest.mark.regression
    def test_invalid_utf8_rejects(self, js_case_runner, http_server):
        url = json.dumps(http_server.url("/invalid-utf8"))
        body = (
            f"const response = await fetch({url});\n"
            + build_promise_rejection_check(
                "response.text()", expected_message="Invalid UTF-8"
            )
            + '\nassert(response.bodyUsed === true, "bodyUsed after text()");'
        )

        js_case_runner("invalid_utf8", body)

    @allure.title("Unimplemented JavaScript response body methods reject with Error.")
    @pytest.mark.parametrize("method", ["blob", "formData"])
    @pytest.mark.regression
    def test_unimplemented_body_method_rejects(
        self, js_case_runner, http_server, method
    ):
        url = json.dumps(http_server.url("/text"))
        body = (
            f"const response = await fetch({url});\n"
            + build_promise_rejection_check(
                f"response.{method}()", "Error", "unimplemented"
            )
            + '\nassert(rejection.name === "Error", "error name=" + rejection.name);'
            + '\nassert(response.bodyUsed === true, "bodyUsed after read");'
        )

        js_case_runner(f"unimplemented_{method}", body)

    @allure.title("JavaScript fetch rejects a call without a URL.")
    @pytest.mark.regression
    def test_missing_url_rejects(self, js_case_runner):
        case_name = "missing_url"
        body = build_promise_rejection_check(
            "fetch()",
            expected_message="At least 1 argument required, but only 0 passed",
        )

        js_case_runner(case_name, body)

    @allure.title("JavaScript fetch rejects an invalid init argument.")
    @pytest.mark.regression
    def test_invalid_init_rejects(self, js_case_runner, http_server):
        case_name = "invalid_init"
        url = json.dumps(http_server.url("/text"))
        body = build_promise_rejection_check(
            f"fetch({url}, 42)", expected_message="Invalid parameter"
        )

        js_case_runner(case_name, body)

    @allure.title("JavaScript fetch rejects a disconnect before response headers.")
    @pytest.mark.regression
    def test_disconnect_before_headers_rejects(self, js_case_runner, http_server):
        case_name = "disconnect_before_headers"
        url = json.dumps(http_server.url("/disconnect"))
        body = build_promise_rejection_check(f"fetch({url})")

        js_case_runner(case_name, body)

    @allure.title("JavaScript fetch supports multiple concurrent requests.")
    @allure.issue("https://flipper.atlassian.net/browse/FW-1102")
    def test_concurrent_requests(self, js_case_runner, http_server):
        case_name = "concurrent_requests"
        text_url = json.dumps(http_server.url("/text"))
        json_url = json.dumps(http_server.url("/json"))
        missing_url = json.dumps(http_server.url("/not-found"))
        expected_text = json.dumps(TEXT_PAYLOAD.decode("utf-8"))
        expected_missing = json.dumps(NOT_FOUND_PAYLOAD.decode("utf-8"))
        body = dedent(
            f"""
                const responses = await Promise.all([
                    fetch({text_url}),
                    fetch({json_url}),
                    fetch({missing_url})
                ]);
                assert(responses[0].status === 200,
                    "first status=" + responses[0].status);
                assert(responses[1].status === 200,
                    "second status=" + responses[1].status);
                assert(responses[2].status === 404,
                    "third status=" + responses[2].status);
                assert(await responses[0].text() === {expected_text}, "first body");
                const data = await responses[1].json();
                assert(data.value === 42, "JSON value=" + data.value);
                assert(await responses[2].text() === {expected_missing}, "third body");
            """
        ).strip()

        output = js_case_runner(case_name, body)
        with allure.step("Verify every concurrent request reached the server"):
            paths = []
            for _ in range(3):
                captured = captured_request(http_server, output, "concurrent request")
                paths.append(captured["path"])
                assert_js_fetch_header(captured)
            assert sorted(paths) == [
                "/json",
                "/not-found",
                "/text",
            ], f"Unexpected concurrent requests: {paths!r}; JS output={output!r}"

    @allure.title("A failed JavaScript fetch does not fail queued requests: {path}.")
    @pytest.mark.parametrize(
        "path, expected_error",
        [
            ("/disconnect", "Invalid or missing response header"),
            ("/truncated", "Incomplete response body"),
            ("/http11/invalid-size", "Chunked transfer error"),
        ],
        ids=["before-headers", "truncated-body", "broken-chunked-body"],
    )
    def test_queued_requests_survive_error(
        self, js_case_runner, http_server, path, expected_error
    ):
        failed_url = json.dumps(http_server.url(path))
        text_url = json.dumps(http_server.url("/text"))
        json_url = json.dumps(http_server.url("/json"))
        expected_text = json.dumps(TEXT_PAYLOAD.decode("utf-8"))
        body = dedent(
            f"""
                async function readText(url) {{
                    const response = await fetch(url);
                    assert(response.status === 200,
                        "url=" + url + ", status=" + response.status);
                    return await response.text();
                }}
                async function readJson(url) {{
                    const response = await fetch(url);
                    assert(response.status === 200,
                        "url=" + url + ", status=" + response.status);
                    return await response.json();
                }}
                const first = readText({text_url});
                const failed = readText({failed_url}).then(
                    function() {{ return null; }},
                    function(error) {{ return error; }}
                );
                const last = readJson({json_url});
                const results = await Promise.all([first, failed, last]);
                assert(results[0] === {expected_text},
                    "first body=" + results[0]);
                assert(results[1] instanceof TypeError,
                    "expected TypeError, got=" + results[1]);
                assert(results[1].message === {json.dumps(expected_error)},
                    "failed request error=" + results[1]);
                assert(results[2].value === 42,
                    "last body=" + JSON.stringify(results[2]));
                const recovery = await readText({text_url});
                assert(recovery === {expected_text}, "recovery body=" + recovery);
            """
        ).strip()
        output = js_case_runner("queued_requests_survive_error", body)
        with allure.step("Verify both neighbours and the recovery request were sent"):
            paths = []
            for _ in range(4):
                captured = captured_request(http_server, output, "queued request")
                paths.append(captured["path"])
                assert_js_fetch_header(captured)
            expected_paths = ["/text", path, "/json", "/text"]
            assert sorted(paths) == sorted(expected_paths), (
                f"Expected requests {expected_paths!r}, got {paths!r}; "
                f"JS output={output!r}"
            )

    @allure.title("JavaScript fetch rejects a full queue and reuses completed slots.")
    @pytest.mark.long_running
    @pytest.mark.regression
    def test_queue_capacity_and_recovery(self, js_case_runner, http_server):
        base_url = json.dumps(http_server.url("/text"))
        expected_text = json.dumps(TEXT_PAYLOAD.decode("utf-8"))
        body = dedent(
            f"""
                async function readText(url) {{
                    const response = await fetch(url);
                    assert(response.status === 200,
                        "url=" + url + ", status=" + response.status);
                    const text = await response.text();
                    assert(text === {expected_text},
                        "url=" + url + ", body=" + text);
                }}
                for (let batch = 0; batch < {FETCH_QUEUE_RECOVERY_BATCHES}; batch++) {{
                    const pending = [];
                    for (let slot = 0; slot < {FETCH_JOB_CAPACITY}; slot++) {{
                        pending.push(readText({base_url} +
                            "?batch=" + batch + "&slot=" + slot));
                    }}
                    const overflow = fetch({base_url} + "?overflow=" + batch);
                    assert(overflow instanceof Promise,
                        "overflow must return a Promise, got=" + overflow);
                    const rejected = overflow.then(
                        async function(response) {{
                            await response.body.cancel();
                            throw new Error("full queue accepted an extra request");
                        }},
                        function(error) {{
                            assert(error instanceof TypeError,
                                "overflow error=" + error);
                            assert(error.message === "out of resources",
                                "overflow message=" + error.message);
                        }}
                    );
                    await Promise.all(pending.concat([rejected]));
                }}
                await readText({base_url} + "?recovery=1");
            """
        ).strip()
        output = js_case_runner(
            "queue_capacity_and_recovery", body, timeout=FETCH_QUEUE_RECOVERY_TIMEOUT_S
        )
        with allure.step("Verify rejected requests never reached the server"):
            expected_paths = {
                f"/text?batch={batch}&slot={slot}"
                for batch in range(FETCH_QUEUE_RECOVERY_BATCHES)
                for slot in range(FETCH_JOB_CAPACITY)
            }
            expected_paths.add("/text?recovery=1")
            paths = []
            for _ in range(len(expected_paths)):
                captured = captured_request(http_server, output, "capacity request")
                paths.append(captured["path"])
                assert_js_fetch_header(captured)
            assert sorted(paths) == sorted(expected_paths), (
                f"Expected requests {sorted(expected_paths)!r}, got {paths!r}; "
                f"JS output={output!r}"
            )
            assert (
                http_server.requests.empty()
            ), f"Unexpected requests remain after queue overflow; JS output={output!r}"

    @allure.title("JavaScript response headers support entries, keys, and values.")
    @pytest.mark.regression
    def test_headers_iterators(self, js_case_runner, http_server):
        case_name = "headers_iterators"
        url = json.dumps(http_server.url("/headers"))
        expected_text = json.dumps(HEADERS_PAYLOAD.decode("utf-8"))
        body = dedent(
            f"""
                const response = await fetch({url});
                let entryFound = false;
                for (const entry of response.headers.entries()) {{
                    if (entry[0] === "X-Fetch-Alpha" && entry[1] === "alpha") {{
                        entryFound = true;
                    }}
                }}
                let keyFound = false;
                for (const key of response.headers.keys()) {{
                    if (key === "X-Fetch-Number") keyFound = true;
                }}
                let valueFound = false;
                for (const value of response.headers.values()) {{
                    if (value === "42") valueFound = true;
                }}
                const text = await response.text();
                assert(text === {expected_text}, "response body");
                assert(entryFound, "X-Fetch-Alpha entry missing");
                assert(keyFound, "X-Fetch-Number key missing");
                assert(valueFound, "header value 42 missing");
            """
        ).strip()

        js_case_runner(case_name, body)

    @allure.title("JavaScript fetch preserves empty response headers and HTTP status.")
    @allure.issue("https://flipper.atlassian.net/browse/FW-1287")
    @pytest.mark.parametrize(
        "path,status,status_text,payload",
        [
            ("/empty-headers", 200, "OK", HEADERS_PAYLOAD),
            ("/empty-headers-unauthorized", 401, "Unauthorized", HEADERS_PAYLOAD),
            ("/empty-headers-no-content", 204, "No Content", b""),
        ],
        ids=["ok", "home-assistant-unauthorized", "no-content"],
    )
    @pytest.mark.regression
    def test_empty_response_headers(
        self, js_case_runner, http_server, path, status, status_text, payload
    ):
        url = json.dumps(http_server.url(path))
        expected_text = json.dumps(payload.decode("utf-8"))
        body = dedent(
            f"""
                const response = await fetch({url});
                assert(response.status === {status}, "status=" + response.status);
                assert(response.statusText === {json.dumps(status_text)},
                    "statusText=" + response.statusText);
                assert(response.ok === {json.dumps(status < 400)},
                    "ok=" + response.ok);
                for (const name of [
                    "Server", "X-Empty", "X-Tab", "X-Whitespace", "X-Last-Empty"
                ]) {{
                    assert(response.headers.has(name), name + " is missing");
                    const value = response.headers.get(name);
                    assert(value === "", name + "=" + JSON.stringify(value));
                    let found = false;
                    for (const entry of response.headers.entries()) {{
                        if (entry[0] === name) {{
                            assert(entry[1] === "",
                                name + " entry=" + JSON.stringify(entry[1]));
                            found = true;
                        }}
                    }}
                    assert(found, name + " is missing from entries()");
                }}
                assert(!response.headers.has("X-Missing"), "missing header exists");
                assert(response.headers.get("X-Missing") === null,
                    "missing header=" + response.headers.get("X-Missing"));
                assert(response.headers.get("X-Before") === "before",
                    "preceding header=" + response.headers.get("X-Before"));
                assert(response.headers.get("X-After") === "after",
                    "following header=" + response.headers.get("X-After"));
                const text = await response.text();
                assert(text === {expected_text}, "body=" + JSON.stringify(text));
                assert(response.bodyUsed === true, "bodyUsed after text()");
            """
        ).strip()

        output = js_case_runner(f"empty_response_headers_{status}", body)

        with allure.step("Verify the host received the request with the JS marker"):
            captured = captured_request(http_server, output, "empty-header request")
            assert captured["path"] == path, f"captured={captured!r}"
            assert_js_fetch_header(captured)

    @allure.title("Malformed response headers reject fetch and allow another request.")
    @allure.issue("https://flipper.atlassian.net/browse/FW-1287")
    @pytest.mark.parametrize(
        "path,error_type,error_message,attempts",
        [
            ("/invalid-headers-empty-name", "TypeError", None, 1),
            ("/invalid-headers-empty-value-lf", "Error", "Error parsing headers", 1),
            (
                "/invalid-headers-whitespace-value-lf",
                "Error",
                "Error parsing headers",
                1,
            ),
            ("/invalid-headers-stall", "Error", "Error parsing headers", 1),
            ("/invalid-headers-empty-value-lf", "Error", "Error parsing headers", 5),
        ],
        ids=[
            "empty-name",
            "empty-value-bare-lf",
            "whitespace-value-bare-lf",
            "stalled-body",
            "repeated-rejections",
        ],
    )
    @pytest.mark.regression
    def test_malformed_response_headers_reject_fetch(
        self, js_case_runner, http_server, path, error_type, error_message, attempts
    ):
        url = json.dumps(http_server.url(path))
        recovery_url = json.dumps(http_server.url("/text"))
        rejection_check = build_promise_rejection_check(
            f"fetch({url})", error_type, error_message
        )
        body = (
            rejection_check
            + "\n"
            + dedent(
                f"""
                const response = await fetch({recovery_url});
                assert(response.status === 200, "recovery status=" + response.status);
                const text = await response.text();
                assert(text === {json.dumps(TEXT_PAYLOAD.decode("utf-8"))},
                    "recovery body=" + JSON.stringify(text));
            """
            ).strip()
        )

        body = f"for (let attempt = 0; attempt < {attempts}; attempt++) {{\n{body}\n}}"
        case_name = f"{path.strip('/').replace('-', '_')}_{attempts}"
        output = js_case_runner(case_name, body)

        with allure.step("Verify both requests reached the host in order"):
            for expected_path in (path, "/text") * attempts:
                captured = captured_request(http_server, output, expected_path)
                assert captured["path"] == expected_path, f"captured={captured!r}"
                assert_js_fetch_header(captured)

        if path == "/invalid-headers-stall":
            with allure.step(
                "Verify fetch closed the connection without waiting for a body"
            ):
                assert http_server.stalled_request_closed.wait(timeout=1), (
                    "fetch left the connection open after rejecting malformed headers; "
                    f"output={output!r}"
                )

    @allure.title("JavaScript Headers.has is case-insensitive.")
    @pytest.mark.regression
    def test_headers_has_is_case_insensitive(self, js_case_runner, http_server):
        case_name = "headers_has_case_insensitive"
        url = json.dumps(http_server.url("/headers"))
        body = dedent(
            f"""
                const response = await fetch({url});
                const hasLowercaseName = response.headers.has("x-fetch-alpha");
                await response.text();
                assert(hasLowercaseName,
                    "lowercase header name was not found");
            """
        ).strip()

        js_case_runner(case_name, body)

    @allure.title("JavaScript Headers.forEach uses value-key-parent arguments.")
    @pytest.mark.regression
    def test_headers_for_each_argument_order(self, js_case_runner, http_server):
        case_name = "headers_foreach_order"
        url = json.dumps(http_server.url("/headers"))
        body = dedent(
            f"""
                const response = await fetch({url});
                let observedValue;
                let observedParent;
                response.headers.forEach(function(value, key, parent) {{
                    if (key === "X-Fetch-Alpha") {{
                        observedValue = value;
                        observedParent = parent;
                    }}
                }});
                await response.text();
                assert(observedValue !== undefined,
                    "X-Fetch-Alpha callback was not observed");
                assert(observedValue === "alpha", "value=" + observedValue);
                assert(observedParent === response.headers, "unexpected parent");
            """
        ).strip()

        js_case_runner(case_name, body)

    @allure.title("JavaScript Response.url contains the final request URL.")
    @pytest.mark.regression
    def test_response_url(self, js_case_runner, http_server):
        case_name = "response_url"
        raw_url = http_server.url("/text")
        url = json.dumps(raw_url)
        body = dedent(
            f"""
                const response = await fetch({url});
                await response.text();
                assert(response.url === {url}, "url=" + response.url);
            """
        ).strip()

        js_case_runner(case_name, body)

    @allure.title("JavaScript fetch exposes a 404 response and its body.")
    def test_http_404_resolves(self, js_case_runner, http_server):
        case_name = "http_404"
        url = json.dumps(http_server.url("/not-found"))
        expected_text = json.dumps(NOT_FOUND_PAYLOAD.decode("utf-8"))
        body = dedent(
            f"""
                const response = await fetch({url});
                assert(response.status === 404, "status=" + response.status);
                assert(response.ok === false, "ok=" + response.ok);
                assert(await response.text() === {expected_text}, "response body");
            """
        ).strip()

        js_case_runner(case_name, body)

    @allure.title("JavaScript fetch exposes a successful HTTP 201 response.")
    @pytest.mark.regression
    def test_http_201_created(self, js_case_runner, http_server):
        case_name = "http_201_created"
        url = json.dumps(http_server.url("/created"))
        body = dedent(
            f"""
                const response = await fetch({url});
                assert(response.status === 201, "status=" + response.status);
                assert(response.statusText === "Created",
                    "statusText=" + response.statusText);
                assert(response.ok === true, "ok=" + response.ok);
                const data = await response.json();
                assert(data.created === true, "created=" + data.created);
            """
        ).strip()

        js_case_runner(case_name, body)

    @allure.title("JavaScript fetch resolves an HTTP 500 response.")
    @pytest.mark.regression
    def test_http_500_resolves(self, js_case_runner, http_server):
        case_name = "http_500"
        url = json.dumps(http_server.url("/server-error"))
        body = dedent(
            f"""
                const response = await fetch({url});
                assert(response.status === 500, "status=" + response.status);
                assert(response.statusText === "Internal Server Error",
                    "statusText=" + response.statusText);
                assert(response.ok === false, "ok=" + response.ok);
                const data = await response.json();
                assert(data.error === "server-error", "error=" + data.error);
            """
        ).strip()

        js_case_runner(case_name, body)

    @allure.title("JavaScript fetch exposes an HTTP 204 response with an empty body.")
    @pytest.mark.regression
    def test_empty_body(self, js_case_runner, http_server):
        case_name = "empty_body"
        url = json.dumps(http_server.url("/empty"))
        body = dedent(
            f"""
                const response = await fetch({url});
                assert(response.status === 204, "status=" + response.status);
                assert(response.statusText === "No Content",
                    "statusText=" + response.statusText);
                assert(response.ok === true, "ok=" + response.ok);
                const text = await response.text();
                assert(text === "", "text length=" + text.length);
                assert(response.bodyUsed === true, "bodyUsed after read");
            """
        ).strip()

        js_case_runner(case_name, body)

    @allure.title("JavaScript response body can only be consumed once.")
    @pytest.mark.parametrize(
        "method", ["text", "json", "arrayBuffer", "bytes", "blob", "formData"]
    )
    def test_body_is_single_use(self, js_case_runner, http_server, method):
        case_name = "body_single_use"
        url = json.dumps(http_server.url("/text"))
        body = (
            f"const response = await fetch({url});\n"
            "await response.text();\n"
            + build_promise_rejection_check(
                f"response.{method}()", expected_message="Body is already in use"
            )
            + '\nassert(response.bodyUsed === true, "bodyUsed after read");'
        )

        js_case_runner(case_name, body)

    @allure.title("JavaScript fetch rejects a truncated text response.")
    def test_truncated_body_rejects(self, js_case_runner, http_server):
        case_name = "truncated_body"
        url = json.dumps(http_server.url("/truncated"))
        body = (
            f"const response = await fetch({url});\n"
            + build_promise_rejection_check(
                "response.text()", expected_message="Incomplete response body"
            )
        )

        js_case_runner(case_name, body)

    @allure.title("JavaScript fetch rejects inactivity after response headers.")
    @pytest.mark.regression
    def test_inactivity_after_headers_rejects(self, js_case_runner, http_server):
        case_name = "inactivity_after_headers"
        url = json.dumps(http_server.url("/stall"))
        body = (
            f"const response = await fetch({url});\n"
            + build_promise_rejection_check(
                "response.text()", expected_message="Inactivity timeout"
            )
        )

        js_case_runner(case_name, body, timeout=12)

    @allure.title("JavaScript reader.closed reports stream completion and errors.")
    @pytest.mark.parametrize(
        "path, has_error",
        [("/text", False), ("/truncated", True)],
        ids=["complete", "truncated"],
    )
    @pytest.mark.regression
    def test_reader_closed(self, js_case_runner, http_server, path, has_error):
        url = json.dumps(http_server.url(path))
        body = dedent(
            f"""
                const response = await fetch({url});
                const reader = response.body.getReader();
                function observeClosed() {{
                    const promise = reader.closed;
                    assert(promise instanceof Promise,
                        "expected closed Promise, got=" + promise);
                    return promise.then(
                        function(value) {{
                            return {{rejected: false, value: value}};
                        }},
                        function(error) {{
                            return {{rejected: true, error: error}};
                        }}
                    );
                }}
                const pendingClosed = observeClosed();
                let chunk;
                do {{
                    chunk = await reader.read();
                }} while (!chunk.done);

                const outcomes = [await pendingClosed, await observeClosed()];
                for (let index = 0; index < outcomes.length; index++) {{
                    const outcome = outcomes[index];
                    assert(outcome.rejected === {json.dumps(has_error)},
                        "closed result=" + JSON.stringify(outcome) +
                        ", index=" + index);
                    if (outcome.rejected) {{
                        assert(outcome.error instanceof TypeError,
                            "expected TypeError, got=" + outcome.error);
                        assert(outcome.error.message === "Stream error",
                            "closed error=" + outcome.error);
                    }} else {{
                        assert(outcome.value === undefined,
                            "closed value=" + outcome.value);
                    }}
                }}
            """
        ).strip()

        js_case_runner("reader_closed", body)

    @allure.title("JavaScript GC settles abandoned stream reads outside collection.")
    @pytest.mark.parametrize("consumer", ["reader", "iterator"])
    def test_abandoned_stream_promises(self, js_case_runner, http_server, consumer):
        url = json.dumps(http_server.url("/http11/stalled-size"))
        recovery_url = json.dumps(http_server.url("/text"))
        create_consumer = (
            "response.body.getReader()"
            if consumer == "reader"
            else "response.body[Symbol.asyncIterator]()"
        )
        read_method = "read" if consumer == "reader" else "next"
        body = dedent(
            f"""
                function collectGarbage() {{
                    // Cycles exceed the CLI's 96 KiB heap without retaining a large live set.
                    for (let batch = 0; batch < 256; batch++) {{
                        let garbage = [];
                        for (let index = 0; index < 64; index++) {{
                            const cycle = {{}};
                            cycle.self = cycle;
                            garbage.push(cycle);
                        }}
                        garbage = null;
                    }}
                }}
                let response = await fetch({url});
                assert(response.status === 200, "status=" + response.status);
                let consumer = {create_consumer};
                let settledReads = 0;
                let settledClosed = 0;
                const reads = [];
                for (let index = 0; index < 3; index++) {{
                    reads.push(consumer.{read_method}().then(function(result) {{
                        settledReads++;
                        assert(result.done === true && result.value === undefined,
                            "abandoned read=" + JSON.stringify(result));
                    }}));
                }}
                const closed = {"consumer.closed.then(function(value) { settledClosed++; assert(value === undefined, 'closed value=' + value); })" if consumer == "reader" else "Promise.resolve()"};
                collectGarbage();
                await new Promise(function(resolve) {{ setTimeout(resolve, 0); }});
                assert(settledReads === 0 && settledClosed === 0,
                    "live stream settled: reads=" + settledReads +
                    ", closed=" + settledClosed);

                consumer = null;
                response = null;
                collectGarbage();
                await Promise.all(reads);
                await closed;
                assert(settledReads === 3, "settled reads=" + settledReads);
                assert(settledClosed === {1 if consumer == "reader" else 0},
                    "settled closed=" + settledClosed);
                const recovery = await fetch({recovery_url});
                const text = await recovery.text();
                assert(text === {json.dumps(TEXT_PAYLOAD.decode('utf-8'))},
                    "recovery body=" + text);
            """
        ).strip()
        js_case_runner("abandoned_stream_promises", body, timeout=12)

    @allure.title("JavaScript context teardown releases outstanding stream promises.")
    @pytest.mark.parametrize("consumer", ["reader", "iterator"])
    def test_pending_stream_context_teardown(
        self, js_case_runner, http_server, consumer
    ):
        url = json.dumps(http_server.url("/http11/stalled-size"))
        create_consumer = (
            "response.body.getReader()"
            if consumer == "reader"
            else "response.body[Symbol.asyncIterator]()"
        )
        read_method = "read" if consumer == "reader" else "next"
        body = dedent(
            f"""
                const response = await fetch({url});
                assert(response.status === 200, "status=" + response.status);
                const consumer = {create_consumer};
                globalThis.pendingStream = {{
                    response: response,
                    consumer: consumer,
                    reads: [consumer.{read_method}(), consumer.{read_method}(),
                        consumer.{read_method}()],
                    closed: {"consumer.closed" if consumer == "reader" else "undefined"}
                }};
            """
        ).strip()
        js_case_runner("pending_stream_teardown", body, stop_after_result=True)
        recovery_url = json.dumps(http_server.url("/text"))
        recovery = dedent(
            f"""
                const response = await fetch({recovery_url});
                const text = await response.text();
                assert(text === {json.dumps(TEXT_PAYLOAD.decode('utf-8'))},
                    "recovery body=" + text);
            """
        ).strip()
        js_case_runner("stream_teardown_recovery", recovery)

    @allure.title("JavaScript completed readers survive GC with queued promise jobs.")
    @pytest.mark.parametrize("consumer", ["reader", "text"])
    def test_completed_reader_gc_with_pending_jobs(
        self, request, apps_api, http_server, consumer
    ):
        if request.config.getoption("export_js_only"):
            pytest.skip("FW-1366 requires an installed app with an 80 KiB heap")
        app_id = build_app_id(32)
        iterations = 128
        body_url = json.dumps(http_server.url("/gc-reader"))
        report_url = json.dumps(http_server.url("/request"))
        script = dedent(
            f"""
                let pile = [];
                async function report(value) {{
                    await fetch({report_url}, {{method: "POST",
                        headers: {{"Content-Type": "application/json"}},
                        body: JSON.stringify(value)}});
                }}
                async function readBody() {{
                    const response = await fetch({body_url});
                    if ({json.dumps(consumer)} === "text") {{
                        return (await response.text()).length;
                    }}
                    const reader = response.body.getReader();
                    let total = 0;
                    while (true) {{
                        const chunk = await reader.read();
                        if (chunk.done) break;
                        total += chunk.value.length;
                    }}
                    return total;
                }}
                async function noise(tag) {{
                    for (let k = 0; k < 30; k++) {{
                        await null;
                        pile.push({{tag: tag, k: k,
                            s: tag + k + "----------------------------------------"}});
                        if (pile.length > 200) pile = [];
                    }}
                }}
                async function main() {{
                    for (let iter = 0; iter < {iterations}; iter++) {{
                        const results = await Promise.all([
                            readBody(), noise("a"), noise("b")]);
                        if (results[0] !== {len(GC_READER_PAYLOAD)}) {{
                            throw new Error("body size=" + results[0]);
                        }}
                    }}
                    await report({{event: "finish", iterations: {iterations}}});
                }}
                main().catch(function(error) {{
                    return report({{event: "error", error: String(error)}});
                }});
            """
        ).strip()
        package, _ = build_app_package(
            app_id,
            main_script=script.encode("utf-8"),
            manifest_updates={"heap_size_kib": 80},
        )
        staged = apps_api.stage(package)
        is_installed = False
        is_completed = False
        try:
            apps_api.install(staged.install_key)
            is_installed = True
            apps_api.launch(app_id)
            deadline = time.monotonic() + 30
            reports = []
            with allure.step("Wait for the 80 KiB app to finish all reader/GC cycles"):
                while time.monotonic() < deadline:
                    try:
                        captured = http_server.requests.get(timeout=1)
                    except queue.Empty:
                        continue
                    if captured["path"] != "/request":
                        continue
                    report = json.loads(captured["body"])
                    reports.append(report)
                    assert report.get("event") != "error", f"JS reports={reports!r}"
                    if report.get("event") == "finish":
                        break
                assert reports == [
                    {"event": "finish", "iterations": iterations}
                ], f"Expected {iterations} completed cycles, got reports={reports!r}"
                is_completed = True
        finally:
            if is_installed:
                with allure.step("Stop and remove the FW-1366 test app"):
                    try:
                        response = apps_api.quit_raw()
                        assert response.status_code in {
                            200,
                            409,
                        }, f"Quit HTTP {response.status_code}: {response.text!r}"
                        apps_api.delete_app(app_id)
                    except requests.RequestException as error:
                        if is_completed:
                            raise
                        allure.attach(
                            str(error),
                            "Cleanup after failed FW-1366 run",
                            allure.attachment_type.TEXT,
                        )

    @allure.title("JavaScript fetch accepts the documented ten request headers.")
    @pytest.mark.regression
    def test_ten_request_headers(self, js_case_runner, http_server):
        case_name = "ten_request_headers"
        url = json.dumps(http_server.url("/request"))
        headers = {f"X-JS-Fetch-{index}": str(index) for index in range(10)}
        body = dedent(
            f"""
                const response = await fetch({url}, {{headers: {json.dumps(headers)}}});
                assert(response.status === 200, "status=" + response.status);
                await response.text();
            """
        ).strip()

        output = js_case_runner(case_name, body)

        with allure.step("Verify all ten headers reached the host server"):
            captured = captured_request(http_server, output, "ten-header request")
            assert_js_fetch_header(captured)
            for index in range(10):
                name = f"x-js-fetch-{index}"
                actual = captured["headers"].get(name)
                assert actual == str(index), (
                    f"expected {name}={index}, got {actual!r}; "
                    f"captured={captured!r}, output={output!r}"
                )

    @allure.title(
        "JavaScript fetch permits every explicitly allowed OpenAPI operation."
    )
    def test_local_api_allows_whitelisted_openapi_operations(
        self,
        js_case_runner,
        openapi_operations,
    ):
        allowed_operations = {
            operation
            for operation, tags in openapi_operations.items()
            if js_api_operation_is_allowed(operation, tags)
        }
        allowed = openapi_access_cases(allowed_operations)

        js_case_runner(
            "local_api_openapi_allowed",
            build_api_access_case(allowed, forbidden=False),
            timeout=60,
        )

    @allure.title(
        "JavaScript fetch rejects every OpenAPI operation outside the explicit allowlist."
    )
    def test_local_api_rejects_other_openapi_operations(
        self,
        js_case_runner,
        openapi_operations,
    ):
        denied_operations = {
            operation
            for operation, tags in openapi_operations.items()
            if not js_api_operation_is_allowed(operation, tags)
        }
        denied = openapi_access_cases(denied_operations)

        js_case_runner(
            "local_api_openapi_denied",
            build_api_access_case(denied, forbidden=True),
            timeout=90,
        )

    @allure.title("JavaScript API whitelist observes exact and prefix boundaries.")
    def test_local_api_whitelist_path_boundaries(self, js_case_runner):
        cases = [
            {"method": "GET", "path": "/apps/settings/extra"},
            {"method": "GET", "path": "/display/brightness/extra"},
            {"method": "DELETE", "path": "/display/draw/extra"},
            {"method": "DELETE", "path": "/audio/play/extra"},
            {"method": "GET", "path": "/name/extra"},
            {"method": "GET", "path": "/version/extra"},
            {"method": "GET", "path": "/transport/extra"},
            {"method": "GET", "path": "/busybox"},
            {"method": "GET", "path": "/audio/volumes"},
            {"method": "GET", "path": "/timer"},
            {"method": "GET", "path": "/wifi2/status"},
            {"method": "GET", "path": "/statusx"},
        ]

        js_case_runner(
            "local_api_path_boundaries",
            build_api_access_case(cases, forbidden=True),
            timeout=35,
        )

    @allure.title("JavaScript API whitelist rejects dot-segment traversal.")
    def test_local_api_whitelist_rejects_dot_segment_traversal(self, js_case_runner):
        cases = [
            {
                "method": "GET",
                "path": "/time/../account/info",
                "operation": "literal parent segment",
            },
            {
                "method": "GET",
                "path": "/time/%2e%2e/account/info",
                "operation": "lowercase encoded parent segment",
            },
            {
                "method": "GET",
                "path": "/time/%2E%2E/account/info",
                "operation": "uppercase encoded parent segment",
            },
            {
                "method": "GET",
                "path": "/time/.%2e/account/info",
                "operation": "partially encoded parent segment",
            },
            {
                "method": "GET",
                "path": "/time/%2e%2e%2faccount/info",
                "operation": "encoded parent segment and separator",
            },
        ]

        js_case_runner(
            "local_api_dot_segment_traversal",
            build_api_access_case(cases, forbidden=True),
            timeout=35,
        )

    @allure.title("Double-encoded dot segments pass the JavaScript API whitelist.")
    def test_local_api_whitelist_results_error_on_double_encoded_dot_segment_traversal(
        self, js_case_runner
    ):
        cases = [
            {
                "method": "GET",
                "path": "/time/%252e%252e/account/info",
                "operation": "double encoded parent segment",
            }
        ]

        js_case_runner(
            "local_api_double_encoded_dot_segment_traversal",
            build_api_access_case(cases, forbidden=False),
            timeout=35,
        )

    @allure.title("JavaScript fetch releases resources across repeated requests.")
    @pytest.mark.long_running
    @pytest.mark.regression
    def test_repeated_requests(self, js_case_runner, http_server):
        case_name = "repeated_requests"
        url = json.dumps(http_server.url("/text"))
        body = dedent(
            f"""
                for (let index = 0; index < 25; index++) {{
                    const response = await fetch({url});
                    assert(response.status === 200,
                        "iteration=" + index + ", status=" + response.status);
                    const text = await response.text();
                    assert(text.length > 0, "empty body at iteration=" + index);
                }}
            """
        ).strip()

        js_case_runner(case_name, body, timeout=60)

    @allure.title("JavaScript fetch decodes HTTP/1.1 data: {case_name}, {consumer}.")
    @pytest.mark.parametrize(
        "case_name",
        [
            pytest.param(
                case_name,
                marks=pytest.mark.regression if case_name != "simple" else (),
            )
            for case_name in HTTP11_SUCCESS_RESPONSES
        ],
    )
    @pytest.mark.parametrize("consumer", ["bytes", "reader"])
    def test_http11_response(self, js_case_runner, http_server, case_name, consumer):
        case = HTTP11_SUCCESS_RESPONSES[case_name]
        path = f"/http11/{case_name}"
        url = json.dumps(http_server.url(path))
        body = (
            f"const response = await fetch({url});\n"
            'assert(response.status === 200, "status=" + response.status);\n'
        )
        if consumer == "reader":
            body += build_reader_completion_check(False) + "\n"
            body += build_bytes_check("received", case.payload)
        else:
            body += build_bytes_check("await response.bytes()", case.payload)
            body += '\nassert(actual instanceof Uint8Array, "bytes type=" + actual);'

        output = js_case_runner("http11_response", body, timeout=FETCH_HTTP11_TIMEOUT_S)
        with allure.step("Verify HTTP/1.1 and the trusted JS request marker"):
            captured = captured_request(http_server, output, "HTTP/1.1 request")
            assert captured["version"] == "HTTP/1.1", f"captured={captured!r}"
            assert captured["path"] == path, f"captured={captured!r}"
            assert_js_fetch_header(captured)

    @allure.title("JavaScript fetch consumes chunked UTF-8 JSON with {method}.")
    @pytest.mark.parametrize(
        "method",
        [
            "text",
            "json",
            pytest.param("arrayBuffer", marks=pytest.mark.regression),
        ],
    )
    def test_http11_body_methods(self, js_case_runner, http_server, method):
        url = json.dumps(http_server.url("/http11/utf8-and-json"))
        body = f"const response = await fetch({url});\n"
        if method == "text":
            expected = json.dumps(CHUNKED_JSON_PAYLOAD.decode("utf-8"))
            body += (
                "const text = await response.text();\n"
                f'assert(text === {expected}, "decoded text=" + text);'
            )
        elif method == "json":
            body += dedent(
                f"""
                    const value = await response.json();
                    assert(value.message === {json.dumps(NON_BMP_UNICODE_TEXT)},
                        "message=" + value.message);
                    assert(value.value === 42, "value=" + value.value);
                """
            ).strip()
        else:
            body += (
                "const buffer = await response.arrayBuffer();\n"
                'assert(buffer instanceof ArrayBuffer, "buffer type=" + buffer);\n'
                + build_bytes_check("new Uint8Array(buffer)", CHUNKED_JSON_PAYLOAD)
            )
        body += '\nassert(response.bodyUsed === true, "bodyUsed after read");'
        js_case_runner("http11_body_method", body, timeout=FETCH_HTTP11_TIMEOUT_S)

    @allure.title(
        "JavaScript fetch rejects broken chunked data: {case_name}, {consumer}."
    )
    @pytest.mark.parametrize(
        "case_name",
        [
            (
                pytest.param(
                    case_name,
                    marks=(
                        pytest.mark.regression,
                        pytest.mark.xfail(
                            reason="FW-1313", raises=AssertionError, strict=False
                        ),
                    ),
                )
                if case_name in HTTP11_INCOMPLETE_TRAILER_CASES
                else pytest.param(
                    case_name,
                    marks=pytest.mark.regression if case_name != "invalid-size" else (),
                )
            )
            for case_name in HTTP11_ERROR_RESPONSES
        ],
    )
    @pytest.mark.parametrize("consumer", ["text", "reader"])
    def test_http11_response_error(
        self, js_case_runner, http_server, case_name, consumer
    ):
        case = HTTP11_ERROR_RESPONSES[case_name]
        path = f"/http11/{case_name}"
        url = json.dumps(http_server.url(path))
        recovery_url = json.dumps(http_server.url("/http11/simple"))
        body = (
            f"const response = await fetch({url});\n"
            'assert(response.status === 200, "status=" + response.status);\n'
        )
        if consumer == "reader":
            body += build_reader_completion_check(True)
        else:
            body += build_promise_rejection_check(
                "response.text()", expected_message=case.expected_error
            )
        body += dedent(
            f"""

                const recovery = await fetch({recovery_url});
                assert(recovery.status === 200, "recovery status=" + recovery.status);
                const text = await recovery.text();
                assert(text === "hello", "recovery body=" + text);
            """
        )
        output = js_case_runner(
            "http11_response_error", body, timeout=FETCH_HTTP11_TIMEOUT_S
        )
        with allure.step("Verify the failed request and successful recovery request"):
            for expected_path in (path, "/http11/simple"):
                captured = captured_request(http_server, output, expected_path)
                assert captured["version"] == "HTTP/1.1", f"captured={captured!r}"
                assert captured["path"] == expected_path, f"captured={captured!r}"
                assert_js_fetch_header(captured)

    @allure.title("JavaScript fetch rejects a 1xx response: {case_name}, {method}.")
    @pytest.mark.parametrize("case_name", HTTP11_INFORMATIONAL_RESPONSES)
    @pytest.mark.parametrize("method", ["GET", "HEAD"])
    @pytest.mark.regression
    def test_http11_informational_response(
        self, js_case_runner, http_server, case_name, method
    ):
        case = HTTP11_INFORMATIONAL_RESPONSES[case_name]
        path = f"/http11/{case_name}"
        url = json.dumps(http_server.url(path))
        recovery_url = json.dumps(http_server.url("/http11/simple"))
        body = build_promise_rejection_check(
            f"fetch({url}, {{method: {json.dumps(method)}}})",
            expected_message=case.expected_error,
        )
        body += dedent(
            f"""

                const recovery = await fetch({recovery_url});
                assert(recovery.status === 200, "recovery status=" + recovery.status);
                const text = await recovery.text();
                assert(text === "hello", "recovery body=" + text);
            """
        )
        output = js_case_runner(
            "http11_informational", body, timeout=FETCH_HTTP11_TIMEOUT_S
        )
        with allure.step("Verify the rejected request and successful recovery"):
            for expected_method, expected_path in (
                (method, path),
                ("GET", "/http11/simple"),
            ):
                captured = captured_request(http_server, output, expected_path)
                assert captured["version"] == "HTTP/1.1", f"captured={captured!r}"
                assert captured["method"] == expected_method, f"captured={captured!r}"
                assert captured["path"] == expected_path, f"captured={captured!r}"
                assert_js_fetch_header(captured)
        if case.keep_open:
            with allure.step("Verify Fetch closed the keep-alive connection"):
                try:
                    closed_path = http_server.closed_requests.get(timeout=1)
                except queue.Empty:
                    pytest.fail(f"Rejected connection remains open; output={output!r}")
                assert closed_path == path, f"Closed {closed_path!r}, expected {path!r}"

    @allure.title("JavaScript fetch completes a bodyless HTTP/1.1 response.")
    @pytest.mark.parametrize(
        "method,status",
        [("HEAD", 200), ("GET", 204), ("GET", 304)],
        ids=["head", "no-content", "not-modified"],
    )
    @pytest.mark.parametrize("framing", ["absent", "content-length", "chunked"])
    @pytest.mark.parametrize("connection", ["close", "keep-alive"])
    @pytest.mark.regression
    def test_http11_bodyless_response(
        self, js_case_runner, http_server, method, status, framing, connection
    ):
        path = f"/http11/bodyless/{status}/{framing}/{connection}"
        url = json.dumps(http_server.url(path))
        body = dedent(
            f"""
                const response = await fetch({url}, {{method: {json.dumps(method)}}});
                assert(response.status === {status}, "status=" + response.status);
                assert(response.ok === {json.dumps(200 <= status < 300)},
                    "ok=" + response.ok);
                const text = await response.text();
                assert(text === "", "bodyless response=" + JSON.stringify(text));
                assert(response.bodyUsed === true, "bodyUsed after read");
            """
        ).strip()
        output = js_case_runner("http11_bodyless", body, timeout=FETCH_HTTP11_TIMEOUT_S)
        with allure.step("Verify the captured bodyless request"):
            captured = captured_request(http_server, output, "bodyless request")
            assert captured["version"] == "HTTP/1.1", f"captured={captured!r}"
            assert captured["method"] == method, f"captured={captured!r}"
            assert captured["path"] == path, f"captured={captured!r}"
            assert_js_fetch_header(captured)

    @allure.title("JavaScript fetch rejects contradictory HTTP/1.1 framing headers.")
    @pytest.mark.parametrize("case_name", HTTP11_HEADER_ERROR_RESPONSES)
    @pytest.mark.regression
    def test_http11_response_headers_error(
        self, js_case_runner, http_server, case_name
    ):
        path = f"/http11/{case_name}"
        url = json.dumps(http_server.url(path))
        recovery_url = json.dumps(http_server.url("/http11/simple"))
        body = build_promise_rejection_check(f"fetch({url})")
        body += dedent(
            f"""

                const recovery = await fetch({recovery_url});
                const text = await recovery.text();
                assert(text === "hello", "recovery body=" + text);
            """
        )
        output = js_case_runner(
            "http11_headers_error", body, timeout=FETCH_HTTP11_TIMEOUT_S
        )
        with allure.step("Verify rejection and the following successful request"):
            for expected_path in (path, "/http11/simple"):
                captured = captured_request(http_server, output, expected_path)
                assert captured["path"] == expected_path, f"captured={captured!r}"
                assert_js_fetch_header(captured)

    @allure.title(
        "JavaScript fetch cancels a chunked transfer and runs the queued request."
    )
    def test_http11_cancel(self, js_case_runner, http_server):
        url = json.dumps(http_server.url("/http11/stalled-data"))
        recovery_url = json.dumps(http_server.url("/http11/simple"))
        body = dedent(
            f"""
                const response = await fetch({url});
                assert(response.status === 200, "status=" + response.status);
                const pending = fetch({recovery_url});
                await response.body.cancel();
                const recovery = await pending;
                assert(recovery.status === 200, "recovery status=" + recovery.status);
                const text = await recovery.text();
                assert(text === "hello", "recovery body=" + text);
            """
        ).strip()
        output = js_case_runner("http11_cancel", body, timeout=FETCH_HTTP11_TIMEOUT_S)
        with allure.step("Verify cancellation closed the unfinished server connection"):
            try:
                closed_path = http_server.closed_requests.get(timeout=1)
            except queue.Empty:
                pytest.fail(f"Cancelled connection remains open; JS output={output!r}")
            assert closed_path == "/http11/stalled-data", (
                f"Expected the cancelled connection to close, got {closed_path!r}; "
                f"JS output={output!r}"
            )
        with allure.step("Verify the queued request completed after cancellation"):
            for path in ("/http11/stalled-data", "/http11/simple"):
                captured = captured_request(http_server, output, path)
                assert captured["path"] == path, f"captured={captured!r}"
                assert_js_fetch_header(captured)
