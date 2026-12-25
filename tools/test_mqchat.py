#!/usr/bin/env python3
"""Prepare Java protocol fixtures, or verify real QEMU against a loopback TLS broker.

Uses the Android project's unmodified PeerProtocol, PeerMqtt and MqttClient sources.
Requires a JDK (defaults to the locally installed Android Studio JBR).
"""
from __future__ import annotations
import argparse
import os
from pathlib import Path
import re
import shutil
import socket
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[1]
WORK = ROOT / '.tmp/mqchat'
OUT = ROOT / 'artifacts'


def wait_for(check, seconds=90):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        if check():
            return
        time.sleep(.2)
    raise AssertionError('Timed out waiting for MQChat test condition')


def read(path):
    return path.read_text(encoding='utf-8', errors='replace') if path.exists() else ''


def monitor_command(port, command):
    with socket.create_connection(('127.0.0.1', port), timeout=5) as monitor:
        monitor.settimeout(5)
        monitor.recv(4096)
        encoded = command.encode('ascii')
        monitor.sendall(encoded + b'\n')
        response = b''
        while True:
            try:
                data = monitor.recv(4096)
            except ConnectionResetError:
                if command == 'quit':
                    return  # Windows QEMU may reset HMP while exiting.
                raise
            if not data:
                return
            response += data
            if command != 'quit':
                echoed = response.find(encoded)
                if echoed >= 0 and b'\r\n(qemu) ' in response[echoed + len(encoded):]:
                    return


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action', choices=['prepare', 'verify'])
    parser.add_argument('--android-project', type=Path, default=Path('D:/AndroidStudioProjects/MQChat'))
    parser.add_argument('--jdk', type=Path, default=Path('D:/Program Files/Android/Android Studio/jbr'))
    parser.add_argument('--build-dir', type=Path, default=ROOT / 'build-mqchat')
    args = parser.parse_args()
    java = args.jdk / 'bin/java.exe'
    WORK.mkdir(parents=True, exist_ok=True)
    OUT.mkdir(exist_ok=True)
    if args.action == 'prepare':
        source = args.android_project / 'app/src/main/java/com/packages/mqchat'
        subprocess.run([str(args.jdk / 'bin/javac.exe'), '-encoding', 'UTF-8', '-d', str(WORK / 'classes'),
                        *[str(source / (name + '.java')) for name in ['PeerProtocol', 'PeerMqtt', 'MqttClient']],
                        str(ROOT / 'tools/mqchat/BitmapFactory.java'), str(ROOT / 'tools/mqchat/InteropPeer.java')], check=True)
        keytool = str(args.jdk / 'bin/keytool.exe')
        store = WORK / 'broker.p12'
        if not store.exists():
            subprocess.run([keytool, '-genkeypair', '-alias', 'mqchat-local-test', '-keyalg', 'RSA', '-keysize', '2048',
                            '-sigalg', 'SHA256withRSA', '-validity', '3650', '-dname', 'CN=localhost',
                            '-ext', 'SAN=IP:127.0.0.1,IP:10.0.2.2,DNS:localhost', '-ext', 'BC=ca:true',
                            '-storetype', 'PKCS12', '-keystore', str(store), '-storepass', 'mqchat-test-only',
                            '-keypass', 'mqchat-test-only', '-noprompt'], check=True)
        subprocess.run([keytool, '-exportcert', '-rfc', '-alias', 'mqchat-local-test', '-keystore', str(store),
                        '-storepass', 'mqchat-test-only', '-file', str(WORK / 'ca.pem')], check=True)
        subprocess.run([str(java), '-cp', str(WORK / 'classes'), 'com.packages.mqchat.InteropPeer', 'prepare', str(WORK)], check=True)
        args.build_dir.mkdir(parents=True, exist_ok=True)
        config = read(ROOT / 'build-qemu/sdkconfig')
        if 'CONFIG_AIWATCH_DISPLAY_QEMU_RGB=y' not in config:
            raise AssertionError('Build the normal QEMU configuration first')
        values = {'AIWATCH_MQCHAT_ENABLE': 'y', 'AIWATCH_MQCHAT_PROBE': 'y',
                  'AIWATCH_MQCHAT_BROKER_URI': '"mqtts://10.0.2.2:18883"'}
        for key, value in values.items():
            config = re.sub(rf'^(?:CONFIG_{key}=.*|# CONFIG_{key} is not set)\n?', '', config, flags=re.M)
            config += f'\nCONFIG_{key}={value}\n'
        (args.build_dir / 'sdkconfig').write_text(config, encoding='utf-8')
        print('MQCHAT_TEST_PREPARED (private test keys stay under ignored .tmp/)')
        return 0

    if not (args.build_dir / 'aiwatch.bin').exists():
        raise AssertionError('Build the MQChat probe firmware first')
    if not shutil.which('qemu-system-xtensa'):
        raise AssertionError('Activate ESP-IDF first')
    (WORK / 'hold-receipts').write_text('Hold until watchdog-independent firmware reboot', encoding='ascii')
    java_log = OUT / 'mqchat-java-interop.log'
    serial = OUT / 'mqchat-qemu-interop.log'
    with socket.socket() as sock:
        sock.bind(('127.0.0.1', 0))
        port = sock.getsockname()[1]
    qemu = peer = None
    with java_log.open('wb') as java_output, (OUT / 'mqchat-qemu-launch.log').open('wb') as launch_output:
        try:
            peer = subprocess.Popen([str(java), '-cp', str(WORK / 'classes'), 'com.packages.mqchat.InteropPeer', 'serve', str(WORK)],
                                    cwd=ROOT, stdout=java_output, stderr=subprocess.STDOUT)
            wait_for(lambda: 'LOCAL_TLS_MQTT_READY' in read(java_log), 30)
            serial.unlink(missing_ok=True)
            qemu = subprocess.Popen([sys.executable, str(ROOT / 'qemu/run_firmware.py'), '--build-dir', str(args.build_dir),
                                     '--headless', '--seconds', '300', '--log', str(serial), '--monitor-port', str(port),
                                     '--screenshot', str(OUT / 'mqchat-start.ppm'), '--shot-at', '4'],
                                    cwd=ROOT, stdout=launch_output, stderr=subprocess.STDOUT)
            wait_for(lambda: 'chat_broker_acked=1' in read(serial) and 'duplicate=1' in read(serial), 150)
            before = read(serial)
            assert 'chat_delivered=' not in before, 'PUBACK incorrectly treated as peer delivery'
            assert 'JAVA_PROTOCOL_VECTORS_OK' in before
            assert 'JAVA_REPLY_FULL_TEXT_OK' in before, 'Fragmented Java reply did not round-trip intact'
            assert 'JAVA_WATCH_CHAT_OK' in read(java_log)
            first_code = re.search(r'identity_ready code=(\w+)', before).group(1)
            monitor_command(port, 'system_reset')
            (WORK / 'hold-receipts').unlink()
            captures = set()
            def capture_ui():
                pages = re.findall(r'aiwatch.mqchat.ui: page=(\d+)', read(serial))
                if pages and pages[-1] not in captures:
                    page = pages[-1]
                    time.sleep(.3)  # Allow the LVGL frame to finish after navigation.
                    monitor_command(port, 'screendump ' + (OUT / f'mqchat-page-{page}.ppm').as_posix())
                    captures.add(page)
                return False
            wait_for(lambda: capture_ui() or 'MQCHAT_INTEROP_OK' in read(serial), 180)
            result = read(serial)
            codes = re.findall(r'identity_ready code=(\w+)', result)
            assert len(codes) >= 2 and all(code == first_code for code in codes), 'Identity changed across reboot'
            assert result.count('JAVA_PROTOCOL_VECTORS_OK') >= 2
            assert 'JAVA_WATCH_RECEIPT_OK' in read(java_log)
            assert 'JAVA_INTEROP_FAILED' not in read(java_log)
            assert 'JAVA_QUICK_REPLY_OK' in read(java_log)
            assert 'JAVA_FREE_TEXT_OK' in read(java_log)
            assert 'MQCHAT_FREE_TEXT_HISTORY_OK' in result
            draft_sizes = [int(x) for x in re.findall(r'aiwatch.mqchat.ui: page=7 .*?draft_bytes=(\d+)', result)]
            assert sum(size > 0 for size in draft_sizes) >= 2 and draft_sizes[-1] == 0, 'Compose draft was not retained then cleared after save'
            assert 'MQCHAT_HISTORY_OK' in result and 'MQCHAT_UI_SMOKE_READY' in result
            offsets = [int(x) for x in re.findall(r'aiwatch.mqchat.ui: page=5 age=0 offset=(\d+)', result)]
            assert any(a >= 509 and b == 0 for a, b in zip(offsets, offsets[1:])), 'Previous chunk did not restore the exact start'
            assert {'1', '2', '3', '4', '5', '6', '7'} <= captures, 'UI page screenshots missing'
            assert not re.search(r'Guru Meditation|CORRUPT HEAP|stack canary|MQCHAT_PROBE_FAILED', result)
            final = re.search(r'MQCHAT_INTEROP_OK[^\r\n]*', result).group(0)
            # Cover a new emulator process as well as system_reset. The normal
            # launcher merges firmware on startup; preserve NVS explicitly.
            monitor_command(port, 'quit')
            qemu.wait(timeout=10)
            cold_log = OUT / 'mqchat-qemu-relaunch.log'
            cold_log.unlink(missing_ok=True)
            qemu = subprocess.Popen([sys.executable, str(ROOT / 'qemu/run_firmware.py'), '--build-dir', str(args.build_dir),
                                     '--preserve-mqchat', '--headless', '--seconds', '180', '--log', str(cold_log),
                                     '--monitor-port', str(port), '--screenshot', str(OUT / 'mqchat-relaunch.ppm'), '--shot-at', '4'],
                                    cwd=ROOT, stdout=launch_output, stderr=subprocess.STDOUT)
            wait_for(lambda: 'MQCHAT_INTEROP_OK' in read(cold_log), 150)
            cold_result = read(cold_log)
            assert 'MQCHAT_HISTORY_OK' in cold_result and 'MQCHAT_UI_SMOKE_READY' in cold_result
            assert 'MQCHAT_FREE_TEXT_HISTORY_OK' in cold_result
            assert 'MQCHAT_UI_SMOKE_READY history_count=8' in cold_result, 'History ring bound was not exercised'
            monitor_command(port, 'screendump ' + (OUT / 'mqchat-chat-final.ppm').as_posix())
            assert f'identity_ready code={first_code}' in cold_result
            assert not re.search(r'Guru Meditation|CORRUPT HEAP|stack canary|MQCHAT_PROBE_FAILED', cold_result)
            print(final)
            print('MQCHAT_QEMU_VERIFY_OK java_protocol=ok tls=ok friend=ok chinese_emoji=ok '
                  'puback_vs_delivery=ok duplicate=ok identity_reboot=ok pending_retry_reboot=ok emulator_relaunch=ok '
                  'history_chunks=ok quick_reply=ok free_text=ok draft_lifecycle=ok ui_smoke=ok')
            return 0
        finally:
            # Ask the emulator itself to exit; killing only its Python launcher
            # on Windows would leave an orphan QEMU holding the flash image.
            if qemu and qemu.poll() is None:
                try:
                    monitor_command(port, 'quit')
                    qemu.wait(timeout=8)
                except (OSError, subprocess.TimeoutExpired):
                    pass
            for process in (qemu, peer):
                if process and process.poll() is None:
                    if os.name == 'nt':
                        subprocess.run(['taskkill', '/PID', str(process.pid), '/T', '/F'],
                                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=False)
                    else:
                        process.terminate()
                    try:
                        process.wait(timeout=8)
                    except subprocess.TimeoutExpired:
                        process.kill()
                        process.wait()
            (WORK / 'hold-receipts').unlink(missing_ok=True)


if __name__ == '__main__':
    raise SystemExit(main())
