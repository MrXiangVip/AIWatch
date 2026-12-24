#!/usr/bin/env python3
"""End-to-end verification for the local AIWatch development stack."""

from __future__ import annotations

import json
import socket
import subprocess
import sys
import time
import urllib.error
import urllib.request
from pathlib import Path
from typing import Any


ROOT = Path(__file__).resolve().parents[1]


def free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as sock:
        sock.bind(("127.0.0.1", 0))
        return int(sock.getsockname()[1])


def request_json(url: str, method: str = "GET", payload: Any = None) -> dict[str, Any]:
    body = None
    headers = {"Accept": "application/json"}
    if payload is not None:
        body = json.dumps(payload).encode("utf-8")
        headers["Content-Type"] = "application/json"
    request = urllib.request.Request(url, data=body, method=method, headers=headers)
    with urllib.request.urlopen(request, timeout=2) as response:
        decoded = json.loads(response.read().decode("utf-8"))
    if not isinstance(decoded, dict):
        raise AssertionError(f"expected object from {url}")
    return decoded


def wait_for_backend(base_url: str, process: subprocess.Popen[bytes]) -> None:
    deadline = time.monotonic() + 8
    while time.monotonic() < deadline:
        if process.poll() is not None:
            raise RuntimeError(f"backend exited early with code {process.returncode}")
        try:
            health = request_json(base_url + "/api/v1/health")
            if health.get("ok") is True:
                return
        except (OSError, ValueError, urllib.error.URLError):
            time.sleep(0.1)
    raise TimeoutError("backend did not become ready")


def main() -> int:
    port = free_port()
    base_url = f"http://127.0.0.1:{port}"
    backend = subprocess.Popen(
        [sys.executable, str(ROOT / "backend" / "server.py"), "--host", "127.0.0.1", "--port", str(port)],
        cwd=ROOT,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
    )
    try:
        wait_for_backend(base_url, backend)
        health = request_json(base_url + "/api/v1/health")
        assert health["service"] == "aiwatch-backend"

        state_response = request_json(base_url + "/api/v1/watch/state")
        state = state_response["data"]
        for field in ("time", "date", "weather", "steps", "heart_rate", "battery", "ai_message"):
            assert field in state, f"state missing {field}"
        assert isinstance(state["steps"], int)

        briefing = request_json(base_url + "/api/v1/ai/briefing")
        assert briefing["ok"] is True and briefing["data"]["message"]
        event = request_json(
            base_url + "/api/v1/watch/events",
            method="POST",
            payload={"type": "button", "value": "smoke"},
        )
        assert event["ok"] is True and event["data"]["value"] == "smoke"

        frame_path = ROOT / "artifacts" / "smoke-frame.ppm"
        runner = subprocess.run(
            [
                sys.executable,
                str(ROOT / "qemu" / "qemu_runner.py"),
                "--backend-url",
                base_url,
                "--frames",
                "2",
                "--interval",
                "0",
                "--strict-backend",
                "--output",
                str(frame_path),
            ],
            cwd=ROOT,
            text=True,
            capture_output=True,
            check=False,
        )
        if runner.returncode != 0:
            raise RuntimeError(f"Python preview failed:\n{runner.stdout}\n{runner.stderr}")
        assert "HOST_PREVIEW_OK frames=2" in runner.stdout
        assert frame_path.exists() and frame_path.stat().st_size > 1000
        print("SMOKE_TEST_OK backend=healthy api=checked preview=2-frames python_frame=written")
        return 0
    finally:
        if backend.poll() is None:
            backend.terminate()
            try:
                backend.wait(timeout=3)
            except subprocess.TimeoutExpired:
                backend.kill()
                backend.wait(timeout=3)


if __name__ == "__main__":
    raise SystemExit(main())
