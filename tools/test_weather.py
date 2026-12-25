#!/usr/bin/env python3
"""Offline weather provider/cache/HTTP tests; no third-party packages required."""
from concurrent.futures import ThreadPoolExecutor
from datetime import datetime, timezone
from io import BytesIO
import copy
import json
from pathlib import Path
import sys
import threading
import unittest
from unittest.mock import patch
from urllib.parse import parse_qs, urlparse
import urllib.request

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'backend'))
from weather import OpenMeteoProvider, WeatherService
from server import AIWatchHTTPServer, BackendState
from test_location import until


class Location:
    def __init__(self):
        self.value = {'city': 'Shanghai', 'region': 'Shanghai', 'country_code': 'CN',
                      'source': 'client_ip', 'latitude': 31.23, 'longitude': 121.47,
                      'status': 'ready', 'has_data': True}
        self.peers = []

    def get(self, peer, **kwargs):
        self.peers.append(peer)
        return dict(self.value)


def weather_data():
    now = datetime.now(timezone.utc)
    return {'temperature_c': 12.3, 'low_c': 6.0, 'high_c': 15.0, 'weather_code': 2,
            'humidity_pct': 65.0, 'has_humidity': True,
            'feels_like_c': 9.2, 'has_feels_like': True,
            'wind_speed_ms': 2.1, 'has_wind': True,
            'condition': 'Cloudy', 'observed_at': now.strftime('%Y-%m-%dT%H:%M'),
            'forecast_date': now.strftime('%Y-%m-%d'), 'timezone': 'GMT', 'utc_offset_seconds': 0}


def provider_payload():
    now = weather_data()
    return {'current': {'temperature_2m': 12.3, 'weather_code': 2, 'time': now['observed_at'],
                        'relative_humidity_2m': 65, 'apparent_temperature': 9.2, 'wind_speed_10m': 2.1},
            'current_units': {'temperature_2m': '\u00b0C', 'relative_humidity_2m': '%',
                              'apparent_temperature': '\u00b0C', 'wind_speed_10m': 'm/s'},
            'daily': {'time': [now['forecast_date']], 'temperature_2m_max': [15], 'temperature_2m_min': [6]},
            'daily_units': {'temperature_2m_max': '\u00b0C', 'temperature_2m_min': '\u00b0C'},
            'timezone': 'GMT', 'utc_offset_seconds': 0}


def lookup_payload(payload):
    with patch('weather.urllib.request.urlopen', return_value=BytesIO(json.dumps(payload).encode())):
        return OpenMeteoProvider().lookup(31.23, 121.47)


class Provider:
    name = 'test-weather'

    def __init__(self):
        self.calls = []
        self.entered = threading.Event()
        self.release = threading.Event()
        self.fail = False
        self.data = weather_data()

    def lookup(self, lat, lon):
        self.calls.append((lat, lon))
        self.entered.set()
        if not self.release.wait(2):
            raise TimeoutError()
        if self.fail:
            raise OSError('offline')
        return dict(self.data)


