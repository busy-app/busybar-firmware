"""Helpers for uploading and running machine-readable JavaScript test cases."""

import json
import time
from pathlib import Path
from textwrap import indent

import allure

from clients.cli import SimpleCLIConnection


RESULT_PREFIX = "JS_TEST_RESULT"
INPUT_READY_MARKER = "JS_INPUT_READY"
CLI_PROMPT = b">: "
JS_STOP_TIMEOUT_SECONDS = 5


def build_js_case(case_name, body):
    """Wrap a JS assertion body in a machine-readable PASS/FAIL protocol."""
    case_literal = json.dumps(case_name)
    indented_body = indent(body.strip(), "    ")
    return (
        "function assert(condition, message) {\n"
        "    if (!condition) throw new Error(message);\n"
        "}\n\n"
        "async function run() {\n"
        f"{indented_body}\n"
        "}\n\n"
        "run().then(function() {\n"
        f'    console.log("{RESULT_PREFIX}|PASS|" + {case_literal});\n'
        "}).catch(function(error) {\n"
        f'    console.error("{RESULT_PREFIX}|FAIL|" + '
        f'{case_literal} + "|" + error);\n'
        "});"
    )


def export_js_case(export_dir, script_name, case_name, body):
    """Write the exact wrapped JavaScript source without running it."""
    destination = Path(export_dir).resolve()
    destination.mkdir(parents=True, exist_ok=True)
    script_path = destination / f"js_{script_name}.js"
    script_path.write_bytes(build_js_case(case_name, body).encode("utf-8"))
    return script_path


def _upload_js_case(storage_api, script_path, source, case_name):
    allure.attach(source, "JavaScript source", allure.attachment_type.TEXT)

    with allure.step(f"Upload JavaScript case {case_name}"):
        response = storage_api.write(script_path, source.encode("utf-8"))
        assert response.status_code == 200, (
            f"failed to upload {script_path}: HTTP {response.status_code}, "
            f"body={response.text[:200]!r}"
        )


def _verify_js_case_output(case_name, output):
    with allure.step(f"Verify JavaScript case {case_name}"):
        pass_marker = f"{RESULT_PREFIX}|PASS|{case_name}"
        fail_marker = f"{RESULT_PREFIX}|FAIL|{case_name}"
        assert fail_marker not in output, f"JavaScript case failed: {output!r}"
        assert pass_marker in output, (
            f"JavaScript case produced no PASS marker {pass_marker!r}: "
            f"{output!r}"
        )


def _stop_js_case(cli):
    recovery_cli = SimpleCLIConnection(cli.host, cli.port)
    try:
        assert recovery_cli.connect(), "Could not connect to stop JavaScript case"
        recovery_cli.execute_command("js -k", timeout=JS_STOP_TIMEOUT_SECONDS)
        response = cli.tn.read_until(CLI_PROMPT, timeout=JS_STOP_TIMEOUT_SECONDS)
        return response.endswith(CLI_PROMPT)
    finally:
        recovery_cli.disconnect()


def run_js_case(
    cli,
    storage_api,
    storage_dir,
    case_name,
    body,
    timeout=25,
    script_name=None,
    stop_after_result=False,
):
    """Run a JS case and check its result and return to the CLI prompt.

    stop_after_result requests external termination after PASS, so retained
    asynchronous work is still present when the context is torn down.
    """
    script_path = f"{storage_dir}/js_{script_name or case_name}.js"
    source = build_js_case(case_name, body)

    _upload_js_case(storage_api, script_path, source, case_name)

    output = ""
    prompt_received = False
    stop_completed = None
    stop_attempted = False
    try:
        with allure.step(f"Run JavaScript case {case_name}"):
            cli.tn.read_very_eager()
            cli.tn.write(f"js {script_path}\r\n".encode("utf-8"))
            marker = (
                f"{RESULT_PREFIX}|PASS|{case_name}".encode("utf-8")
                if stop_after_result
                else CLI_PROMPT
            )
            response = cli.tn.read_until(marker, timeout=timeout)
            output = response.decode("utf-8", "ignore")
            prompt_received = response.endswith(CLI_PROMPT)
            if stop_after_result and marker in response:
                stop_attempted = True
                stop_completed = _stop_js_case(cli)
                prompt_received = stop_completed
    finally:
        allure.attach(
            output,
            "JavaScript CLI output",
            allure.attachment_type.TEXT,
        )
        if not prompt_received and not stop_attempted:
            with allure.step("Try to stop the JavaScript case after a CLI timeout"):
                stop_completed = _stop_js_case(cli)

    assert prompt_received, (
        f"JavaScript case {case_name} did not return to the CLI prompt "
        f"within {timeout}s (stop completed: {stop_completed}): {output!r}"
    )
    _verify_js_case_output(case_name, output)

    return output


def _read_until_marker(cli, chunks, marker, timeout):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        try:
            chunk = cli.tn.read_very_eager().decode("utf-8", "ignore")
        except EOFError:
            break
        if chunk:
            chunks.append(chunk)
            if marker in "".join(chunks):
                return
        time.sleep(0.05)

    output = "".join(chunks)
    raise AssertionError(
        f"JavaScript input case did not emit {marker!r}: {output!r}"
    )


def run_js_input_case(
    cli,
    input_cli,
    storage_api,
    storage_dir,
    case_name,
    body,
    input_events,
    timeout=10,
):
    """Run a JS listener case and inject raw input events from another CLI."""
    script_path = f"{storage_dir}/js_{case_name}.js"
    source = build_js_case(case_name, body)
    chunks = []
    prompt_received = False

    _upload_js_case(storage_api, script_path, source, case_name)

    try:
        with allure.step("Start the JavaScript listener"):
            try:
                cli.tn.read_very_eager()
            except EOFError:
                pass
            cli.tn.write(f"js {script_path}\r\n".encode("utf-8"))
            _read_until_marker(
                cli,
                chunks,
                INPUT_READY_MARKER,
                timeout,
            )

        with allure.step("Inject input events"):
            for key, event_type in input_events:
                command = f"input send {key} {event_type}"
                output = input_cli.execute_command(command)
                assert "Usage: input" not in output, (
                    f"input injection failed for {command!r}: {output!r}"
                )

        with allure.step("Wait for the listener case to finish"):
            tail = cli.tn.read_until(b">: ", timeout=timeout)
            chunks.append(tail.decode("utf-8", "ignore"))
            prompt_received = b">: " in tail
    finally:
        if not prompt_received:
            input_cli.execute_command("js -k")
            tail = cli.tn.read_until(b">: ", timeout=timeout)
            chunks.append(tail.decode("utf-8", "ignore"))

    output = "".join(chunks)
    allure.attach(
        output,
        "JavaScript CLI output",
        allure.attachment_type.TEXT,
    )
    assert prompt_received, (
        "JavaScript input case did not return to the CLI prompt: "
        f"{output!r}"
    )
    _verify_js_case_output(case_name, output)

    return output
