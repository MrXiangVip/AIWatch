#!/usr/bin/env python3
"""Small deterministic HTTP backend used by the AIWatch firmware and simulator.

The service intentionally uses only Python's standard library so a fresh clone
can be exercised without installing a web framework. State changes slowly over
time, which makes repeated LVGL refreshes look like a real watch session while
remaining predictable in tests.
"""

from __future__ import annotations

import argparse
import json
import signal
import sys
import threading
import time
from datetime import datetime, timezone
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from typing import Any, Dict, Optional
from urllib.parse import urlparse


START_MONOTONIC = time.monotonic()
EVENTS: list[dict[str, Any]] = []
EVENTS_LOCK = threading.Lock()


def iso_now() -> str:
    return datetime.now(timezone.utc).isoformat(timespec="seconds").replace("+00:00", "Z")


def watch_state(fixture: Optional[dict[str, Any]] = None) -> dict[str, Any]:
    """Return a watch state whose changing fields remain stable for one second."""

    elapsed = int(time.monotonic() - START_MONOTONIC)
    now = datetime.now().astimezone()
    phase = elapsed // 15
    values: dict[str, Any] = {
        "time": now.strftime("%H:%M"),
        "date": now.strftime("%a, %d %b"),
        "weather": "Clear",
        "temperature_c": 23 + ((elapsed // 300) % 3),
        "steps": 6342 + phase * 3,
        "heart_rate": 72 + (phase % 5),
        "battery": max(20, 87 - elapsed // 360),
        "ai_message": "Great pace. A 10 minute walk keeps your afternoon sharp.",
        "updated_at": iso_now(),
    }
    if fixture:
        values.update(fixture)
    return values


class BackendState:
    def __init__(self, fixture: Optional[dict[str, Any]] = None) -> None:
        self.fixture = fixture or {}

    def state(self) -> dict[str, Any]:
        return watch_state(self.fixture)


class RequestHandler(BaseHTTPRequestHandler):
    server_version = "AIWatchBackend/1.0"
    protocol_version = "HTTP/1.1"

    @property
    def backend(self) -> BackendState:
        return self.server.backend  # type: ignore[attr-defined]

    def log_message(self, fmt: str, *args: Any) -> None:
        # Keep regular server output useful when it is redirected by start.ps1.
        sys.stdout.write("[backend] " + (fmt % args) + "\n")
        sys.stdout.flush()

    def _send_json(self, payload: dict[str, Any], status: int = HTTPStatus.OK) -> None:
        encoded = json.dumps(payload, ensure_ascii=False, separators=(",", ":")).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(encoded)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("Access-Control-Allow-Origin", "*")
        self.send_header("Access-Control-Allow-Headers", "Content-Type")
        self.send_header("Access-Control-Allow-Methods", "GET, POST, OPTIONS")
        self.end_headers()
        self.wfile.write(encoded)

    def _not_found(self) -> None:
        self._send_json({"ok": False, "error": "route_not_found"}, HTTPStatus.NOT_FOUND)

    def do_OPTIONS(self) -> None:  # noqa: N802 - BaseHTTPRequestHandler API
        self._send_json({"ok": True})

    def do_GET(self) -> None:  # noqa: N802 - BaseHTTPRequestHandler API
        path = urlparse(self.path).path.rstrip("/") or "/"
        if path in {"/health", "/api/v1/health"}:
            self._send_json(
                {
                    "ok": True,
                    "status": "ok",
                    "service": "aiwatch-backend",
                    "version": "1.0.0",
                    "timestamp": iso_now(),
                }
            )
            return
        if path in {"/api/v1/watch/state", "/api/v1/state"}:
            self._send_json({"ok": True, "data": self.backend.state()})
            return
        if path == "/api/v1/ai/briefing":
            state = self.backend.state()
            self._send_json(
                {
                    "ok": True,
                    "data": {
                        "message": state["ai_message"],
                        "generated_at": state["updated_at"],
                        "model": "aiwatch-demo",
                    },
                }
            )
            return
        if path == "/api/v1/telemetry":
            state = self.backend.state()
            with EVENTS_LOCK:
                event_count = len(EVENTS)
            self._send_json(
                {
                    "ok": True,
                    "data": {
                        "uptime_s": int(time.monotonic() - START_MONOTONIC),
                        "refresh_count": event_count,
                        "last_state": state,
                    },
                }
            )
            return
        self._not_found()

    def do_POST(self) -> None:  # noqa: N802 - BaseHTTPRequestHandler API
        path = urlparse(self.path).path.rstrip("/") or "/"
        if path != "/api/v1/watch/events":
            self._not_found()
            return
        try:
            content_length = int(self.headers.get("Content-Length", "0"))
            if content_length > 64 * 1024:
                raise ValueError("payload too large")
            raw = self.rfile.read(content_length)
            event = json.loads(raw.decode("utf-8")) if raw else {}
            if not isinstance(event, dict):
                raise ValueError("event must be an object")
        except (ValueError, UnicodeDecodeError, json.JSONDecodeError) as exc:
            self._send_json({"ok": False, "error": str(exc)}, HTTPStatus.BAD_REQUEST)
            return
        event = {"received_at": iso_now(), **event}
        with EVENTS_LOCK:
            EVENTS.append(event)
        self._send_json({"ok": True, "data": event}, HTTPStatus.ACCEPTED)


class AIWatchHTTPServer(ThreadingHTTPServer):
    daemon_threads = True
    allow_reuse_address = True

    def __init__(self, address: tuple[str, int], backend: BackendState) -> None:
        super().__init__(address, RequestHandler)
        self.backend = backend


def load_fixture(path: Optional[str]) -> Optional[dict[str, Any]]:
    if not path:
        return None
    payload = json.loads(Path(path).read_text(encoding="utf-8"))
    if not isinstance(payload, dict):
        raise ValueError("fixture must contain a JSON object")
    # Accept either a plain state fixture or the response copied from the API.
    data = payload.get("data", payload)
    if not isinstance(data, dict):
        raise ValueError("fixture data must be a JSON object")
    return data


def main(argv: Optional[list[str]] = None) -> int:
    parser = argparse.ArgumentParser(description="AIWatch local mock backend")
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=8080)
    parser.add_argument("--fixture", help="JSON state fixture to merge into the generated state")
    parser.add_argument("--once", action="store_true", help="print one state JSON document and exit")
    args = parser.parse_args(argv)
    fixture = load_fixture(args.fixture)
    if args.once:
        print(json.dumps({"ok": True, "data": watch_state(fixture)}, ensure_ascii=False))
        return 0

    server = AIWatchHTTPServer((args.host, args.port), BackendState(fixture))
    actual_host, actual_port = server.server_address
    print(
        "AIWATCH_BACKEND_READY="
        + json.dumps({"host": actual_host, "port": actual_port}, ensure_ascii=True),
        flush=True,
    )

    def stop(_signum: int, _frame: Any) -> None:
        threading.Thread(target=server.shutdown, daemon=True).start()

    signal.signal(signal.SIGTERM, stop)
    signal.signal(signal.SIGINT, stop)
    try:
        server.serve_forever(poll_interval=0.2)
    finally:
        server.server_close()
        print("AIWATCH_BACKEND_STOPPED", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
