#!/usr/bin/env python3
"""Sample: sends a route to SkyTouch (SkyTouch Route Sync, version 1: https://skytouch.app/external-interfaces#route).
Python 3.8+, no packages.

  python sample.py find                                       the SkyTouch devices in this network
  python sample.py send samples/route.json [--host 192.168.1.20] [--port 14000] [--https SHA256] [--automatic | --ask]
                   [--break-at BYTES]                         breaks the connection there and goes on (to try it)

Without --host the device is found by its announcement.
"""
import argparse
import hashlib
import http.client
import json
import socket
import ssl
import sys
import time
import uuid

ANNOUNCEMENT_PORT = 63093
MEDIA_TYPE = 'application/vnd.skytouch.route+json'
PIECE = 16 * 1024


# -- finding SkyTouch ---------------------------------------------------------------------------------------------------
def find(seconds=6.0, first_only=True):
    """[(address, announcement)]: SkyTouch says where it is every 5 seconds"""
    found = {}
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        s.bind(('', ANNOUNCEMENT_PORT))
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            s.settimeout(max(0.05, end - time.monotonic()))
            try:
                data, address = s.recvfrom(4096)
                said = json.loads(data)
            except (socket.timeout, ValueError):
                continue
            if isinstance(said, dict) and said.get('App') == 'Skytouch':
                found[address[0], data] = said          # two on one computer: their ports differ
                if first_only:
                    break
    return [(address, said) for (address, _), said in found.items()]


# -- a route ------------------------------------------------------------------------------------------------------------
class Connection:
    """One HTTP(S) connection. HTTPS: the device's certificate is its own, known by its SHA-256 (Settings / General)"""

    def __init__(self, host, port, sha256=None):
        self.c = http.client.HTTPConnection(host, port, timeout=15)
        self.c.connect()
        if sha256 is not None:
            context = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
            context.check_hostname = False
            context.verify_mode = ssl.CERT_NONE         # checked here instead of by an authority:
            self.c.sock = context.wrap_socket(self.c.sock)
            if hashlib.sha256(self.c.sock.getpeercert(True)).hexdigest() != sha256.lower().replace(':', ''):
                self.c.close()
                raise SystemExit('Not the SkyTouch this SHA-256 belongs to: nothing sent')

    def ask(self, method, path, body=None, headers=None):
        self.c.request(method, path, body, headers or {})
        answer = self.c.getresponse()
        return answer.status, json.loads(answer.read())


def send_route(document, host, port, sha256=None, break_at=None, root='/routesync/v1'):
    """Sends it, going on after broken connections; returns the final status"""
    transfer = str(uuid.uuid4())        # a new route = a new id; the same id again = going on with this one
    path = root + '/routes/' + transfer
    headers = {'Content-Type': MEDIA_TYPE, 'SkyTouch-SHA256': hashlib.sha256(document).hexdigest()}
    total, start, tries = len(document), 0, 0
    while True:
        try:
            c = Connection(host, port, sha256)
            if tries > 0:       # how much came through?
                status, said = c.ask('GET', path)
                start = said.get('receivedBytes', 0) if status == 200 else 0
                print('  going on at byte', start, 'of', total)
            if start < total:
                c.c.putrequest('PUT', path)
                for name, value in headers.items():
                    c.c.putheader(name, value)
                if start > 0:
                    c.c.putheader('Content-Range', 'bytes %d-%d/%d' % (start, total - 1, total))
                c.c.putheader('Content-Length', str(total - start))
                c.c.endheaders()
                for at in range(start, total, PIECE):
                    piece = document[at:at + PIECE]
                    if break_at is not None and at + len(piece) > break_at:
                        c.c.send(document[at:break_at])
                        time.sleep(0.2)
                        c.c.close()
                        break_at = None
                        raise ConnectionError('broken on purpose')
                    c.c.send(piece)
                answer = c.c.getresponse()
                status, said = answer.status, json.loads(answer.read())
                if status == 409 and 'receivedBytes' in said:
                    raise ConnectionError('SkyTouch has another part of it')
                if status not in (200, 422):
                    raise SystemExit('Refused, HTTP %d: %s' % (status, said.get('error')))
            break
        except (OSError, http.client.HTTPException) as e:
            tries += 1
            if tries > 8:
                raise SystemExit('No connection to SkyTouch: %s' % e)
            print('  connection broken (%s), again' % e)
            time.sleep(min(5, 0.5 * tries))
    # what became of it: the pilot may be asked
    last, lost = None, 0
    while said['state'] in ('receiving', 'checking', 'waitingForPilot'):
        if said['state'] != last:
            last = said['state']
            print(' ', last)
        time.sleep(1)
        try:
            status, said = Connection(host, port, sha256).ask('GET', path)
            lost = 0
        except (OSError, http.client.HTTPException) as e:
            lost += 1
            if lost > 30:
                raise SystemExit('No connection to SkyTouch: %s' % e)
            continue
        if status != 200:
            raise SystemExit('SkyTouch does not know the transfer any more')
    return said


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('what', choices=['find', 'send'])
    p.add_argument('file', nargs='?')
    p.add_argument('--host')
    p.add_argument('--port', type=int)
    p.add_argument('--https', metavar='SHA256', help="HTTPS, to the device with this certificate SHA-256")
    p.add_argument('--automatic', action='store_true')
    p.add_argument('--ask', action='store_true')
    p.add_argument('--break-at', type=int)
    a = p.parse_args()
    if a.what == 'find':
        for address, said in find(first_only=False):
            print(address, json.dumps(said))
        return 0
    if a.file is None:
        p.error('a file is needed')
    with open(a.file, encoding='utf-8') as f:
        content = json.load(f)
    said = {}
    if a.host is None:
        devices = [d for d in find(first_only=False) if d[1].get('RouteSync')]
        if not devices:
            raise SystemExit('No SkyTouch that receives routes found in this network: give --host')
        a.host, said = devices[0]
        for address, other in devices[1:]:
            print('Also found:', address, json.dumps(other['RouteSync']))
    if a.automatic or a.ask:
        content['overwrite'] = 'automatic' if a.automatic else 'ask'
    sync = said.get('RouteSync') or {}
    port = a.port or (sync.get('https') or 14443 if a.https else sync.get('http') or 14000)
    print('To %s, port %d' % (a.host, port))
    result = send_route(json.dumps(content).encode(), a.host, port, a.https, a.break_at, sync.get('path', '/routesync/v1'))
    print(json.dumps(result, indent=2))
    return 0 if result['state'] == 'loaded' else 1


if __name__ == '__main__':
    sys.exit(main())
