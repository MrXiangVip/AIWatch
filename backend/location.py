"""Bounded, asynchronous IP-city cache. No network I/O on HTTP handler threads."""
from __future__ import annotations

from collections import OrderedDict
from dataclasses import dataclass, field
from datetime import datetime, timezone
from http.client import HTTPException
import ipaddress
import json
import math
import threading
import time
import urllib.request


class IpWhoIsProvider:
    name = 'ipwho.is'

    def lookup(self, address: str | None) -> dict:
        # Omit the IP only for explicitly enabled local development egress.
        url = 'https://ipwho.is/' + (address or '')
        request = urllib.request.Request(url, headers={'Accept': 'application/json',
                                                       'User-Agent': 'AIWatch/1.0'})
        with urllib.request.urlopen(request, timeout=5) as response:
            body = response.read(16385)
        if len(body) > 16384:
            raise ValueError('oversized provider response')
        payload = json.loads(body)
        if not isinstance(payload, dict) or payload.get('success') is not True:
            raise ValueError('provider lookup failed')
        result_ip = ipaddress.ip_address(payload.get('ip', ''))
        if not result_ip.is_global or (address and result_ip != ipaddress.ip_address(address)):
            raise ValueError('unexpected provider IP')
        result = {}
        for target, source in (('city', 'city'), ('region', 'region'), ('country_code', 'country_code')):
            value = payload.get(source, '')
            limit = 7 if target == 'country_code' else 63
            if not isinstance(value, str) or len(value.encode('utf-8')) > limit or any(ord(c) < 32 for c in value):
                raise ValueError('invalid location text')
            result[target] = value.strip()
        if not result['city']:
            raise ValueError('no city in provider response')
        for name, limit in (('latitude', 90), ('longitude', 180)):
            value = payload.get(name)
            if (not isinstance(value, (int, float)) or isinstance(value, bool)
                    or not math.isfinite(value) or not -limit <= value <= limit):
                raise ValueError('invalid location coordinates')
            result[name] = value
        return result


@dataclass
class Entry:
    source: str
    data: dict = field(default_factory=dict)
    expires: float = 0
    retry_at: float = 0
    inflight: bool = False
    error: str = ''


class LocationService:
    def __init__(self, *, dev_egress=False, provider=None, ttl=21600, retry=60,
                 capacity=64, workers=4, clock=time.monotonic):
        self.dev_egress = dev_egress
        self.provider = provider or IpWhoIsProvider()
        self.ttl, self.retry, self.capacity = ttl, retry, capacity
        self.clock = clock
        self.lock = threading.Lock()
        self.slots = threading.BoundedSemaphore(workers)
        self.entries: OrderedDict[str, Entry] = OrderedDict()

    def get(self, peer: str, *, include_coordinates=False) -> dict:
        try:
            address = ipaddress.ip_address(peer)
            if isinstance(address, ipaddress.IPv6Address) and address.ipv4_mapped:
                address = address.ipv4_mapped
        except ValueError:
            return self._unavailable('invalid_client')
        if address.is_global:
            key, lookup_ip, source = str(address), str(address), 'client_ip'
        elif self.dev_egress and (address.is_loopback or address.is_private) and not (
                address.is_unspecified or address.is_multicast or address.is_link_local):
            key, lookup_ip, source = 'dev_egress', None, 'dev_public_egress'
        else:
            return self._unavailable('non_public_client')
        with self.lock:
            now = self.clock()
            entry = self.entries.get(key)
            if entry is None:
                if len(self.entries) >= self.capacity:
                    victim = next((k for k, v in self.entries.items() if not v.inflight), None)
                    if victim is None:
                        return self._unavailable('busy')
                    del self.entries[victim]
                entry = self.entries[key] = Entry(source)
            self.entries.move_to_end(key)
            if now >= entry.expires and now >= entry.retry_at and not entry.inflight:
                if self.slots.acquire(blocking=False):
                    entry.inflight = True
                    entry.error = ''
                    try:
                        threading.Thread(target=self._refresh, args=(entry, lookup_ip), daemon=True).start()
                    except RuntimeError:
                        entry.inflight = False
                        entry.error = 'busy'
                        entry.retry_at = now + self.retry
                        self.slots.release()
                else:
                    entry.error = 'busy'
            has_data = bool(entry.data)
            stale = has_data and (now >= entry.expires or bool(entry.error))
            data = entry.data if include_coordinates else {
                k: v for k, v in entry.data.items() if k not in ('latitude', 'longitude')}
            return {**data, 'status': 'stale' if stale else 'ready' if has_data else
                    'locating' if entry.inflight else 'failed',
                    'has_data': has_data, 'stale': stale, 'refreshing': entry.inflight,
                    'source': entry.source, 'provider': self.provider.name,
                    'error': entry.error}

    def _refresh(self, entry: Entry, address: str | None):
        try:
            result = self.provider.lookup(address)
            updated_at = datetime.now(timezone.utc).isoformat(timespec='seconds')
            with self.lock:
                entry.data = {**result, 'updated_at': updated_at}
                entry.expires = self.clock() + self.ttl
                entry.retry_at = 0
                entry.error = ''
        except (OSError, ValueError, TimeoutError, HTTPException):
            with self.lock:
                entry.error = 'lookup_failed'
                entry.retry_at = self.clock() + self.retry
        finally:
            with self.lock:
                entry.inflight = False
            self.slots.release()

    def _unavailable(self, reason: str) -> dict:
        return {'status': 'failed', 'has_data': False, 'stale': False,
                'refreshing': False, 'source': 'client_ip',
                'provider': self.provider.name, 'error': reason}
