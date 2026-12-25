"""Weather provider adapter and bounded asynchronous cache (standard library only)."""
from __future__ import annotations

from collections import OrderedDict
from dataclasses import dataclass, field
from datetime import datetime, timedelta, timezone
from http.client import HTTPException
import json
import math
import threading
import time
from urllib.parse import urlencode
import urllib.request


CONDITIONS = {
    0: 'Clear', 1: 'Clear', 2: 'Cloudy', 3: 'Overcast',
    45: 'Fog', 48: 'Fog', 51: 'Drizzle', 53: 'Drizzle', 55: 'Drizzle',
    56: 'Ice drizzle', 57: 'Ice drizzle', 61: 'Rain', 63: 'Rain', 65: 'Rain',
    66: 'Ice rain', 67: 'Ice rain', 71: 'Snow', 73: 'Snow', 75: 'Snow',
    77: 'Snow', 80: 'Showers', 81: 'Showers', 82: 'Showers',
    85: 'Snow showers', 86: 'Snow showers', 95: 'Storm', 96: 'Hailstorm', 99: 'Hailstorm',
}


def temperature(value):
    if (not isinstance(value, (int, float)) or isinstance(value, bool)
            or not math.isfinite(value) or not -100 <= value <= 100):
        raise ValueError('invalid temperature')
    return float(value)


def optional_metric(current, units, key, unit, lower, upper):
    """A missing/invalid extra must not discard otherwise usable core weather."""
    value = current.get(key)
    if (units.get(key) != unit or not isinstance(value, (int, float))
            or isinstance(value, bool) or not lower <= value <= upper
            or not math.isfinite(value)):
        return None
    return float(value)


class OpenMeteoProvider:
    name = 'open-meteo'

    def lookup(self, latitude, longitude):
        query = urlencode({'latitude': latitude, 'longitude': longitude,
                           'current': 'temperature_2m,weather_code,relative_humidity_2m,'
                                      'apparent_temperature,wind_speed_10m',
                           'daily': 'temperature_2m_max,temperature_2m_min',
                           'temperature_unit': 'celsius', 'wind_speed_unit': 'ms',
                           'timezone': 'auto', 'forecast_days': 1})
        request = urllib.request.Request('https://api.open-meteo.com/v1/forecast?' + query,
                    headers={'Accept': 'application/json', 'User-Agent': 'AIWatch/1.0'})
        with urllib.request.urlopen(request, timeout=5) as response:
            raw = response.read(16385)
        if len(raw) > 16384:
            raise ValueError('oversized weather response')
        payload = json.loads(raw)
        if not isinstance(payload, dict):
            raise ValueError('invalid weather response')
        current, daily = payload.get('current'), payload.get('daily')
        if not isinstance(current, dict) or not isinstance(daily, dict):
            raise ValueError('missing weather data')
        units, daily_units = payload.get('current_units'), payload.get('daily_units')
        if (not isinstance(units, dict) or not isinstance(daily_units, dict)
                or units.get('temperature_2m') != '\u00b0C'
                or any(daily_units.get(k) != '\u00b0C'
                       for k in ('temperature_2m_max', 'temperature_2m_min'))):
            raise ValueError('unexpected temperature units')
        code = current.get('weather_code')
        if type(code) is not int or code not in CONDITIONS:
            raise ValueError('unknown weather code')
        observed, zone = current.get('time'), payload.get('timezone')
        if not isinstance(observed, str) or len(observed) != 16:
            raise ValueError('invalid weather time')
        datetime.strptime(observed, '%Y-%m-%dT%H:%M')
        offset = payload.get('utc_offset_seconds')
        if type(offset) is not int or not -64800 <= offset <= 64800:
            raise ValueError('invalid UTC offset')
        if (not isinstance(zone, str) or not zone or len(zone.encode()) > 63
                or any(ord(c) < 32 for c in zone)):
            raise ValueError('invalid timezone')
        for key in ('time', 'temperature_2m_max', 'temperature_2m_min'):
            if not isinstance(daily.get(key), list) or len(daily[key]) != 1:
                raise ValueError('missing daily weather')
        day = daily['time'][0]
        if day != observed[:10]:
            raise ValueError('daily/current date mismatch')
        low, high = temperature(daily['temperature_2m_min'][0]), temperature(daily['temperature_2m_max'][0])
        if low > high:
            raise ValueError('invalid daily range')
        humidity = optional_metric(current, units, 'relative_humidity_2m', '%', 0, 100)
        feels_like = optional_metric(current, units, 'apparent_temperature', '\u00b0C', -150, 100)
        wind = optional_metric(current, units, 'wind_speed_10m', 'm/s', 0, 150)
        return {'temperature_c': temperature(current.get('temperature_2m')),
                'humidity_pct': humidity, 'has_humidity': humidity is not None,
                'feels_like_c': feels_like, 'has_feels_like': feels_like is not None,
                'wind_speed_ms': wind, 'has_wind': wind is not None,
                'low_c': low, 'high_c': high, 'weather_code': code, 'condition': CONDITIONS[code],
                'observed_at': observed, 'forecast_date': day, 'timezone': zone,
                'utc_offset_seconds': offset}


