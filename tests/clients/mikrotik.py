"""MikroTik Wi-Fi operations over RouterOS REST."""

from collections.abc import Iterator, Mapping
from contextlib import contextmanager, suppress
from dataclasses import dataclass
import json
from ssl import SSLContext
from threading import Event, Thread
from time import monotonic, sleep
from uuid import uuid4

import httpx


WIFI_MENU = '/interface/wifi'
LEASE_OWNER_PREFIX = 'lab-wifi/lease/'
LEASE_REQUEST_MENU = '/system/script'
LEASE_REQUEST_TIMEOUT = 8
LEASE_TTL = 90
HEARTBEAT_SECONDS = 20
SECURITY = {
    'open': ('', 'disabled'), 'wpa2': ('wpa2-psk', 'allowed'), 'wpa3': ('wpa3-psk', 'required'),
    'wpa2-wpa3': ('wpa2-psk,wpa3-psk', 'allowed'), 'owe': ('owe', 'required'),
}


def security_fields(security, passphrase):
    auth, pmf = SECURITY[security]
    return {'security.authentication-types': auth, 'security.management-protection': pmf,
            'security.passphrase': passphrase, 'security.encryption': 'ccmp', 'security.wps': 'disable'}


@dataclass(frozen=True)
class AccessPoint:
    id: str
    bssid: str


