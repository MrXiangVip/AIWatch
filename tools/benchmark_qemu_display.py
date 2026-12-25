#!/usr/bin/env python3
"""Measure actual QEMU framebuffer transitions; run after activating ESP-IDF.

Requires the default development backend/config (host port 8080). Do not run
another QEMU consumer concurrently. --graphics uses the actual SDL window;
otherwise SDL consumes frames with its dummy driver. HMP screenshot sampling
observes QEMU's surface, not the physical monitor's presentation timestamps.
"""
from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import re
import socket
import statistics
import subprocess
import sys
import time
import urllib.request

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'qemu'))
from ppm_to_png import read_ppm, write_png


def request(path, payload=None):
    req = urllib.request.Request('http://127.0.0.1:8080' + path,
        data=None if payload is None else json.dumps(payload).encode(),
        headers={'Content-Type': 'application/json'})
    with urllib.request.urlopen(req, timeout=3) as response:
        return json.load(response)


def wait_for(predicate, seconds=45):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        try:
            if predicate():
                return
        except (OSError, ValueError):
            pass
        time.sleep(.1)
    raise RuntimeError('Timed out waiting for QEMU/backend')


class Monitor:
    def __init__(self, port):
        self.connection = socket.create_connection(('127.0.0.1', port), timeout=4)
        self.connection.settimeout(5)
        self.connection.recv(4096)

    def command(self, command):
        encoded = command.encode('ascii')
        self.connection.sendall(encoded + b'\n')
        result = b''
        while True:
            chunk = self.connection.recv(65536)
            if not chunk:
                return result
            result += chunk
            echo = result.find(encoded)
            if echo >= 0 and b'\r\n(qemu) ' in result[echo + len(encoded):]:
                return result


