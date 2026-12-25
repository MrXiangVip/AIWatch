#!/usr/bin/env python3
"""Offline tests for location lookup, HTTP isolation, caching and failure recovery."""
from concurrent.futures import ThreadPoolExecutor
from io import BytesIO
import json
from pathlib import Path
import sys
import threading
import time
import unittest
from unittest.mock import patch
import urllib.request

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'backend'))
from location import IpWhoIsProvider, LocationService
from server import AIWatchHTTPServer, BackendState


class Provider:
    name = 'test-fixture'

    def __init__(self):
        self.calls = []
        self.entered = threading.Event()
        self.release = threading.Event()
        self.fail = False

    def lookup(self, address):
        self.calls.append(address)
        self.entered.set()
        if not self.release.wait(2):
            raise TimeoutError()
        if self.fail:
            raise OSError('offline')
        return {'city': 'Shanghai', 'region': 'Shanghai', 'country_code': 'CN',
                'latitude': 31.23, 'longitude': 121.47}


def until(predicate):
    end = time.monotonic() + 3
    while time.monotonic() < end:
        if predicate():
            return
        time.sleep(.01)
    raise AssertionError('background lookup did not finish')


class LocationTests(unittest.TestCase):
    def test_async_single_flight_cache_stale_and_recovery(self):
        provider = Provider()
        now = [0]
        service = LocationService(provider=provider, ttl=10, retry=20, clock=lambda: now[0])
        with ThreadPoolExecutor(max_workers=8) as pool:
            results = list(pool.map(lambda _: service.get('8.8.8.8'), range(16)))
        self.assertTrue(provider.entered.wait(1))
        self.assertTrue(all(x['status'] == 'locating' for x in results))
        self.assertEqual(provider.calls, ['8.8.8.8'])
        provider.release.set()
        until(lambda: service.get('8.8.8.8')['status'] == 'ready')
        fresh = service.get('8.8.8.8')
        self.assertEqual(fresh['city'], 'Shanghai')
        self.assertEqual(fresh['source'], 'client_ip')
        self.assertEqual(len(provider.calls), 1)
        self.assertNotIn('latitude', fresh)
        self.assertEqual(service.get('8.8.8.8', include_coordinates=True)['latitude'], 31.23)
        provider.fail = True
        now[0] = 11
        self.assertEqual(service.get('8.8.8.8')['status'], 'stale')
        until(lambda: not service.get('8.8.8.8')['refreshing'])
        stale = service.get('8.8.8.8')
        self.assertEqual(stale['city'], 'Shanghai')
        self.assertEqual(stale['updated_at'], fresh['updated_at'])
        self.assertEqual(stale['error'], 'lookup_failed')
        for _ in range(10):
            service.get('8.8.8.8')
        self.assertEqual(len(provider.calls), 2)
        provider.fail = False
        now[0] = 32
        service.get('8.8.8.8')
        until(lambda: service.get('8.8.8.8')['status'] == 'ready')
        self.assertEqual(len(provider.calls), 3)

    def test_no_city_failure_has_no_fake_location(self):
        provider = Provider()
        provider.fail = True
        provider.release.set()
        service = LocationService(provider=provider)
        service.get('8.8.8.8')
        until(lambda: service.get('8.8.8.8')['status'] == 'failed')
        failed = service.get('8.8.8.8')
        self.assertFalse(failed['has_data'])
        self.assertNotIn('city', failed)

    def test_private_client_requires_explicit_development_mode(self):
        provider = Provider()
        service = LocationService(provider=provider)
        for address in ('127.0.0.1', '192.168.1.20', '::1', '::ffff:127.0.0.1', 'not-an-ip'):
            self.assertEqual(service.get(address)['status'], 'failed')
        self.assertEqual(provider.calls, [])
        service = LocationService(provider=provider, dev_egress=True)
        self.assertEqual(service.get('127.0.0.1')['source'], 'dev_public_egress')
        self.assertTrue(provider.entered.wait(1))
        self.assertEqual(provider.calls, [None])
        provider.release.set()
        until(lambda: service.get('192.168.1.20')['status'] == 'ready')
        self.assertEqual(len(provider.calls), 1)

    def test_bounded_workers_and_cache(self):
        provider = Provider()
        service = LocationService(provider=provider, capacity=2, workers=1)
        service.get('8.8.8.8')
        self.assertTrue(provider.entered.wait(1))
        self.assertEqual(service.get('1.1.1.1')['error'], 'busy')
        service.get('9.9.9.9')
        self.assertLessEqual(len(service.entries), 2)
        self.assertEqual(len(provider.calls), 1)
        provider.release.set()
        until(lambda: service.get('8.8.8.8')['status'] == 'ready')

    def test_provider_rejects_missing_city_mismatch_and_oversized_response(self):
        base = {'ip': '8.8.8.8', 'success': True, 'city': 'Mountain View',
                'region': 'California', 'country_code': 'US', 'latitude': 37.4, 'longitude': -122.1}
        provider = IpWhoIsProvider()
        with patch('location.urllib.request.urlopen', return_value=BytesIO(json.dumps(base).encode())) as open_url:
            self.assertEqual(provider.lookup('8.8.8.8')['city'], 'Mountain View')
            self.assertEqual(open_url.call_args.args[0].full_url, 'https://ipwho.is/8.8.8.8')
        for payload in ({**base, 'city': ''}, {**base, 'ip': '1.1.1.1'},
                        {**base, 'city': 'X' * 64}, {'success': False},
                        {**base, 'latitude': None}, {**base, 'longitude': 181},
                        {**base, 'latitude': True}, {**base, 'latitude': float('nan')}):
            with patch('location.urllib.request.urlopen', return_value=BytesIO(json.dumps(payload).encode())):
                with self.assertRaises(ValueError):
                    provider.lookup('8.8.8.8')
        with patch('location.urllib.request.urlopen', return_value=BytesIO(b'X' * 16385)):
            with self.assertRaises(ValueError):
                provider.lookup(None)

    def test_http_does_not_trust_forwarding_headers_or_block_watch_state(self):
        provider = Provider()
        location = LocationService(provider=provider)
        server = AIWatchHTTPServer(('127.0.0.1', 0), BackendState(location=location))
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        origin = f'http://127.0.0.1:{server.server_port}'

        def get(path, headers=None):
            request = urllib.request.Request(origin + path, headers=headers or {})
            with urllib.request.urlopen(request, timeout=1) as response:
                return json.load(response)

        try:
            result = get('/api/v1/location/city', {'X-Forwarded-For': '8.8.8.8'})['data']
            self.assertEqual(result['error'], 'non_public_client')
            self.assertFalse(provider.calls)
            location.dev_egress = True
            result = get('/api/v1/location/city')['data']
            self.assertEqual(result['status'], 'locating')
            self.assertTrue(provider.entered.wait(1))
            self.assertTrue(get('/api/v1/watch/state')['ok'])
            self.assertTrue(get('/api/v1/health')['ok'])
            provider.release.set()
            until(lambda: get('/api/v1/location/city')['data']['status'] == 'ready')
        finally:
            provider.release.set()
            server.shutdown()
            server.server_close()
            thread.join(timeout=2)


if __name__ == '__main__':
    unittest.main(verbosity=2)