class MikroTik:
    """RouterOS REST client for Wi-Fi tests."""

    def __init__(self, url: str, *, username: str, password: str, timeout: float = 10,
                 verify: bool | SSLContext = True, transport: httpx.BaseTransport | None = None):
        url = httpx.URL(url)
        if (
            url.scheme != 'https'
            or not url.host
            or url.path.rstrip('/') not in ('', '/rest')
            or url.userinfo or url.query or url.fragment
        ):
            raise ValueError('Use an HTTPS router URL with an optional /rest suffix')
        self._client = httpx.Client(
            base_url=url.copy_with(path='/rest/'),
            auth=(username, password), timeout=timeout, verify=verify, transport=transport,
            trust_env=False,
        )
        self._lease_id = None
        self._lease_deadline = 0.0

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()

    def close(self) -> None:
        self._client.close()

    @contextmanager
    def leased(self) -> Iterator[None]:
        if self._lease_id is not None:
            raise RuntimeError('MikroTik client already holds a Wi-Fi lease')
        self._lease_id = uuid4().hex
        try:
            self._extend_lease('acquire')
            stopped = Event()
            heartbeat = Thread(target=self._heartbeat, args=(stopped,), daemon=True)
            heartbeat.start()
            try:
                yield
            finally:
                stopped.set()
                heartbeat.join()
                self._lease_request('release')
        finally:
            self._lease_id = None
            self._lease_deadline = 0.0

    def resource_owner(self) -> str:
        prefix = f'{LEASE_OWNER_PREFIX}{self._lease_id}/' if self._lease_id else 'busybar-firmware/rest/'
        return prefix + uuid4().hex

    @contextmanager
    def create_access_point(self, *, name: str, radio: str, bridge: str, ssid: str,
                            passphrase: str, security: str = 'wpa2', hidden: bool = False) -> Iterator[AccessPoint]:
        """Create an AP, confirm its settings, and remove it on scope exit."""
        # Rapid BSSID reuse can leave a new virtual AP inactive on RouterOS.
        bssid = '02:' + uuid4().bytes[:5].hex(':')
        settings = {'configuration.ssid': ssid, 'configuration.hide-ssid': hidden, 'disabled': False}
        with self.temporary_record(WIFI_MENU, {
            'name': name,
            'master-interface': radio,
            'configuration.mode': 'ap',
            'mac-address': bssid,
            'security.ft': False,
            'security.ft-over-ds': False,
            'datapath.bridge': bridge,
            'datapath.client-isolation': True,
            **settings,
            **security_fields(security, passphrase),
        }) as ap_id:
            ap = self._read_access_point(ap_id, settings)
            if ap.bssid != bssid:
                raise RuntimeError('The router did not confirm the assigned Wi-Fi access point BSSID')
            yield ap

    def configure_access_point(self, ap_id: str, *, ssid: str | None = None, name: str | None = None,
                               passphrase: str | None = None, hidden: bool | None = None) -> AccessPoint:
        """Update the supplied settings together and confirm the public ones."""
        settings = {'configuration.ssid': ssid, 'name': name, 'configuration.hide-ssid': hidden}
        expected = {field: value for field, value in settings.items() if value is not None}
        updates = expected.copy()
        if passphrase is not None:
            updates['security.passphrase'] = passphrase
        if updates:
            self.update(f'{WIFI_MENU}/{ap_id}', updates)
        return self._read_access_point(ap_id, expected)

    def disable_access_point(self, ap_id: str) -> None:
        self.update(f'{WIFI_MENU}/{ap_id}', {'disabled': True})

    def enable_access_point(self, ap_id: str) -> AccessPoint:
        settings = {'disabled': False}
        self.update(f'{WIFI_MENU}/{ap_id}', settings)
        return self._read_access_point(ap_id, settings)

    def _read_access_point(self, ap_id: str, expected: Mapping[str, str | bool]) -> AccessPoint:
        properties = ','.join(('mac-address', *expected))
        observed = self.get(f'{WIFI_MENU}/{ap_id}', params={'.proplist': properties})
        bssid = observed.get('mac-address')
        if not bssid:
            raise RuntimeError('The router did not confirm the Wi-Fi access point BSSID')
        for field, value in expected.items():
            if isinstance(value, bool):
                value = str(value).lower()
            if observed.get(field) != value:
                raise RuntimeError(f'The router did not confirm Wi-Fi access point setting {field}')
        return AccessPoint(ap_id, bssid.lower())

    @contextmanager
    def temporary_record(self, menu: str, fields: Mapping[str, object]) -> Iterator[str]:
        owner = self.resource_owner()
        try:
            record = self.create(menu, {**fields, 'comment': owner})
            yield record['.id']
        except BaseException as error:
            # Keep the original failure visible if cleanup fails as well.
            try:
                self._remove_owned_with_retry(menu, owner)
            except (RuntimeError, httpx.HTTPError) as cleanup_error:
                error.add_note(f'Cleanup of {owner} failed: {type(cleanup_error).__name__}')
            raise
        else:
            self._remove_owned_with_retry(menu, owner)

    def _remove_owned_with_retry(self, menu: str, owner: str, attempts: int = 3) -> None:
        for attempt in range(1, attempts + 1):
            try:
                return self.remove_owned(menu, owner)
            except (RuntimeError, httpx.HTTPError):
                if attempt == attempts:
                    raise
                sleep(attempt)

    def remove_owned(self, menu: str, owner: str) -> None:
        if self._lease_id is not None:
            self._lease_request('remove-owned', menu=menu, resource=self._resource_id(owner))
            return
        records = self.get(menu, params={'comment': owner, '.proplist': '.id,comment'})
        for record in records:
            if record.get('comment') == owner:
                self.delete(f"{menu}/{record['.id']}")

    def _resource_id(self, owner: str) -> str:
        scope, _, resource = owner.rpartition('/')
        if scope != f'{LEASE_OWNER_PREFIX}{self._lease_id}':
            raise RuntimeError('MikroTik resource does not belong to this Wi-Fi lease')
        return resource

    def get(self, path: str, *, params: Mapping[str, str] | None = None) -> dict | list:
        return self._request('GET', path, params=params)

    def create(self, path: str, fields: Mapping[str, object]) -> dict:
        if self._lease_id is None:
            return self._request('PUT', path, fields=fields)
        settings = dict(fields)
        owner = settings.pop('comment', None)
        resource = uuid4().hex if owner is None else self._resource_id(owner)
        reply = self._lease_request('create', menu=path, fields=settings, resource=resource)
        return {'.id': reply['id']}

    def update(self, path: str, fields: Mapping[str, object]) -> dict:
        if self._lease_id is None:
            return self._request('PATCH', path, fields=fields)
        menu, ident = path.rsplit('/', 1)
        return self._lease_request('update', menu=menu, id=ident, fields=dict(fields))

    def delete(self, path: str) -> None:
        if self._lease_id is None:
            self._request('DELETE', path)
        else:
            menu, ident = path.rsplit('/', 1)
            self._lease_request('delete', menu=menu, id=ident)

    def command(self, path: str, fields: Mapping[str, object], *, timeout: float = 10) -> dict | list:
        self._check_lease()
        return self._request('POST', path, fields=fields, timeout=timeout)

    def _lease_request(self, operation, **fields):
        if operation not in ('acquire', 'release'):
            self._check_lease()
        deadline = monotonic() + LEASE_REQUEST_TIMEOUT
        # The watchdog reads commands from script records and replies in their comments.
        message = self._request('PUT', LEASE_REQUEST_MENU, timeout=2, fields={
            'name': 'fo-wifi-request-' + uuid4().hex,
            'comment': 'pending/',
            'policy': 'read',
            'source': json.dumps({'operation': operation, 'lease': self._lease_id, **fields}),
        })
        path = LEASE_REQUEST_MENU + '/' + message['.id']
        while monotonic() < deadline:
            status = self._request('GET', path, params={'.proplist': 'comment'}, timeout=2)['comment']
            if not status.startswith('done/'):
                sleep(0.1)
                continue
            reply = json.loads(status.split('/', 2)[2])
            with suppress(httpx.HTTPError):
                self._request('DELETE', path, timeout=2)
            if not reply['ok']:
                raise RuntimeError(f"MikroTik {operation}: {reply['error']}")
            return reply
        raise RuntimeError('MikroTik Wi-Fi lease watchdog did not answer ' + operation)

    def _check_lease(self):
        if self._lease_id is not None and monotonic() >= self._lease_deadline:
            raise RuntimeError('MikroTik Wi-Fi lease renewal is no longer confirmed')

    def _extend_lease(self, operation):
        started = monotonic()
        self._lease_request(operation, ttl=LEASE_TTL)
        self._lease_deadline = started + LEASE_TTL - LEASE_REQUEST_TIMEOUT

    def _heartbeat(self, stopped):
        delay = HEARTBEAT_SECONDS
        while not stopped.wait(delay):
            try:
                self._extend_lease('renew')
            except (RuntimeError, httpx.HTTPError):
                if monotonic() >= self._lease_deadline:
                    return
                delay = 2
            else:
                delay = HEARTBEAT_SECONDS

    def _request(self, method, path, *, params=None, fields=None, **options):
        url = httpx.URL(path='/' + path.strip('/'))
        response = self._client.request(
            method, url, params=params,
            json=dict(fields) if fields is not None else None, **options,
        )
        response.raise_for_status()
        return response.json() if response.content else None