@dataclass
class Entry:
    data: dict = field(default_factory=dict)
    expires: float = 0
    retry_at: float = 0
    inflight: bool = False
    error: str = ''


class WeatherService:
    def __init__(self, location, *, provider=None, ttl=900, retry=60, capacity=64,
                 workers=4, clock=time.monotonic):
        self.location = location
        self.provider = provider or OpenMeteoProvider()
        self.ttl, self.retry, self.capacity, self.clock = ttl, retry, capacity, clock
        self.lock = threading.Lock()
        self.slots = threading.BoundedSemaphore(workers)
        self.entries: OrderedDict[tuple, Entry] = OrderedDict()

    def get(self, peer):
        location = self.location.get(peer, include_coordinates=True)
        identity = {k: location.get(k, '') for k in ('city', 'region', 'country_code', 'source')}
        base = {**identity, 'provider': self.provider.name}
        if not location['has_data']:
            return {**base, 'has_data': False, 'refreshing': False,
                    'status': 'locating' if location['status'] == 'locating' else 'failed',
                    'error': 'location_unavailable'}
        latitude, longitude = location.get('latitude'), location.get('longitude')
        if any(not isinstance(v, (int, float)) or isinstance(v, bool) or not math.isfinite(v)
               or abs(v) > limit for v, limit in ((latitude, 90), (longitude, 180))):
            return {**base, 'has_data': False, 'refreshing': False,
                    'status': 'failed', 'error': 'coordinates_unavailable'}
        # Include city identity so a changed city can never inherit another city's weather.
        key = (*identity.values(), latitude, longitude)
        with self.lock:
            now = self.clock()
            entry = self.entries.get(key)
            if entry is None:
                if len(self.entries) >= self.capacity:
                    victim = next((k for k, v in self.entries.items() if not v.inflight), None)
                    if victim is None:
                        return {**base, 'has_data': False, 'refreshing': False,
                                'status': 'failed', 'error': 'busy'}
                    del self.entries[victim]
                entry = self.entries[key] = Entry()
            self.entries.move_to_end(key)
            if now >= entry.expires and now >= entry.retry_at and not entry.inflight:
                if self.slots.acquire(blocking=False):
                    entry.inflight = True
                    entry.error = ''
                    try:
                        threading.Thread(target=self._refresh,
                            args=(entry, latitude, longitude), daemon=True).start()
                    except RuntimeError:
                        entry.inflight = False
                        entry.error = 'busy'
                        entry.retry_at = now + self.retry
                        self.slots.release()
                else:
                    entry.error = 'busy'
                    entry.retry_at = now + self.retry
            has_data = bool(entry.data)
            # Also expire the daily range at midnight in the provider's local timezone.
            old_day = False
            old_current = False
            if has_data:
                local_zone = timezone(timedelta(seconds=entry.data['utc_offset_seconds']))
                local_now = datetime.now(local_zone)
                old_day = local_now.date().isoformat() != entry.data['forecast_date']
                observed = datetime.fromisoformat(entry.data['observed_at']).replace(tzinfo=local_zone)
                age = (local_now - observed).total_seconds()
                old_current = age > 3600 or age < -900
            stale = has_data and (now >= entry.expires or bool(entry.error)
                                  or location['status'] == 'stale' or old_day or old_current)
            return {**base, **entry.data, 'has_data': has_data, 'refreshing': entry.inflight,
                    'status': 'stale' if stale else 'ready' if has_data else
                              'loading' if entry.inflight else 'failed',
                    'error': entry.error}

    def _refresh(self, entry, latitude, longitude):
        try:
            data = self.provider.lookup(latitude, longitude)
            with self.lock:
                entry.data = {**data, 'updated_at': datetime.now(timezone.utc).isoformat(timespec='seconds')}
                entry.expires = self.clock() + self.ttl
                entry.retry_at = 0
                entry.error = ''
        except (OSError, ValueError, TimeoutError, HTTPException):
            with self.lock:
                entry.error = 'weather_unavailable'
                entry.retry_at = self.clock() + self.retry
        finally:
            with self.lock:
                entry.inflight = False
            self.slots.release()
