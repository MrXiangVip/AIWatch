#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PORT=8080
FRAMES=5
INTERVAL=0.25
KEEP_BACKEND=0
NATIVE_QEMU=0

while [[ $# -gt 0 ]]; do
  case "$1" in
    --port) PORT="$2"; shift 2 ;;
    --frames) FRAMES="$2"; shift 2 ;;
    --interval) INTERVAL="$2"; shift 2 ;;
    --keep-backend) KEEP_BACKEND=1; shift ;;
    --native-qemu) NATIVE_QEMU=1; shift ;;
    -h|--help)
      echo "Usage: $0 [--port 8080] [--frames 5] [--interval 0.25] [--keep-backend] [--native-qemu]"
      exit 0
      ;;
    *) echo "Unknown argument: $1" >&2; exit 2 ;;
  esac
done

PYTHON="${PYTHON:-python3}"
if [[ "$NATIVE_QEMU" -eq 1 ]]; then
  exec "$PYTHON" "$ROOT_DIR/qemu/run_firmware.py" --build-dir "$ROOT_DIR/build"
fi
ARTIFACT_DIR="$ROOT_DIR/artifacts"
mkdir -p "$ARTIFACT_DIR"
BACKEND_LOG="$ARTIFACT_DIR/backend.log"
QEMU_LOG="$ARTIFACT_DIR/qemu.log"
PID_FILE="$ARTIFACT_DIR/backend.pid"

"$PYTHON" "$ROOT_DIR/backend/server.py" --host 127.0.0.1 --port "$PORT" >"$BACKEND_LOG" 2>&1 &
BACKEND_PID=$!
echo "$BACKEND_PID" >"$PID_FILE"

cleanup() {
  if [[ "$KEEP_BACKEND" -eq 0 ]] && kill -0 "$BACKEND_PID" 2>/dev/null; then
    kill "$BACKEND_PID" 2>/dev/null || true
    wait "$BACKEND_PID" 2>/dev/null || true
    rm -f "$PID_FILE"
  fi
}
trap cleanup EXIT INT TERM

READY=0
for _ in $(seq 1 50); do
  if "$PYTHON" -c "import urllib.request; urllib.request.urlopen('http://127.0.0.1:${PORT}/api/v1/health', timeout=0.2).read()" >/dev/null 2>&1; then
    READY=1
    break
  fi
  sleep 0.1
done
if [[ "$READY" -ne 1 ]]; then
  echo "AIWatch backend did not become ready; see $BACKEND_LOG" >&2
  exit 1
fi

"$PYTHON" "$ROOT_DIR/qemu/qemu_runner.py" --backend-url "http://127.0.0.1:${PORT}" \
  --frames "$FRAMES" --interval "$INTERVAL" 2>&1 | tee "$QEMU_LOG"
exit "${PIPESTATUS[0]}"
