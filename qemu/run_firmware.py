#!/usr/bin/env python3
"""Load an existing ESP32-S3 firmware build in Espressif's actual QEMU."""

from __future__ import annotations

import argparse
import json
import math
import os
import shutil
import socket
import subprocess
import sys
import time
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir", type=Path, default=ROOT / "build")
    parser.add_argument("--graphics", action="store_true", help="Open QEMU's SDL display")
    parser.add_argument("--headless", action="store_true",
                        help="Use SDL's dummy video driver: consumes display frames without a window")
    parser.add_argument("--seconds", type=float, default=0, help="Stop after this many seconds (0: until Ctrl+C)")
    parser.add_argument("--log", type=Path, help="Save QEMU output to this file")
    parser.add_argument("--screenshot", type=Path,
                        help="After --shot-at seconds, ask QEMU monitor to dump the screen to this PNG/PPM file")
    parser.add_argument("--shot-at", type=float, default=8.0, help="Screenshot delay in seconds (default: 8)")
    parser.add_argument("--monitor-port", type=int, default=55555, help="TCP port for the QEMU monitor")
    parser.add_argument("--preserve-mqchat", action="store_true",
                        help="Preserve MQChat NVS from the previous image when its partition layout matches")
    args = parser.parse_args()
    if not math.isfinite(args.seconds) or args.seconds < 0:
        parser.error("--seconds must be finite and nonnegative")
    if args.headless and args.graphics:
        parser.error("--headless and --graphics are mutually exclusive")
    if args.screenshot and args.seconds and args.shot_at >= args.seconds:
        parser.error("--shot-at must be smaller than --seconds")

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
    saved_mqchat = []
    if args.preserve_mqchat and image.exists():
        # Parse both tables with the SDK's own parser. Refuse to copy identity
        # data into a moved/resized partition or over an application segment.
        sys.path.insert(0, str(Path(idf_path) / "components/partition_table"))
        from gen_esp32part import PartitionTable
        table_info = metadata['partition-table']
        table_bytes = (build / table_info['file']).read_bytes()
        table_offset = int(table_info['offset'], 0)
        new_table = PartitionTable.from_binary(table_bytes)
        with image.open('rb') as old_image:
            old_image.seek(table_offset)
            old_table = PartitionTable.from_binary(old_image.read(len(table_bytes)))
            for name in ('mqchat', 'mqhistory'):
                old_partition = next((p for p in old_table if p.name == name), None)
                new_partition = next((p for p in new_table if p.name == name), None)
                if name == 'mqhistory' and old_partition is None:
                    # First upgrade adds history, preserving the original identity.
                    if not new_partition or any(
                        p.offset < new_partition.offset + new_partition.size and
                        new_partition.offset < p.offset + p.size for p in old_table
                    ):
                        parser.error('New MQChat history overlaps an old partition; back up data before upgrading')
                    continue
                if not old_partition or not new_partition or any(
                    getattr(old_partition, field) != getattr(new_partition, field)
                    for field in ('offset', 'size', 'type', 'subtype')
                ):
                    parser.error(f'{name} partition layout differs; back up data before changing the layout')
                old_image.seek(new_partition.offset)
                saved = old_image.read(new_partition.size)
                if len(saved) != new_partition.size:
                    parser.error(f'Previous flash image is truncated in {name}; refusing to discard data')
                saved_mqchat.append((new_partition.offset, saved))
    subprocess.run(
        [sys.executable, "-m", "esptool", "--chip", "esp32s3", "merge-bin",
         "--output", str(image), "--pad-to-size", metadata["flash_settings"]["flash_size"],
         "@flash_args"],
        cwd=build, check=True,
    )
    if saved_mqchat:
        with image.open('r+b') as merged:
            for offset, saved in saved_mqchat:
                merged.seek(offset)
                merged.write(saved)
        print('[QEMU] Preserved MQChat identity and available history from the previous flash image.', flush=True)
    efuse = build / "qemu_efuse.bin"
    if not efuse.exists():
        efuse.write_bytes(target.default_efuse)
    display = "sdl" if (args.graphics or args.headless or args.screenshot) else "none"
    if args.screenshot:
        monitor = f"tcp:127.0.0.1:{args.monitor_port},server,nowait"
    else:
        monitor = "none"
    command = [
        qemu, *target.qemu_args.split(),
        "-drive", f"file={image.as_posix()},if=mtd,format=raw",
        "-drive", f"file={efuse.as_posix()},if=none,format=raw,id=efuse",
        "-global", "driver=nvram.esp32s3.efuse,property=drive,value=efuse",
        "-global", "driver=timer.esp32s3.timg,property=wdt_disable,value=true",
        "-nic", "user,model=open_eth", "-display", display,
        "-serial", "stdio", "-monitor", monitor,
    ]
    child_env = os.environ.copy()
    if args.headless or (args.screenshot and not args.graphics):
        # SDL still owns the display surface; the dummy video driver simply
        # does not map a host window, which is enough for frame consumption.
        child_env.setdefault("SDL_VIDEODRIVER", "dummy")
    print(f"[QEMU] Loading firmware from {build}; Ctrl+C to stop.", flush=True)
    print("[QEMU] Launching a process does not verify app_main or the watch display.", flush=True)
    output = None
    process = None

    def request_screenshot() -> None:
        time.sleep(args.shot_at)
        shot_path = args.screenshot.resolve()
        shot_path.parent.mkdir(parents=True, exist_ok=True)
        try:
            with socket.create_connection(("127.0.0.1", args.monitor_port), timeout=5) as mon:
                mon.settimeout(2.0)
                try:
                    mon.recv(4096)  # monitor banner/prompt
                except OSError:
                    pass
                # PPM is supported by every QEMU build; convert to PNG later if needed.
                ppm_path = shot_path if shot_path.suffix == ".ppm" else shot_path.with_suffix(".ppm")
                mon.sendall(f"screendump {ppm_path.as_posix()}\n".encode("ascii"))
                deadline = time.time() + 4.0
                while time.time() < deadline and not ppm_path.exists():
                    time.sleep(0.1)
            if ppm_path.exists():
                print(f"[QEMU] screenshot saved: {ppm_path}", flush=True)
            else:
                print("[QEMU] screenshot command sent but no file appeared", file=sys.stderr, flush=True)
        except OSError as exc:
            print(f"[QEMU] screenshot failed: {exc}", file=sys.stderr, flush=True)

    try:
        if args.log:
            args.log.parent.mkdir(parents=True, exist_ok=True)
            output = args.log.open("wb")
        process = subprocess.Popen(command, cwd=build, stdout=output, stderr=subprocess.STDOUT,
                                   env=child_env)
        if args.screenshot:
            import threading
            threading.Thread(target=request_screenshot, daemon=True).start()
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
