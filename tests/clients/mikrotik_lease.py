"""Lease controller protocol and heartbeat for a RouterOS test session."""
from contextlib import contextmanager, suppress
import json
from threading import Event, Thread
import time
from uuid import uuid4

import httpx

OWNER_PREFIX = 'lab-wifi/lease/'
REQUEST_MENU = '/system/script'
REQUEST_TIMEOUT = 8
LEASE_TTL = 90
HEARTBEAT_SECONDS = 20


class RouterLeaseError(RuntimeError):
    pass


class RouterLease:
    def __init__(self, request):
        self.request = request
        self.token = uuid4().hex
        self.owner_prefix = OWNER_PREFIX + self.token + '/'
        self.deadline = 0

    def call(self, operation, **fields):
        deadline = time.monotonic() + REQUEST_TIMEOUT
        message = self.request('PUT', REQUEST_MENU, timeout=2, fields={
            'name': 'fo-wifi-request-' + uuid4().hex,
            'comment': 'pending/',
            'policy': 'read',
            'source': json.dumps({'operation': operation, 'lease': self.token, **fields}),
        })
        path = REQUEST_MENU + '/' + message['.id']
        while time.monotonic() < deadline:
            row = self.request('GET', path, params={'.proplist': 'comment'}, timeout=2)
            status = row['comment']
            if status.startswith('done/'):
                reply = json.loads(status.split('/', 2)[2])
                with suppress(httpx.HTTPError):
                    self.request('DELETE', path, timeout=2)
                if not reply['ok']:
                    raise RouterLeaseError('MikroTik ' + operation + ': ' + reply['error'])
                return reply
            time.sleep(0.1)
        raise RouterLeaseError('MikroTik Wi-Fi lease watchdog did not answer ' + operation)

    def check(self):
        if time.monotonic() + REQUEST_TIMEOUT >= self.deadline:
            raise RouterLeaseError('MikroTik Wi-Fi lease renewal is no longer confirmed')

    def _extend(self, operation):
        started = time.monotonic()
        self.call(operation, ttl=LEASE_TTL)
        self.deadline = started + LEASE_TTL

    def _heartbeat(self, stopped):
        delay = HEARTBEAT_SECONDS
        while not stopped.wait(delay):
            try:
                self.check()
                self._extend('renew')
            except (RouterLeaseError, httpx.HTTPError):
                if time.monotonic() + REQUEST_TIMEOUT >= self.deadline:
                    return
                delay = 2
            else:
                delay = HEARTBEAT_SECONDS

    @contextmanager
    def hold(self):
        self._extend('acquire')
        stopped = Event()
        heartbeat = Thread(target=self._heartbeat, args=(stopped,), daemon=True)
        heartbeat.start()
        try:
            yield
        finally:
            stopped.set()
            heartbeat.join()
            self.call('release')
