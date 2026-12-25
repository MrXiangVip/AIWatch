#!/usr/bin/env python3
"""Exercise the built firmware in actual QEMU (requires activated ESP-IDF).

Uses/reuses the local development backend on port 8080, as configured in
sdkconfig.qemu.defaults. Sends test input events; screenshots/logs go to artifacts/.
Run without another QEMU instance consuming that backend's input events.
"""
from pathlib import Path
import argparse
import json
import os
import socket
import subprocess
import sys
import time
import urllib.request

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'qemu'))
from ppm_to_png import read_ppm, write_png

OUT = ROOT / 'artifacts'
OUT.mkdir(exist_ok=True)
BASE = 'http://127.0.0.1:8080'
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--expect-city', help='Also require a successful firmware city lookup before opening Weather')
parser.add_argument('--expect-weather', action='store_true',
                    help='Require real weather in the firmware and backend before opening Weather')
parser.add_argument('--expect-weather-extras', action='store_true',
                    help='Also require valid humidity, feels-like temperature and wind speed')
args = parser.parse_args()
if args.expect_weather_extras:
    args.expect_weather = True

def request(path, data=None):
    body = None if data is None else json.dumps(data).encode()
    req = urllib.request.Request(BASE + path, data=body,
        headers={'Content-Type': 'application/json'})
    with urllib.request.urlopen(req, timeout=2) as response:
        return json.load(response)

def wait_for(predicate, seconds=15):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        try:
            if predicate():
                return
        except (OSError, ValueError):
            pass
        time.sleep(.15)
    raise AssertionError('timed out waiting for QEMU/backend')