def distribution(values):
    ordered = sorted(values)
    return {'count': len(values), 'mean_ms': round(statistics.mean(values), 3),
            'p95_ms': round(ordered[max(0, (len(ordered) * 95 + 99) // 100 - 1)], 3),
            'max_ms': round(max(values), 3)}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--label', required=True)
    parser.add_argument('--build-dir', type=Path, default=ROOT / 'build-qemu')
    parser.add_argument('--rounds', type=int, default=3)
    parser.add_argument('--graphics', action='store_true')
    args = parser.parse_args()
    if not re.fullmatch(r'[A-Za-z0-9_-]+', args.label) or not 1 <= args.rounds <= 10:
        parser.error('Use an alphanumeric label and 1..10 rounds')

    output = ROOT / 'artifacts'
    output.mkdir(exist_ok=True)
    prefix = output / ('qemu-perf-' + args.label)
    log = prefix.with_suffix('.log')
    initial = prefix.with_suffix('.ppm')
    sample = output / ('qemu-perf-' + args.label + '-sample.ppm')
    backend = launcher = monitor = backend_log = None
    samples_ms = []
    transitions = []
    targets = {}
    try:
        try:
            if request('/api/v1/health').get('service') != 'aiwatch-backend':
                raise RuntimeError('Port 8080 is not the AIWatch backend')
        except OSError:
            backend_log = prefix.with_suffix('.backend.log').open('wb')
            backend = subprocess.Popen([sys.executable, str(ROOT / 'backend/server.py'),
                '--port', '8080'], cwd=ROOT, stdout=backend_log, stderr=subprocess.STDOUT)
            wait_for(lambda: request('/api/v1/health')['ok'])
        initial.unlink(missing_ok=True)
        log.unlink(missing_ok=True)
        with socket.socket() as listener:
            listener.bind(('127.0.0.1', 0))
            port = listener.getsockname()[1]
        launcher = subprocess.Popen([sys.executable, str(ROOT / 'qemu/run_firmware.py'),
            '--build-dir', str(args.build_dir.resolve()),
            '--graphics' if args.graphics else '--headless', '--seconds', '120',
            '--log', str(log), '--monitor-port', str(port),
            '--screenshot', str(initial), '--shot-at', '3'], cwd=ROOT)
        wait_for(lambda: initial.exists() and 'Ethernet ready' in log.read_text(errors='replace'))
        # The launcher's one-shot screenshot must finish before the persistent monitor connects.
        time.sleep(.5)
        monitor = Monitor(port)

        def capture():
            started = time.perf_counter()
            sample.unlink(missing_ok=True)
            result = monitor.command(f'screendump "{sample.as_posix()}"')
            if not sample.exists():
                raise RuntimeError('QEMU screendump failed: ' + repr(result[-200:]))
            width, height, pixels = read_ppm(sample)
            if (width, height) != (240, 240):
                raise RuntimeError('Benchmark requires a 240x240 firmware configuration')
            samples_ms.append((time.perf_counter() - started) * 1000)
            return pixels

        current = capture()
        for iteration in range(args.rounds + 1):
            for app_id, app in enumerate(('heart', 'steps', 'weather', 'settings'), 1):
                started = time.perf_counter()
                request('/api/v1/input/events', {'action': 'app_open', 'phase': 'short', 'app_id': app_id})
                first_change = last_change = None
                last_pixels = current
                deadline = started + 8
                while time.perf_counter() < deadline:
                    pixels = capture()
                    observed = time.perf_counter()
                    if pixels != last_pixels:
                        if first_change is None:
                            first_change = observed
                        last_change = observed
                        last_pixels = pixels
                    if iteration:
                        completed = pixels == targets[app]
                    else:
                        completed = last_change is not None and observed - last_change >= .3
                    if completed:
                        finished = observed if iteration else last_change
                        break
                    time.sleep(.01)
                else:
                    raise RuntimeError(f'Transition timed out: {app}, iteration {iteration}')
                if iteration == 0:
                    targets[app] = pixels
                    write_png(output / f'qemu-perf-{args.label}-{app}.png', 240, 240, pixels)
                latency = (finished - started) * 1000
                transitions.append({'app': app, 'first_open': iteration == 0,
                    'completed_ms': round(latency, 3),
                    'first_change_ms': round((first_change - started) * 1000, 3) if first_change else None})
                current = pixels
                print(f'{args.label}: {app} first={iteration == 0} surface_complete_ms={latency:.1f}', flush=True)

        # Get a final cumulative report after every measured transition.
        time.sleep(5.5)
        runtime = log.read_text(errors='replace')
        for failure in ('Guru Meditation', 'assert failed', 'abort() was called', 'Stack canary', 'LVGL lock timeout'):
            if failure in runtime:
                raise AssertionError(failure)
        guest = {}
        for line in runtime.splitlines():
            if 'aiwatch.perf:' in line:
                guest.update({key: int(value) for key, value in re.findall(r'(\w+)=(\d+)', line)})
        if not guest.get('frames'):
            raise AssertionError('No performance report; enable AIWATCH_QEMU_PERF_ENABLE')
        mode_match = re.search(r'QEMU render mode=(\w+) buffer_bytes=(\d+) buffers=(\d+)', runtime)
        if not mode_match:
            raise AssertionError('Missing render mode diagnostic')
        mode = mode_match.group(1)
        if mode == 'full' and (guest['max_flushes'] != 1 or guest['flushes'] != guest['frames']):
            raise AssertionError('Full-frame rendering submitted more than once per refresh')
        report = {'label': args.label, 'graphics': args.graphics,
            'render_mode': mode, 'buffer_bytes_each': int(mode_match.group(2)),
            'buffer_count': int(mode_match.group(3)),
            'surface_sampling_ms': distribution(samples_ms),
            'first_open_surface_ms': distribution([t['completed_ms'] for t in transitions if t['first_open']]),
            'cached_surface_ms': distribution([t['completed_ms'] for t in transitions if not t['first_open']]),
            'transitions': transitions, 'guest_cumulative': guest,
            'create_us': {app: int(us) for app, us in re.findall(r'created app (\d+) create_us=(\d+)', runtime)},
            'notes': ['Host latency includes unchanged 250ms HTTP input polling and screenshot observation overhead.',
                      'Surface sampling does not measure physical SDL window presentation or monitor refresh.',
                      'First-open completion is estimated by 300ms stability; cached transitions match reference pixels.']}
        prefix.with_suffix('.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
        print(json.dumps({key: value for key, value in report.items() if key not in ('transitions', 'notes')}, indent=2), flush=True)
        print('QEMU_DISPLAY_BENCHMARK_OK', flush=True)
    finally:
        if monitor:
            try:
                monitor.command('quit')
            except OSError:
                pass
            monitor.connection.close()
        if launcher and launcher.poll() is None:
            try:
                launcher.wait(timeout=5)
            except subprocess.TimeoutExpired:
                if os.name == 'nt':
                    subprocess.run(['taskkill', '/PID', str(launcher.pid), '/T', '/F'],
                                   check=False, stdout=subprocess.DEVNULL)
                else:
                    launcher.terminate()
                launcher.wait(timeout=5)
        if backend:
            backend.terminate()
            backend.wait(timeout=5)
        if backend_log:
            backend_log.close()


if __name__ == '__main__':
    main()
