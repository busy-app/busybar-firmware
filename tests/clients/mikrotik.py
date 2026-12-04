"""MikroTik Wi-Fi operations over RouterOS REST.

Ported from flipperone-system-testing at 99c07f3.
"""

from collections.abc import Iterator, Mapping
from contextlib import contextmanager
from dataclasses import dataclass
from ssl import SSLContext
from time import sleep
from uuid import uuid4

import httpx

from clients.mikrotik_lease import RouterLease, RouterLeaseError


WIFI_MENU = '/interface/wifi'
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
    """Manage Wi-Fi access points and provide REST transport for router workflows."""

    def __init__(self, url: str, *, username: str, password: str, timeout: float = 10,
                 verify: bool | SSLContext = True, transport: httpx.BaseTransport | None = None):
        self._url = httpx.URL(url)
        if (
            self._url.scheme != 'https'
            or not self._url.host
            or self._url.path.rstrip('/') not in ('', '/rest')
            or self._url.userinfo or self._url.query or self._url.fragment
        ):
            raise ValueError('Use an HTTPS router URL with an optional /rest suffix')
        self._client = httpx.Client(
            auth=(username, password), timeout=timeout, verify=verify, transport=transport,
            trust_env=False,
        )
        self._lease = None

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()

    def close(self) -> None:
        self._client.close()

    @contextmanager
    def leased(self) -> Iterator[None]:
        if self._lease is not None:
            raise RuntimeError('MikroTik client already holds a Wi-Fi lease')
        lease = RouterLease(self._request)
        with lease.hold():
            self._lease = lease
            try:
                yield
            finally:
                self._lease = None

    def resource_owner(self) -> str:
        prefix = self._lease.owner_prefix if self._lease else 'busybar-firmware/rest/'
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
            except (RouterLeaseError, httpx.HTTPError) as cleanup_error:
                error.add_note(f'Cleanup of {owner} failed: {type(cleanup_error).__name__}')
            raise
        else:
            self._remove_owned_with_retry(menu, owner)

    def _remove_owned_with_retry(self, menu: str, owner: str, attempts: int = 3) -> None:
        # Search by ownership even if a write completed without a reply.
        for attempt in range(1, attempts + 1):
            try:
                return self.remove_owned(menu, owner)
            except (RouterLeaseError, httpx.HTTPError):
                if attempt == attempts:
                    raise
                sleep(attempt)

    def remove_owned(self, menu: str, owner: str) -> None:
        records = self.get(menu, params={'comment': owner, '.proplist': '.id,comment'})
        for record in records:
            if record.get('comment') == owner:
                self.delete(f"{menu}/{record['.id']}")

    def get(self, path: str, *, params: Mapping[str, str] | None = None) -> dict | list:
        return self._request('GET', path, params=params)

    def create(self, path: str, fields: Mapping[str, object]) -> dict:
        if self._lease is not None:
            self._lease.check()
            settings = dict(fields)
            owner = settings.pop('comment', self.resource_owner())
            if not owner.startswith(self._lease.owner_prefix):
                raise RouterLeaseError('MikroTik resource does not belong to this Wi-Fi lease')
            reply = self._lease.call('create', menu=path, fields=settings,
                                     resource=owner.removeprefix(self._lease.owner_prefix))
            return {'.id': reply['id']}
        return self._request('PUT', path, fields=fields)

    def update(self, path: str, fields: Mapping[str, object]) -> dict:
        if self._lease is not None:
            self._lease.check()
            menu, ident = path.rsplit('/', 1)
            return self._lease.call('update', menu=menu, id=ident, fields=dict(fields))
        return self._request('PATCH', path, fields=fields)

    def delete(self, path: str) -> None:
        if self._lease is not None:
            self._lease.check()
            menu, ident = path.rsplit('/', 1)
            self._lease.call('delete', menu=menu, id=ident)
            return
        self._request('DELETE', path)

    def command(self, path: str, fields: Mapping[str, object], *, timeout: float = 10) -> dict | list:
        if self._lease is not None:
            self._lease.check()
        return self._request('POST', path, fields=fields, timeout=timeout)

    def _request(self, method, path, *, params=None, fields=None, **options):
        url = self._url.copy_with(path='/rest/' + path.strip('/'))
        response = self._client.request(
            method, url, params=params, json=dict(fields) if fields is not None else None, **options,
        )
        response.raise_for_status()
        return response.json() if response.content else None
