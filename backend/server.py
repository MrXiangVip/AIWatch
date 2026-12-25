#!/usr/bin/env python3
"""Small HTTP backend used by the AIWatch firmware and simulator.

The service intentionally uses only Python's standard library so a fresh clone
can be exercised without installing a web framework. Health metrics remain
demo data; IP city and weather endpoints use bounded asynchronous live providers.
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
from urllib.parse import parse_qs, urlparse
from location import LocationService
from weather import WeatherService


START_MONOTONIC = time.monotonic()
EVENTS: list[dict[str, Any]] = []
EVENTS_LOCK = threading.Lock()

INPUT_EVENTS: list[dict[str, Any]] = []
INPUT_LOCK = threading.Lock()
INPUT_NEXT_ID = 1
INPUT_MAX_EVENTS = 500
INPUT_ACTIONS = {"back", "home", "voice", "app_open"}
INPUT_PHASES = {"press", "release", "short", "long"}
INPUT_APPS = {"none", "heart", "steps", "weather", "settings"}
INPUT_APP_IDS = {
    "none": 0,
    "heart": 1,
    "steps": 2,
    "weather": 3,
    "settings": 4,
}

SIMULATOR_HTML = r"""<!doctype html>
<html lang="zh-CN">
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>AIWatch QEMU 按键面板</title>
  <style>
    :root { color-scheme: dark; font-family: system-ui, -apple-system, "Segoe UI", sans-serif; }
    body { margin: 0; min-height: 100vh; background: #101418; color: #e8eef5; display: grid; place-items: center; }
    main { width: min(420px, calc(100vw - 32px)); padding: 24px; border: 1px solid #2a3440; border-radius: 24px; background: #171d24; box-shadow: 0 20px 60px #0008; }
    h1 { margin: 0 0 6px; font-size: 22px; }
    p { margin: 0 0 20px; color: #9aa8b6; font-size: 13px; line-height: 1.5; }
    .keys { display: grid; grid-template-columns: repeat(3, 1fr); gap: 12px; margin-bottom: 18px; }
    button { border: 0; border-radius: 18px; padding: 20px 10px; font-size: 17px; font-weight: 700; color: white; background: #2d6cdf; touch-action: none; user-select: none; cursor: pointer; }
    button:active, button.active { transform: translateY(2px); filter: brightness(1.2); }
    #voice { background: #8a4dd8; }
    #back { background: #4b5968; }
    .apps { display: grid; grid-template-columns: repeat(2, 1fr); gap: 10px; }
    .apps button { padding: 14px 10px; font-size: 14px; background: #24303c; border: 1px solid #344252; }
    .status { margin-top: 18px; min-height: 42px; padding: 12px; border-radius: 12px; background: #0d1116; color: #9fe8b4; font: 12px/1.5 ui-monospace, Consolas, monospace; overflow-wrap: anywhere; }
    .hint { margin-top: 12px; font-size: 12px; color: #7f8d9b; }
    kbd { padding: 1px 6px; border: 1px solid #3a4654; border-bottom-width: 2px; border-radius: 6px; background: #222b35; }
  </style>
</head>
<body>
  <main>
    <h1>AIWatch QEMU 按键</h1>
    <p>事件通过后端输入队列注入固件。Back/Home 按住 1.5 秒为长按；Voice 为按住按下、松开发送 release。</p>
    <section class="keys">
      <button id="back" data-action="back">Back</button>
      <button id="home" data-action="home">Home</button>
      <button id="voice" data-action="voice">Voice</button>
    </section>
    <section class="apps">
      <button data-app="heart">打开心率</button>
      <button data-app="steps">打开步数</button>
      <button data-app="weather">打开天气</button>
      <button data-app="settings">打开设置</button>
    </section>
    <div id="status" class="status">等待操作…</div>
    <div class="hint">键盘：<kbd>Backspace</kbd> Back，<kbd>H</kbd> Home，按住 <kbd>V</kbd> Voice。</div>
  </main>
  <script>
    const statusEl = document.getElementById('status');
    let timer = null;
    let longSent = false;

    function show(text) {
      statusEl.textContent = new Date().toLocaleTimeString() + '  ' + text;
    }

    async function send(payload) {
      try {
        const resp = await fetch('/api/v1/input/events', {
          method: 'POST',
          headers: {'Content-Type': 'application/json'},
          body: JSON.stringify(payload)
        });
        const data = await resp.json();
        if (!resp.ok || !data.ok) throw new Error(data.error || ('HTTP ' + resp.status));
        show('#' + data.data.id + ' ' + payload.action + ' / ' + payload.phase);
      } catch (err) {
        show('发送失败：' + err.message);
      }
    }

    function bindMomentary(button, longPress) {
      const action = button.dataset.action;
      const down = (ev) => {
        ev.preventDefault();
        button.classList.add('active');
        longSent = false;
        if (action === 'voice') {
          send({action, phase: 'press'});
          return;
        }
        if (longPress) {
          timer = setTimeout(() => {
            longSent = true;
            send({action, phase: 'long'});
          }, 1500);
        }
      };
      const up = (ev) => {
        ev.preventDefault();
        button.classList.remove('active');
        if (timer) { clearTimeout(timer); timer = null; }
        if (action === 'voice') {
          send({action, phase: 'release'});
        } else if (!longSent) {
          send({action, phase: 'short'});
        }
      };
      button.addEventListener('pointerdown', down);
      button.addEventListener('pointerup', up);
      button.addEventListener('pointercancel', up);
      button.addEventListener('pointerleave', (ev) => { if (ev.buttons) up(ev); });
      button.addEventListener('contextmenu', ev => ev.preventDefault());
    }

    bindMomentary(document.getElementById('back'), true);
    bindMomentary(document.getElementById('home'), true);
    bindMomentary(document.getElementById('voice'), false);

    document.querySelectorAll('[data-app]').forEach(button => {
      button.addEventListener('click', () => send({
        action: 'app_open', phase: 'short', app: button.dataset.app
      }));
    });

    const keyMap = {Backspace: 'back', h: 'home', H: 'home', v: 'voice', V: 'voice'};
    let heldKey = null;
    window.addEventListener('keydown', (ev) => {
      const action = keyMap[ev.key];
      if (!action || ev.repeat) return;
      ev.preventDefault();
      heldKey = action;
      document.getElementById(action).classList.add('active');
      if (action === 'voice') send({action, phase: 'press'});
      else timer = setTimeout(() => { longSent = true; send({action, phase: 'long'}); }, 1500);
    });
    window.addEventListener('keyup', (ev) => {
      const action = keyMap[ev.key];
      if (!action || heldKey !== action) return;
      ev.preventDefault();
      heldKey = null;
      document.getElementById(action).classList.remove('active');
      if (timer) { clearTimeout(timer); timer = null; }
      if (action === 'voice') send({action, phase: 'release'});
      else if (!longSent) send({action, phase: 'short'});
      longSent = false;
    });
  </script>
</body>
</html>
"""


def iso_now() -> str:
    return datetime.now(timezone.utc).isoformat(timespec="seconds").replace("+00:00", "Z")


def normalize_input_event(payload: dict[str, Any]) -> dict[str, Any]:
    """Validate and normalize one virtual key/touch event."""

    action = payload.get("action")
    if action not in INPUT_ACTIONS:
        raise ValueError(f"action must be one of {sorted(INPUT_ACTIONS)}")

    phase = payload.get("phase", "short")
    if phase not in INPUT_PHASES:
        raise ValueError(f"phase must be one of {sorted(INPUT_PHASES)}")

    app_id = payload.get("app_id")
    app_name = payload.get("app")

    if app_id is None and app_name is not None:
        if not isinstance(app_name, str) or app_name not in INPUT_APP_IDS:
            raise ValueError(f"app must be one of {sorted(INPUT_APP_IDS)}")
        app_id = INPUT_APP_IDS[app_name]

    if app_id is None:
        app_id = INPUT_APP_IDS["none"]

    if not isinstance(app_id, int) or isinstance(app_id, bool):
        raise ValueError("app_id must be an integer")
    if not 0 <= app_id <= 255:
        raise ValueError("app_id must be between 0 and 255")

    return {
        "action": action,
        "phase": phase,
        "app_id": app_id,
        "app": next((name for name, value in INPUT_APP_IDS.items() if value == app_id), "none"),
    }


def append_input_event(payload: dict[str, Any]) -> dict[str, Any]:
    global INPUT_NEXT_ID

    normalized = normalize_input_event(payload)
    with INPUT_LOCK:
        event = {
            "id": INPUT_NEXT_ID,
            "received_at": iso_now(),
            **normalized,
        }
        INPUT_NEXT_ID += 1
        INPUT_EVENTS.append(event)
        if len(INPUT_EVENTS) > INPUT_MAX_EVENTS:
            del INPUT_EVENTS[:-INPUT_MAX_EVENTS]
        return event


def poll_input_events(after_id: int) -> dict[str, Any]:
    with INPUT_LOCK:
        latest_id = INPUT_EVENTS[-1]["id"] if INPUT_EVENTS else INPUT_NEXT_ID - 1

        # A negative/unknown cursor means "start from now", not replay history.
        if after_id < 0:
            selected: list[dict[str, Any]] = []
        else:
            selected = [dict(event) for event in INPUT_EVENTS if event["id"] > after_id]

        return {
            "events": selected,
            "latest_id": latest_id,
            "after_id": after_id,
        }


def watch_state(fixture: Optional[dict[str, Any]] = None) -> dict[str, Any]:
    """Return a watch state whose changing fields remain stable for one second."""

    elapsed = int(time.monotonic() - START_MONOTONIC)
    now = datetime.now().astimezone()
    phase = elapsed // 15
    values: dict[str, Any] = {
        "time": now.strftime("%H:%M"),
        "date": now.strftime("%a, %d %b"),
        "weather": "Unavailable",
        "temperature_c": -128,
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
    def __init__(self, fixture: Optional[dict[str, Any]] = None, *, location=None, weather=None) -> None:
        self.fixture = fixture or {}
        self.location = location or LocationService()
        self.weather = weather or WeatherService(self.location)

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

    def _send_html(self, html: str, status: HTTPStatus = HTTPStatus.OK) -> None:
        encoded = html.encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(encoded)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(encoded)

    def _not_found(self) -> None:
        self._send_json({"ok": False, "error": "route_not_found"}, HTTPStatus.NOT_FOUND)

    def do_OPTIONS(self) -> None:  # noqa: N802 - BaseHTTPRequestHandler API
        self._send_json({"ok": True})

    def do_GET(self) -> None:  # noqa: N802 - BaseHTTPRequestHandler API
        parsed_url = urlparse(self.path)
        path = parsed_url.path.rstrip("/") or "/"
        query = parse_qs(parsed_url.query)

        if path == "/api/v1/weather/current":
            self._send_json({"ok": True, "data": self.backend.weather.get(self.client_address[0])})
            return

        if path == "/api/v1/location/city":
            # Only the socket peer is trusted. Forwarding headers are not
            # accepted without an explicitly configured trusted proxy scheme.
            self._send_json({"ok": True, "data": self.backend.location.get(self.client_address[0])})
            return

        if path in {"/", "/sim", "/panel"}:
            self._send_html(SIMULATOR_HTML)
            return

        if path == "/api/v1/input/poll":
            raw_after_id = query.get("after_id", ["-1"])[0]
            try:
                after_id = int(raw_after_id)
            except (TypeError, ValueError):
                self._send_json(
                    {"ok": False, "error": "after_id must be an integer"},
                    HTTPStatus.BAD_REQUEST,
                )
                return
            self._send_json({"ok": True, "data": poll_input_events(after_id)})
            return

        if path == "/api/v1/input/events":
            with INPUT_LOCK:
                events = [dict(event) for event in INPUT_EVENTS[-100:]]
            latest_id = events[-1]["id"] if events else 0
            self._send_json({"ok": True, "data": {"events": events, "latest_id": latest_id}})
            return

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
        if path not in {"/api/v1/watch/events", "/api/v1/input/events"}:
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

        if path == "/api/v1/input/events":
            try:
                input_event = append_input_event(event)
            except ValueError as exc:
                self._send_json({"ok": False, "error": str(exc)}, HTTPStatus.BAD_REQUEST)
                return
            self._send_json({"ok": True, "data": input_event}, HTTPStatus.ACCEPTED)
            return

        stored_event = {"received_at": iso_now(), **event}
        with EVENTS_LOCK:
            EVENTS.append(stored_event)
        self._send_json({"ok": True, "data": stored_event}, HTTPStatus.ACCEPTED)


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
    parser = argparse.ArgumentParser(description="AIWatch development backend")
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=8080)
    parser.add_argument("--fixture", help="JSON state fixture to merge into the generated state")
    parser.add_argument("--location-dev-egress", action="store_true",
                        help="For local/QEMU clients, locate this backend's public egress IP")
    parser.add_argument("--once", action="store_true", help="print one state JSON document and exit")
    args = parser.parse_args(argv)
    fixture = load_fixture(args.fixture)
    if args.once:
        print(json.dumps({"ok": True, "data": watch_state(fixture)}, ensure_ascii=False))
        return 0

    server = AIWatchHTTPServer((args.host, args.port), BackendState(
        fixture, location=LocationService(dev_egress=args.location_dev_egress)))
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
