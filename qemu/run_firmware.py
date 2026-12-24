#!/usr/bin/env python3
"""Load an existing ESP32-S3 firmware build in Espressif's actual QEMU."""

from __future__ import annotations

import argparse
import json
import math
import os
import shutil
import subprocess
import sys
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir", type=Path, default=ROOT / "build")
    parser.add_argument("--graphics", action="store_true", help="Open QEMU's SDL display")
    parser.add_argument("--seconds", type=float, default=0, help="Stop after this many seconds (0: until Ctrl+C)")
    parser.add_argument("--log", type=Path, help="Save QEMU output to this file")
    args = parser.parse_args()
    if not math.isfinite(args.seconds) or args.seconds < 0:
        parser.error("--seconds must be finite and nonnegative")

    build = args.build_dir.resolve()
    qemu = shutil.which("qemu-system-xtensa")
    idf_path = os.environ.get("IDF_PATH")
    if not qemu or not idf_path:
        parser.error("Activate ESP-IDF and install qemu-xtensa, or use scripts/run-qemu.ps1")
    flash_metadata = build / "flasher_args.json"
    if not flash_metadata.is_file():
        parser.error(f"Missing {flash_metadata}; run idf.py build first")
    metadata = json.loads(flash_metadata.read_text(encoding="utf-8"))
    if metadata["extra_esptool_args"]["chip"] != "esp32s3":
        parser.error("This launcher expects an ESP32-S3 build")
    for filename in metadata["flash_files"].values():
        if not (build / filename).is_file():
            parser.error(f"Missing firmware file: {build / filename}")

    # Use IDF's own machine settings and default eFuses for this SDK version.
    sys.path.insert(0, str(Path(idf_path) / "tools"))
    from idf_py_actions.qemu_ext import QEMU_TARGETS

    target = QEMU_TARGETS["esp32s3"]
    image = build / "qemu_flash.bin"
    subprocess.run(
        [sys.executable, "-m", "esptool", "--chip", "esp32s3", "merge-bin",
         "--output", str(image), "--pad-to-size", metadata["flash_settings"]["flash_size"],
         "@flash_args"],
        cwd=build, check=True,
    )
    efuse = build / "qemu_efuse.bin"
    if not efuse.exists():
        efuse.write_bytes(target.default_efuse)
    command = [
        qemu, *target.qemu_args.split(),
        "-drive", f"file={image.as_posix()},if=mtd,format=raw",
        "-drive", f"file={efuse.as_posix()},if=none,format=raw,id=efuse",
        "-global", "driver=nvram.esp32s3.efuse,property=drive,value=efuse",
        "-global", "driver=timer.esp32s3.timg,property=wdt_disable,value=true",
        "-nic", "user,model=open_eth", "-display", "sdl" if args.graphics else "none",
        "-serial", "stdio", "-monitor", "none",
    ]
    print(f"[QEMU] Loading firmware from {build}; Ctrl+C to stop.", flush=True)
    print("[QEMU] Launching a process does not verify app_main or the watch display.", flush=True)
    output = None
    process = None
    try:
        if args.log:
            args.log.parent.mkdir(parents=True, exist_ok=True)
            output = args.log.open("wb")
        process = subprocess.Popen(command, cwd=build, stdout=output, stderr=subprocess.STDOUT)
        try:
            return process.wait(timeout=args.seconds or None)
        except subprocess.TimeoutExpired:
            print(f"[QEMU] Observation stopped after {args.seconds:g}s; no application success inferred.")
            return 124
        except KeyboardInterrupt:
            return 130
    finally:
        if process is not None and process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
        if output is not None:
            output.close()


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError) as exc:
        print(f"[QEMU] ERROR: {exc}", file=sys.stderr)
        raise SystemExit(1)