backend = None
qemu = None
backend_log = None
try:
    try:
        assert request('/api/v1/health')['service'] == 'aiwatch-backend'
        print('Reusing existing AIWatch development backend', flush=True)
    except OSError:
        backend_log = (OUT / 'framework-verify-backend.log').open('wb')
        backend = subprocess.Popen([sys.executable, str(ROOT/'backend/server.py'),
            '--port', '8080'], cwd=ROOT, stdout=backend_log, stderr=subprocess.STDOUT)
        wait_for(lambda: request('/api/v1/health')['ok'])

    with socket.socket() as listener:
        listener.bind(('127.0.0.1', 0))
        monitor_port = listener.getsockname()[1]
    log = OUT/'framework-qemu-runtime.log'
    initial = OUT/'framework-start.ppm'
    initial.unlink(missing_ok=True)
    log.unlink(missing_ok=True)
    qemu = subprocess.Popen([sys.executable, str(ROOT/'qemu/run_firmware.py'),
        '--build-dir', str(ROOT/'build-qemu'), '--headless', '--seconds', '210',
        '--log', str(log), '--monitor-port', str(monitor_port),
        '--screenshot', str(initial), '--shot-at', '3'], cwd=ROOT)
    wait_for(lambda: log.exists() and 'Ethernet ready' in log.read_text(errors='replace'), seconds=45)
    wait_for(lambda: initial.exists())
    time.sleep(1)

    def monitor_command(command):
        with socket.create_connection(('127.0.0.1', monitor_port), timeout=3) as connection:
            connection.settimeout(2)
            connection.recv(4096)
            encoded = command.encode('ascii')
            connection.sendall(encoded + b'\n')
            # HMP redraws the input line on each keystroke. The initial prompt
            # can arrive late, so wait for a prompt AFTER the full command echo.
            result = b''
            while True:
                chunk = connection.recv(4096)
                if not chunk:
                    return result
                result += chunk
                echo = result.find(encoded)
                if echo >= 0 and b'\r\n(qemu) ' in result[echo + len(encoded):]:
                    return result

    def shot(name):
        path = OUT/f'framework-{name}.ppm'
        path.unlink(missing_ok=True)
        monitor_command(f'screendump "{path.as_posix()}"')
        wait_for(lambda: path.exists() and path.stat().st_size >= 240*240*3)
        width, height, pixels = read_ppm(path)
        assert (width, height) == (240, 240)
        assert len(set(pixels)) > 10, f'blank framebuffer: {name}'
        write_png(path.with_suffix('.png'), width, height, pixels)
        print(f'Captured {name}', flush=True)
        return pixels

    def send(action, phase='short', app=None, app_id=None):
        payload = {'action': action, 'phase': phase}
        if app: payload['app'] = app
        if app_id is not None: payload['app_id'] = app_id
        assert request('/api/v1/input/events', payload)['ok']
        time.sleep(.85)

    face = shot('watch')
    # DHCP readiness can precede remote input's first successful poll. That
    # poll establishes a cursor and deliberately skips earlier events. HOME
    # is safe to retry here because it is a no-op once the list is open.
    for attempt in range(6):
        send('home')
        apps = shot('apps')
        if apps != face:
            break
    else:
        raise AssertionError('HOME did not open apps after remote-input startup retries')
    send('home')
    assert shot('apps-home') == apps, 'HOME should not leave the app list'
    # Each catalog entry has its own page. Direct app switching must balance exits.
    details = []
    for app_id, app in enumerate(('heart', 'steps', 'weather', 'settings'), start=1):
        if app == 'weather' and args.expect_city:
            wait_for(lambda: f'aiwatch.location: status=1 city={args.expect_city}\n'
                     in log.read_text(errors='replace'), seconds=45)
        if app == 'weather' and args.expect_weather:
            wait_for(lambda: 'aiwatch.weather: status=2 city=' in log.read_text(errors='replace'), seconds=80)
            actual = request('/api/v1/weather/current')['data']
            assert actual['status'] == 'ready' and actual['has_data'], actual
            assert isinstance(actual['temperature_c'], (int, float)) and actual['city']
            if args.expect_city:
                assert actual['city'] == args.expect_city, actual
            if args.expect_weather_extras:
                for flag, field, lower, upper in (
                        ('has_humidity', 'humidity_pct', 0, 100),
                        ('has_feels_like', 'feels_like_c', -150, 100),
                        ('has_wind', 'wind_speed_ms', 0, 150)):
                    assert actual.get(flag) is True and type(actual.get(field)) in (int, float), actual
                    assert lower <= actual[field] <= upper, actual
                wait_for(lambda: any('aiwatch.weather: status=2 ' in line and 'extras=111 ' in line
                                     for line in log.read_text(errors='replace').splitlines()), seconds=10)
            print('WEATHER_QEMU_DATA=' + json.dumps(actual, ensure_ascii=True), flush=True)
        send('app_open', app_id=app_id)
        detail = shot(app)
        assert detail != apps and detail not in details, f'{app}: page not independent'
        details.append(detail)
        send('app_open', app_id=app_id)
        assert shot(app + '-repeat') == detail, 'opening active app changed its page'

    # Unknown ids must preserve the current page and lifecycle.
    send('app_open', app_id=255)
    time.sleep(2)
    assert shot('unknown-app') == details[-1], 'unknown app replaced current page'

    # Voice overlay exits the active application and re-enters the cached page.
    send('voice', 'press')
    shot('settings-voice')
    send('voice', 'release')
    send('back')
    assert shot('settings-restored') == details[-1], 'voice lost the previous app'
    send('home')
    assert shot('apps-home-from-app') == apps
    send('app_open', app='heart')
    assert shot('heart-reopened') == details[0], 'cached page was not restored'
    send('back')
    assert shot('apps-back') == apps, 'BACK from app should return to apps'
    send('voice', 'press')
    listening = shot('voice-listening')
    assert listening != apps
    send('voice', 'release')
    assert shot('voice-result') != listening
    send('back')
    assert shot('voice-back') == apps, 'voice should restore its previous page'
    send('back')
    bright = shot('before-dim')
    send('back', 'long')
    dim = shot('dim')
    assert sum(dim) < sum(bright)*.6, 'long BACK did not dim framebuffer'
    send('back')
    assert shot('dim-back') == dim, 'BACK should be swallowed while dimmed'
    send('home')
    wake = shot('wake')
    assert sum(wake) > sum(dim)*1.7, 'HOME did not restore brightness'
    send('back', 'long')
    assert sum(shot('dim-before-voice')) < sum(wake)*.6, 'second dim action was lost'
    send('voice', 'press')
    assert shot('voice-wake') == listening, 'VOICE did not wake into listening page'
    send('voice', 'release')
    send('back')

    def assert_watch(name):
        # The clock can change; verify the next HOME opens the known app list
        # instead of comparing a stale watch-face screenshot.
        shot(name)
        send('home')
        assert shot(name + '-home') == apps, f'{name}: did not return to watch'
        send('back')

    # Long BACK from the list or an unconsumed application returns to watch.
    send('home')
    send('back', 'long')
    assert_watch('apps-long-back')
    send('app_open', app='steps')
    send('back', 'long')
    assert_watch('steps-long-back')

    # Voice HOME always leaves for the list, regardless of its origin.
    for origin in ('watch', 'heart'):
        if origin == 'heart':
            send('app_open', app='heart')
        send('voice', 'press')
        send('voice', 'release')
        send('home')
        assert shot('voice-home-from-' + origin) == apps, 'voice HOME must show apps'
        send('back')

    # Voice long BACK always goes to watch and must not restore its origin.
    for origin in ('watch', 'apps', 'weather'):
        if origin == 'apps':
            send('home')
        elif origin == 'weather':
            send('app_open', app='weather')
        send('voice', 'press')
        send('back', 'long')
        assert_watch('voice-long-back-from-' + origin)

    # Sleep is the existing dim display state. Verify waking from a retained
    # application, not only from the watch face used by manual sleep above.
    send('app_open', app='heart')
    before_sleep = shot('heart-before-sleep')
    print('Waiting 31 seconds to verify automatic sleep from an application', flush=True)
    time.sleep(31)
    auto_dim = shot('auto-dim')
    assert sum(auto_dim) < sum(before_sleep)*.6, 'inactivity timer did not dim'
    for action, phase in [('back', 'press'), ('back', 'short'), ('back', 'long'),
                          ('back', 'release'), ('home', 'long'), ('voice', 'release'),
                          ('app_open', 'short')]:
        send(action, phase, app_id=2 if action == 'app_open' else None)
        assert shot('sleep-ignore-' + action + '-' + phase) == auto_dim, 'sleep accepted a non-wake input'
    send('home')
    assert sum(shot('auto-wake')) > sum(auto_dim)*1.7
    assert_watch('sleep-home-watch')

    send('app_open', app='settings')
    settings_bright = shot('settings-before-sleep')
    print('Waiting 31 seconds to verify VOICE wake from a sleeping application', flush=True)
    time.sleep(31)
    assert sum(shot('settings-sleep')) < sum(settings_bright)*.6
    send('voice', 'press')
    assert shot('settings-sleep-voice') == listening, 'sleep VOICE must wake into listening'
    send('voice', 'release')
    send('back')
    assert shot('settings-sleep-restored') == details[3], 'short BACK lost the sleeping app'
    send('back', 'long')
    assert_watch('settings-sleep-long-back')
    runtime = log.read_text(errors='replace')
    assert 'AIWatch firmware started' in runtime
    assert 'Returned from app_main()' in runtime
    for failure in ['Guru Meditation', 'assert failed', 'abort() was called', 'Stack canary']:
        assert failure not in runtime, failure
    assert 'LVGL lock timeout' not in runtime
    # First enter creates each page once; repeat/open/voice must reuse cached pages.
    for app_id in range(1, 5):
        assert runtime.count(f'created app {app_id}') == 1, 'page was recreated'
        expected = {1: 4, 2: 2, 3: 2, 4: 4}[app_id]
        assert runtime.count(f'entered app {app_id}') == expected, 'unexpected onEnter count'
        assert runtime.count(f'exited app {app_id}') == expected, 'unbalanced onExit'
    assert 'created app 255' not in runtime
    print('FRAMEWORK_QEMU_VERIFY_OK startup=ok framebuffer=ok apps=4 lifecycle=ok '
          'unknown_id=ok navigation=ok voice=ok long_back=ok voice_home=ok '
          'dim_wake=ok sleep_filter=ok inactivity=ok', flush=True)
    if args.expect_weather:
        print('WEATHER_QEMU_VERIFY_OK real_provider=ok firmware=ok weather_page=ok', flush=True)
    if args.expect_weather_extras:
        print('WEATHER_EXTRAS_QEMU_VERIFY_OK humidity=ok feels_like=ok wind=ok', flush=True)
finally:
    if qemu and qemu.poll() is None:
        try:
            monitor_command('quit')
        except (OSError, NameError):
            pass
        try:
            qemu.wait(timeout=5)
        except subprocess.TimeoutExpired:
            if os.name == 'nt':
                # Terminate only this launcher's tree, including its QEMU child.
                subprocess.run(['taskkill', '/PID', str(qemu.pid), '/T', '/F'],
                               check=False, stdout=subprocess.DEVNULL)
            else:
                qemu.terminate()
            qemu.wait(timeout=5)
    if backend and backend.poll() is None:
        backend.terminate()
        backend.wait(timeout=5)
    if backend_log:
        backend_log.close()