class WeatherTests(unittest.TestCase):
    def test_cache_dedup_stale_retry_recovery(self):
        provider, location, now = Provider(), Location(), [0]
        service = WeatherService(location, provider=provider, ttl=10, retry=20, clock=lambda: now[0])
        with ThreadPoolExecutor(max_workers=8) as pool:
            results = list(pool.map(lambda _: service.get('8.8.8.8'), range(16)))
        self.assertTrue(provider.entered.wait(1))
        self.assertTrue(all(x['status'] == 'loading' and not x['has_data'] for x in results))
        self.assertEqual(provider.calls, [(31.23, 121.47)])
        provider.release.set()
        until(lambda: service.get('8.8.8.8')['status'] == 'ready')
        fresh = service.get('8.8.8.8')
        self.assertEqual(fresh['temperature_c'], 12.3)
        provider.fail = True
        now[0] = 11
        self.assertEqual(service.get('8.8.8.8')['status'], 'stale')
        until(lambda: not service.get('8.8.8.8')['refreshing'])
        for _ in range(10):
            stale = service.get('8.8.8.8')
        self.assertEqual(stale['updated_at'], fresh['updated_at'])
        self.assertEqual(stale['temperature_c'], 12.3)
        self.assertTrue(stale['has_humidity'])
        self.assertEqual(stale['feels_like_c'], 9.2)
        self.assertEqual(stale['wind_speed_ms'], 2.1)
        self.assertEqual(len(provider.calls), 2)
        provider.fail = False
        now[0] = 32
        service.get('8.8.8.8')
        until(lambda: service.get('8.8.8.8')['status'] == 'ready')
        self.assertEqual(len(provider.calls), 3)

    def test_city_change_never_relabels_old_weather(self):
        provider, location = Provider(), Location()
        service = WeatherService(location, provider=provider)
        provider.release.set()
        service.get('8.8.8.8')
        until(lambda: service.get('8.8.8.8')['status'] == 'ready')
        provider.release.clear()
        location.value.update(city='Beijing', latitude=39.9, longitude=116.4)
        new = service.get('8.8.8.8')
        self.assertEqual(new['city'], 'Beijing')
        self.assertFalse(new['has_data'])
        self.assertNotIn('temperature_c', new)
        provider.release.set()
        until(lambda: service.get('8.8.8.8')['status'] == 'ready')
        self.assertEqual(len(provider.calls), 2)
        location.value['status'] = 'stale'
        self.assertEqual(service.get('8.8.8.8')['status'], 'stale')

    def test_no_location_no_fake_weather_and_first_failure(self):
        provider, location = Provider(), Location()
        service = WeatherService(location, provider=provider)
        location.value.update(has_data=False, status='locating')
        self.assertEqual(service.get('8.8.8.8')['status'], 'locating')
        location.value['status'] = 'failed'
        self.assertEqual(service.get('8.8.8.8')['status'], 'failed')
        self.assertFalse(provider.calls)
        location.value.update(has_data=True, status='ready')
        provider.fail = True
        provider.release.set()
        service.get('8.8.8.8')
        until(lambda: service.get('8.8.8.8')['status'] == 'failed')
        failed = service.get('8.8.8.8')
        self.assertFalse(failed['has_data'])
        self.assertNotIn('temperature_c', failed)

    def test_bounded_workers_and_cache(self):
        provider, location = Provider(), Location()
        service = WeatherService(location, provider=provider, capacity=2, workers=1)
        service.get('8.8.8.8')
        self.assertTrue(provider.entered.wait(1))
        for city in ('Beijing', 'Ningbo', 'Shenzhen'):
            location.value['city'] = city
            self.assertEqual(service.get('8.8.8.8')['error'], 'busy')
        self.assertLessEqual(len(service.entries), 2)
        self.assertEqual(len(provider.calls), 1)
        provider.release.set()
        location.value['city'] = 'Shanghai'
        until(lambda: service.get('8.8.8.8')['status'] == 'ready')

    def test_old_daily_forecast_and_old_current_are_marked_stale(self):
        for observed, day in (('2000-01-01T12:00', '2000-01-01'),
                              (datetime.now(timezone.utc).strftime('%Y-%m-%dT00:00'),
                               datetime.now(timezone.utc).strftime('%Y-%m-%d'))):
            provider = Provider()
            provider.data.update(observed_at=observed, forecast_date=day)
            provider.release.set()
            service = WeatherService(Location(), provider=provider)
            service.get('8.8.8.8')
            until(lambda: service.get('8.8.8.8')['has_data'])
            # Freeze wall time to ensure the same-day midnight sample is >1h old.
            with patch('weather.datetime') as mocked:
                mocked.now.return_value = datetime.fromisoformat(day + 'T12:00+00:00') if day != '2000-01-01' else datetime.now(timezone.utc)
                mocked.fromisoformat.side_effect = datetime.fromisoformat
                self.assertEqual(service.get('8.8.8.8')['status'], 'stale')

    def test_provider_parameters_and_strict_validation(self):
        now = weather_data()
        payload = {'current': {'temperature_2m': 12.3, 'weather_code': 2, 'time': now['observed_at']},
                   'current_units': {'temperature_2m': '\u00b0C'},
                   'daily': {'time': [now['forecast_date']], 'temperature_2m_max': [15], 'temperature_2m_min': [6]},
                   'daily_units': {'temperature_2m_max': '\u00b0C', 'temperature_2m_min': '\u00b0C'},
                   'timezone': 'Asia/Shanghai', 'utc_offset_seconds': 28800}
        provider = OpenMeteoProvider()

        def lookup(data):
            with patch('weather.urllib.request.urlopen', return_value=BytesIO(json.dumps(data).encode())) as opened:
                result = provider.lookup(31.23, 121.47)
                url = urlparse(opened.call_args.args[0].full_url)
                self.assertEqual(url.scheme, 'https')
                query = parse_qs(url.query)
                self.assertEqual(query['timezone'], ['auto'])
                self.assertEqual(query['forecast_days'], ['1'])
                self.assertEqual(query['wind_speed_unit'], ['ms'])
                self.assertEqual(set(query['current'][0].split(',')), {
                    'temperature_2m', 'weather_code', 'relative_humidity_2m',
                    'apparent_temperature', 'wind_speed_10m'})
                return result

        self.assertEqual(lookup(payload)['condition'], 'Cloudy')
        bad = []
        for field, value in (('temperature_2m', None), ('temperature_2m', True),
                             ('temperature_2m', float('nan')), ('temperature_2m', 101),
                             ('weather_code', 999), ('weather_code', True), ('time', 'bad-time')):
            data = copy.deepcopy(payload)
            data['current'][field] = value
            bad.append(data)
        for field, value in (('time', []), ('time', ['2000-01-01']),
                             ('temperature_2m_min', [20]), ('temperature_2m_max', [None])):
            data = copy.deepcopy(payload)
            data['daily'][field] = value
            bad.append(data)
        bad.extend([{**payload, 'current_units': None}, {**payload, 'timezone': 'X' * 64},
                    {**payload, 'utc_offset_seconds': True}, [], {'error': True}])
        for data in bad:
            with self.subTest(data=data), self.assertRaises(ValueError):
                lookup(data)
        with patch('weather.urllib.request.urlopen', return_value=BytesIO(b'X' * 16385)):
            with self.assertRaises(ValueError):
                provider.lookup(31, 121)

    def test_optional_metrics_accept_zero_and_boundaries(self):
        result = lookup_payload(provider_payload())
        self.assertEqual(result['humidity_pct'], 65)
        self.assertEqual(result['feels_like_c'], 9.2)
        self.assertEqual(result['wind_speed_ms'], 2.1)
        for humidity, feels_like, wind in ((0, 0, 0), (100, -150, 150), (50.5, 100, 0.5)):
            payload = provider_payload()
            payload['current'].update(relative_humidity_2m=humidity,
                                      apparent_temperature=feels_like, wind_speed_10m=wind)
            result = lookup_payload(payload)
            for flag, key, expected in (('has_humidity', 'humidity_pct', humidity),
                                        ('has_feels_like', 'feels_like_c', feels_like),
                                        ('has_wind', 'wind_speed_ms', wind)):
                self.assertIs(result[flag], True)
                self.assertEqual(result[key], expected)

    def test_optional_metrics_missing_invalid_and_units_fail_independently(self):
        specs = (('relative_humidity_2m', 'humidity_pct', 'has_humidity', -1, 101),
                 ('apparent_temperature', 'feels_like_c', 'has_feels_like', -151, 101),
                 ('wind_speed_10m', 'wind_speed_ms', 'has_wind', -0.1, 151))
        for source, key, flag, low, high in specs:
            for value in (None, True, False, '12', [], {}, float('nan'), float('inf'), low, high, 10**400):
                with self.subTest(field=source, value=value):
                    payload = provider_payload()
                    payload['current'][source] = value
                    result = lookup_payload(payload)
                    self.assertIs(result[flag], False)
                    self.assertIsNone(result[key])
                    self.assertEqual(result['temperature_c'], 12.3)
                    self.assertEqual(result['condition'], 'Cloudy')
                    for _, other_key, other_flag, _, _ in specs:
                        if other_key != key:
                            self.assertIs(result[other_flag], True)
            for unit in (None, 'wrong', 1, True):
                payload = provider_payload()
                payload['current_units'][source] = unit
                result = lookup_payload(payload)
                self.assertFalse(result[flag])
                self.assertIsNone(result[key])
            for section in ('current', 'current_units'):
                payload = provider_payload()
                del payload[section][source]
                self.assertFalse(lookup_payload(payload)[flag])
        payload = provider_payload()
        for source, _, _, _, _ in specs:
            del payload['current'][source]
        result = lookup_payload(payload)
        self.assertEqual(result['temperature_c'], 12.3)
        self.assertTrue(all(result[flag] is False for _, _, flag, _, _ in specs))

    def test_new_response_does_not_keep_missing_metrics_from_previous_sample(self):
        provider, now = Provider(), [0]
        provider.release.set()
        service = WeatherService(Location(), provider=provider, ttl=10, clock=lambda: now[0])
        service.get('8.8.8.8')
        until(lambda: service.get('8.8.8.8')['status'] == 'ready')
        self.assertTrue(service.get('8.8.8.8')['has_wind'])
        provider.data.update(has_wind=False, wind_speed_ms=None,
                             has_humidity=False, humidity_pct=None)
        now[0] = 11
        service.get('8.8.8.8')
        until(lambda: service.get('8.8.8.8')['status'] == 'ready')
        result = service.get('8.8.8.8')
        self.assertFalse(result['has_wind'])
        self.assertIsNone(result['wind_speed_ms'])
        self.assertFalse(result['has_humidity'])
        self.assertTrue(result['has_feels_like'])

    def test_http_remains_responsive_during_weather_request(self):
        location, provider = Location(), Provider()
        weather = WeatherService(location, provider=provider)
        server = AIWatchHTTPServer(('127.0.0.1', 0), BackendState(location=location, weather=weather))
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()

        def get(path):
            request = urllib.request.Request(f'http://127.0.0.1:{server.server_port}' + path,
                                            headers={'X-Forwarded-For': '8.8.8.8'})
            with urllib.request.urlopen(request, timeout=1) as response:
                return json.load(response)
        try:
            self.assertEqual(get('/api/v1/weather/current')['data']['status'], 'loading')
            self.assertTrue(provider.entered.wait(1))
            self.assertEqual(location.peers[0], '127.0.0.1')
            self.assertTrue(get('/api/v1/health')['ok'])
            self.assertEqual(get('/api/v1/watch/state')['data']['temperature_c'], -128)
            provider.release.set()
            until(lambda: get('/api/v1/weather/current')['data']['status'] == 'ready')
            result = get('/api/v1/weather/current')['data']
            self.assertTrue(result['has_humidity'] and result['has_feels_like'] and result['has_wind'])
            self.assertEqual(result['wind_speed_ms'], 2.1)
        finally:
            provider.release.set()
            server.shutdown()
            server.server_close()
            thread.join(timeout=2)


if __name__ == '__main__':
    unittest.main(verbosity=2)
