#!/usr/bin/env python3
"""Tester of the SkyTouch Route Sync interface, version 1. Python 3.8+, no packages.

  python tester.py listen [--port 14000] [--answer loaded|declined] [--cut 400]
        You write a SENDER: this stands in for SkyTouch, is found like it, and says what is wrong with each request and route.
        --cut: breaks the first connection of each transfer after so many bytes; your sender must go on from there.
  python tester.py check 192.168.1.20 [--port 14000] [--https SHA256] [--load]
        You have a SkyTouch (or another receiver): asks it everything the interface promises. The flight plan is not touched:
        the documents it sends are refused on purpose. --load sends a good route at the end (with "ask").

Exit code 0: no fault found.
"""
import argparse
import hashlib
import http.client
import http.server
import json
import os
import re
import socket
import ssl
import sys
import threading
import time
import unicodedata
import uuid

ROOT = '/routesync/v1'
MEDIA_TYPE = 'application/vnd.skytouch.route+json'
MAX_BYTES = 1024 * 1024
SYMBOLS = ['airport', 'vor', 'dme', 'ndb', 'waypoint', 'ifr', 'vfr', 'user']
HERE = os.path.dirname(os.path.abspath(__file__))


# -- the document: the interface's JSON Schema, read with the few keywords it uses ----------------------------------------
def load_schema():
    for path in (os.path.join(HERE, 'skytouch-route.schema.json'),
                 os.path.join(HERE, '..', '..', '..', 'Skytouch', 'docs', 'icd', 'skytouch-route.schema.json')):
        if os.path.exists(path):
            with open(path, encoding='utf-8') as f:
                return json.load(f)
    raise SystemExit('skytouch-route.schema.json is missing: https://skytouch.app/assets/interfaces/skytouch-route.schema.json')


TYPES = {'object': lambda v: isinstance(v, dict), 'array': lambda v: isinstance(v, list), 'string': lambda v: isinstance(v, str),
         'number': lambda v: isinstance(v, (int, float)) and not isinstance(v, bool), 'null': lambda v: v is None}


def show(v):
    """a value in a message"""
    if isinstance(v, list):
        return '[' + ', '.join(show(i) for i in v) + ']'
    return 'an object' if isinstance(v, dict) else json.dumps(v, ensure_ascii=False) if v is None or isinstance(v, (bool, str)) else '%g' % v


def same(a, b):
    return a == b and isinstance(a, bool) == isinstance(b, bool)        # Python: True == 1


def fits(pattern, v):
    # Python has no \p{L}\p{M}\p{N}: every letter, mark and number of another script counts as "a". \Z: "$" allows a line end behind it
    plain = ''.join(c if c < '\x80' or unicodedata.category(c)[0] not in 'LMN' else 'a' for c in v)
    return re.search(re.sub(r'\$$', r'\\Z', pattern.replace(r'\p{L}\p{M}\p{N}', 'A-Za-z0-9')), plain) is not None


def faults(schema, v, root, at=''):
    """what is wrong with v, as a list of texts"""
    if '$ref' in schema:
        found = faults(root['$defs'][schema['$ref'].split('/')[-1]], v, root, at)
        if found:
            return found
    name = at or 'the document'
    types = schema.get('type')
    if types and not any(TYPES[t](v) for t in ([types] if isinstance(types, str) else types)):
        return ['%s: must be %s' % (name, types if isinstance(types, str) else ' or '.join(types))]
    if 'const' in schema and not same(v, schema['const']):
        return ['%s: must be %s' % (name, show(schema['const']))]
    if 'enum' in schema and not any(same(v, o) for o in schema['enum']):
        return ['%s: must be one of %s' % (name, show(schema['enum']))]
    out = []
    if TYPES['number'](v):
        if not (schema.get('minimum', v) <= v <= schema.get('maximum', v)):
            out.append('%s: %g is not in %g..%g' % (name, v, schema.get('minimum'), schema.get('maximum')))
    if isinstance(v, str):
        if len(v) > schema.get('maxLength', len(v)):
            out.append('%s: longer than %d characters' % (name, schema['maxLength']))
        if 'pattern' in schema and not fits(schema['pattern'], v):
            out.append('%s: %s is not allowed here' % (name, show(v if len(v) < 60 else v[:57] + '...')))
    if isinstance(v, list):
        if not (schema.get('minItems', 0) <= len(v) <= schema.get('maxItems', len(v))):
            out.append('%s: %d entries, %s to %s are allowed' % (name, len(v), schema.get('minItems', 0), schema.get('maxItems')))
        for i, item in enumerate(v if 'items' in schema else []):
            out += faults(schema['items'], item, root, '%s[%d]' % (at, i))
    if isinstance(v, dict):
        out += ['%s: "%s" is missing' % (name, k) for k in schema.get('required', []) if k not in v]
        for k, other in schema.get('dependentRequired', {}).items():
            out += ['%s: "%s" without "%s"' % (name, k, o) for o in other if k in v and o not in v]
        for k, sub in schema.get('properties', {}).items():
            if k in v:
                out += faults(sub, v[k], root, (at + '.' if at else '') + k)
    if not out and 'anyOf' in schema:
        each = [faults(s, v, root, at) for s in schema['anyOf']]
        if all(each):
            out.append('%s: needs a name, or lat and lng' % name if isinstance(v, dict) else min(each, key=len)[0])
    return out


def once(pairs):
    seen = {}
    for k, v in pairs:
        if k in seen:
            raise ValueError('the key "%s" comes twice' % k)
        seen[k] = v
    return seen


def refuse_constant(name):
    raise ValueError(name + ' is not JSON')


def document_faults(data, schema):
    try:
        v = json.loads(data.decode('utf-8'), object_pairs_hook=once, parse_constant=refuse_constant, parse_int=float)
        json.dumps(v, ensure_ascii=False).encode('utf-8')       # half a character ("\\ud800")
    except (ValueError, RecursionError) as e:         # also bad UTF-8
        return None, ['not JSON in UTF-8: %s' % e]
    out = faults(schema, v, schema)
    if not out:
        size = sum(len(w['symbol']) for w in v['waypoints'] if (w.get('symbol') or '').startswith('data:'))
        if size > 64000:
            out.append('waypoints: the pictures have %d characters together, 64,000 are allowed' % size)
    return v, out


# -- listen: a stand-in for SkyTouch ----------------------------------------------------------------------------------------
class Transfer:
    def __init__(self, sha, total):
        self.sha, self.total, self.data = sha, total, bytearray()
        self.state, self.errors, self.asked, self.cut_done = 'receiving', [], 0, False


class StandIn(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'
    transfers, lock, schema, options, said = {}, threading.Lock(), None, None, {'faults': 0}

    def log_message(self, *a):
        pass

    def say(self, text, fault=False):
        if fault:
            self.said['faults'] += 1
        print('%s %s%s' % (time.strftime('%H:%M:%S'), 'FAULT  ' if fault else '       ', text), flush=True)

    def answer(self, code, body):
        data = json.dumps(body).encode()
        self.send_response(code)
        self.send_header('Content-Type', 'application/json')
        self.send_header('Content-Length', str(len(data)))
        if self.close_connection:
            self.send_header('Connection', 'close')
        self.end_headers()
        self.wfile.write(data)

    def refuse(self, code, text, body=None):
        self.say('%s %s -> %d: %s' % (self.command, self.path, code, text), True)
        self.close_connection = True        # its body was not read
        self.answer(code, body or {'error': text})
        try:                                # closed at once, the sender would lose the answer
            self.connection.shutdown(socket.SHUT_WR)
            self.connection.settimeout(1)
            for _ in range(1000):
                if not self.connection.recv(16384):
                    break
        except OSError:
            pass

    def status(self, key, t):
        return dict({'transferId': key, 'state': t.state, 'receivedBytes': len(t.data), 'totalBytes': t.total}, **({'errors': t.errors} if t.errors else {}))

    def key(self):
        if self.headers.get('Origin'):
            self.refuse(403, 'web pages may not send (Origin)')
            return None
        host = re.sub(r':\d+$', '', self.headers.get('Host') or '').strip('[]')
        if not re.fullmatch(r'[0-9.]+|[0-9a-fA-F:%]+|[^.]+|.+\.local', host):
            self.refuse(403, 'Host must be the device\'s address, not a name: %s' % host)
            return None
        m = re.fullmatch(ROOT + r'/routes/([A-Za-z0-9_.\-]{1,64})', self.path)
        if not m:
            self.refuse(404, 'no such address; it is %s/routes/{transferId}, the id 1 to 64 of A-Z a-z 0-9 _ . -' % ROOT)
            return None
        return m.group(1)

    def do_GET(self):
        if self.path == ROOT:
            return self.answer(200, {'app': 'Route Sync tester', 'icd': 'skytouch.route', 'versions': [1], 'mediaType': MEDIA_TYPE, 'maxBytes': MAX_BYTES,
                                     'maxWaypoints': 500, 'automaticAllowed': True, 'symbols': SYMBOLS, 'httpsPort': None, 'certificateSha256': None})
        key = self.key()
        if key is None:
            return
        with self.lock:
            t = self.transfers.get(key)
            if t is None:
                return self.answer(404, {'error': 'No such transfer'})
            if t.state == 'waitingForPilot':        # "the pilot" answers after a few questions
                t.asked += 1
                if t.asked > 2:
                    t.state = self.options.answer
                    self.say('%s: %s' % (key, t.state))
            self.answer(200, self.status(key, t))

    def do_DELETE(self):
        key = self.key()
        if key is None:
            return
        with self.lock:
            t = self.transfers.get(key)
            if t is None:
                return self.answer(404, {'error': 'No such transfer'})
            if t.state not in ('loaded', 'declined', 'failed'):
                t.state = 'cancelled'
            self.say('%s: taken back' % key)
            self.answer(200, self.status(key, t))

    def do_POST(self):
        self.refuse(405, 'a route is sent with PUT')

    do_PATCH = do_HEAD = do_OPTIONS = do_POST

    def do_PUT(self):
        key = self.key()
        if key is None:
            return
        if self.headers.get('Transfer-Encoding') or not (self.headers.get('Content-Length') or '').isdigit():
            return self.refuse(411, 'Content-Length is missing (chunked bodies are not supported)')
        if (self.headers.get('Content-Type') or '').split(';')[0].strip().lower() != MEDIA_TYPE:
            return self.refuse(415, 'Content-Type must be ' + MEDIA_TYPE)
        sha = (self.headers.get('SkyTouch-SHA256') or '').lower()
        if not re.fullmatch('[0-9a-f]{64}', sha):
            return self.refuse(400, 'SkyTouch-SHA256 must be the SHA-256 of the whole document, 64 hexadecimal digits')
        length = int(self.headers['Content-Length'])
        start, total = 0, length
        if self.headers.get('Content-Range'):
            m = re.fullmatch(r'bytes (\d+)-(\d+)/(\d+)', self.headers['Content-Range'].strip())
            if not m or int(m.group(2)) - int(m.group(1)) + 1 != length or int(m.group(2)) >= int(m.group(3)):
                return self.refuse(400, 'Content-Range does not fit Content-Length: bytes first-last/total')
            start, total = int(m.group(1)), int(m.group(3))
        if total > MAX_BYTES:
            return self.refuse(413, 'larger than %d bytes' % MAX_BYTES)
        with self.lock:
            t = self.transfers.get(key)
            if t is None:
                if start > 0:
                    return self.refuse(409, 'an unknown transfer begins at byte 0', {'transferId': key, 'state': 'receiving', 'receivedBytes': 0, 'totalBytes': total})
                t = self.transfers[key] = Transfer(sha, total)
                self.say('%s: a new transfer, %d bytes' % (key, total))
            elif (t.sha, t.total) != (sha, total):
                return self.refuse(409, 'this transfer id was used for another document: take a new one')
            elif start > len(t.data):
                return self.refuse(409, 'a gap: go on at byte %d' % len(t.data), self.status(key, t))
            elif start > 0:
                self.say('%s: goes on at byte %d' % (key, start))
        at, end = start, start + length
        while at < end:
            limit = min(end - at, 4096)
            if self.options.cut and not t.cut_done:
                limit = min(limit, self.options.cut - at)
                if limit <= 0:
                    t.cut_done = True
                    self.say('%s: connection broken on purpose at byte %d' % (key, at))
                    self.connection.shutdown(socket.SHUT_RDWR)
                    self.close_connection = True
                    return
            try:
                piece = self.rfile.read1(limit)
            except OSError:
                piece = b''
            if not piece:
                self.close_connection = True
                return self.say('%s: the connection broke at byte %d of %d' % (key, at, total))
            with self.lock:
                have = len(t.data)
                if at + len(piece) > have:
                    t.data += piece[have - at:]
            at += len(piece)
        with self.lock:
            if (t.state == 'receiving') and (len(t.data) == total):
                self.whole(key, t)
            self.answer(422 if t.state == 'failed' else 200, self.status(key, t))

    def whole(self, key, t):
        if hashlib.sha256(t.data).hexdigest() != t.sha:
            t.state, t.errors = 'failed', ['The SHA-256 is another one']
            return self.say('%s: the bytes do not have the SHA-256 of the header' % key, True)
        v, t.errors = document_faults(bytes(t.data), self.schema)
        if t.errors:
            t.state = 'failed'
            for e in t.errors:
                self.say('%s: %s' % (key, e), True)
            return
        t.state = 'waitingForPilot' if v.get('overwrite') != 'automatic' else self.options.answer
        self.say('%s: a good route from %s, %d points, overwrite %s' % (key, v['sender']['name'], len(v['waypoints']), v.get('overwrite') or 'ask'))
        for i, w in enumerate(v['waypoints']):
            alt = 'cruise altitude' if w['altFt'] is None else '%g ft' % w['altFt']
            place = ' at %.5f %.5f' % (w['lat'], w['lng']) if w.get('lat') is not None else ''
            symbol = {None: 'no symbol', '': 'symbol by its kind'}.get(w.get('symbol'), 'symbol ' + str(w.get('symbol'))[:22])
            print('                 %3d %s%s, %s%s, %s' % (i + 1, w.get('name') or '(no name)', place, alt, ', %g kt' % w['speedKt'] if w.get('speedKt') else '', symbol))
            if w.get('name') and w.get('lat') is None:
                print('                     (a hint: names repeat across the world, send lat and lng too)')


class Server(http.server.ThreadingHTTPServer):
    daemon_threads = True
    allow_reuse_address = sys.platform != 'win32'       # Windows: it would share the port with a running SkyTouch


def announce(port, stop):
    text = json.dumps({'App': 'Skytouch', 'RouteSync': {'icd': 'skytouch.route', 'versions': [1], 'path': ROOT, 'http': port, 'https': None}}).encode()
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
        while not stop.is_set():
            for to in ('255.255.255.255', '127.0.0.1'):
                try:
                    s.sendto(text, (to, 63093))
                except OSError:
                    pass
            stop.wait(5)


def listen(a):
    StandIn.schema, StandIn.options = load_schema(), a
    try:
        server = Server(('', a.port), StandIn)
    except OSError as e:
        raise SystemExit('TCP port %d is taken (a SkyTouch on this computer?): %s' % (a.port, e))
    stop = threading.Event()
    threading.Thread(target=announce, args=(a.port, stop), daemon=True).start()
    if a.seconds:
        threading.Timer(a.seconds, server.shutdown).start()
    print('Listening on port %d, announced on UDP 63093. Ctrl+C ends it.' % a.port, flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    stop.set()
    good = sum(t.state in ('loaded', 'declined', 'waitingForPilot') for t in StandIn.transfers.values())
    print('%d transfers, %d good routes, %d faults' % (len(StandIn.transfers), good, StandIn.said['faults']))
    return 1 if StandIn.said['faults'] else 0


# -- check: questions to a receiver -------------------------------------------------------------------------------------------
class Checker:
    def __init__(self, a):
        self.a, self.ok, self.bad = a, 0, 0

    def result(self, what, good, got=''):
        if good:
            self.ok += 1
        else:
            self.bad += 1
        print(('  ok     ' if good else '  FAULT  ') + what + ('' if good else '   (got %s)' % (got,)), flush=True)

    def connect(self):
        if not self.a.https:
            return http.client.HTTPConnection(self.a.host, self.a.port or 14000, timeout=15)
        c = http.client.HTTPSConnection(self.a.host, self.a.port or 14443, timeout=15)
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
        context.check_hostname = False
        context.verify_mode = ssl.CERT_NONE         # compared below instead
        raw = socket.create_connection((self.a.host, self.a.port or 14443), 15)
        c.sock = context.wrap_socket(raw)
        if hashlib.sha256(c.sock.getpeercert(True)).hexdigest() != self.a.https.lower().replace(':', ''):
            raise SystemExit('The certificate has another SHA-256: nothing sent')
        return c

    def ask(self, method, path, body=None, headers=None):
        c = self.connect()
        try:
            c.request(method, path, body, headers or {})
            r = c.getresponse()
            data = r.read()
            try:
                said = json.loads(data)
            except ValueError:
                said = None
            return r.status, said if isinstance(said, dict) else {}
        except (ConnectionError, http.client.HTTPException) as e:
            return type(e).__name__, {}
        finally:
            c.close()

    def put(self, key, doc, first=0, last=None, **change):
        last = len(doc) - 1 if last is None else last
        h = {'Content-Type': MEDIA_TYPE, 'SkyTouch-SHA256': hashlib.sha256(doc).hexdigest()}
        if (first, last) != (0, len(doc) - 1):
            h['Content-Range'] = 'bytes %d-%d/%d' % (first, last, len(doc))
        for k, v in change.items():
            name = k.replace('_', '-')
            h.pop(name, None)
            if v is not None:
                h[name] = v
        return self.ask('PUT', '%s/routes/%s' % (ROOT, key), doc[first:last + 1], h)

    def refused(self, answer):
        return answer[0] == 422 and answer[1].get('state') == 'failed' and bool(answer[1].get('errors') or answer[1].get('text'))

    def run(self):
        new = lambda: 'test-' + uuid.uuid4().hex[:16]
        good = {'icd': 'skytouch.route', 'version': 1, 'sender': {'name': 'Route Sync tester'}, 'overwrite': 'ask',
                'waypoints': [{'name': 'LLHA', 'lat': 32.809, 'lng': 35.043, 'altFt': None, 'symbol': ''},
                              {'name': 'TEST 1', 'lat': 32.4, 'lng': 34.8, 'altFt': 2500, 'speedKt': 100},
                              {'name': 'LLBG', 'lat': 32.011, 'lng': 34.887, 'altFt': None, 'symbol': ''}]}

        def doc(change=None, waypoint=None):
            d = json.loads(json.dumps(good))
            d.update(change or {})
            if waypoint is not None:
                d['waypoints'][1] = waypoint
            return json.dumps(d).encode()
        # refused by its content (no altFt), so it can go all the way without touching the flight plan
        harmless = doc(waypoint={'name': 'NO ALTITUDE', 'lat': 32.4, 'lng': 34.8}) + b' ' * 3000

        try:
            self.connect().connect() if not self.a.https else self.connect().close()
        except OSError as e:
            raise SystemExit('No connection to %s: %s' % (self.a.host, e))
        print('What it is')
        s, r = self.ask('GET', ROOT)
        self.result('GET %s: skytouch.route, version 1' % ROOT, s == 200 and r.get('icd') == 'skytouch.route' and 1 in r.get('versions', []), (s, r))
        self.result('it says its limits and symbols', isinstance(r.get('maxBytes'), int) and isinstance(r.get('maxWaypoints'), int) and set(SYMBOLS) <= set(r.get('symbols', [])), r)

        print('Transport')
        s, r = self.ask('GET', '%s/routes/%s' % (ROOT, new()))
        self.result('an unknown transfer: 404', s == 404, s)
        a = self.put(new(), harmless)
        self.result('a whole document arrives and is judged', self.refused(a), a)
        key = new()
        a = self.put(key, harmless, 0, 399)
        self.result('a piece: 200, receiving, receivedBytes 400', a[0] == 200 and a[1].get('state') == 'receiving' and a[1].get('receivedBytes') == 400, a)
        a = self.put(key, harmless, 900, 999)
        self.result('a gap: 409, receivedBytes 400', a[0] == 409 and a[1].get('receivedBytes') == 400, a)
        a = self.put(key, harmless, 300, 1199)
        self.result('bytes sent again are ignored', a[0] == 200 and a[1].get('receivedBytes') == 1200, a)
        a = self.put(key, harmless, 1200)
        self.result('the rest: put together right', self.refused(a) and a[1].get('receivedBytes') == len(harmless), a)
        a = self.put(key, harmless)
        self.result('sent again when finished: only its status', a[1].get('state') == 'failed', a)
        a = self.put(key, doc())
        self.result('another document with the same id: 409', a[0] == 409 and 'receivedBytes' not in a[1], a)
        a = self.put(new(), harmless, 500)
        self.result('the end of an unknown transfer: 409, receivedBytes 0', a[0] == 409 and a[1].get('receivedBytes') == 0, a)
        for cut in (1, 777, len(harmless) - 1):
            self.broken(new(), harmless, cut)
        a = self.put(new(), harmless, SkyTouch_SHA256='0' * 64)
        self.result('a damaged document (another SHA-256): 422', self.refused(a), a)
        key = new()
        self.put(key, harmless, 0, 99)
        s, r = self.ask('DELETE', '%s/routes/%s' % (ROOT, key))
        self.result('DELETE: cancelled', s == 200 and r.get('state') == 'cancelled', (s, r))

        print('Requests it must refuse')
        self.result('a web page (Origin): 403', self.put(new(), harmless, Origin='https://example.com')[0] == 403)
        self.result('an internet name (Host): 403', self.put(new(), harmless, Host='example.com')[0] == 403)
        self.result('no SkyTouch-SHA256: 400', self.put(new(), harmless, SkyTouch_SHA256=None)[0] == 400)
        self.result('another Content-Type: 415', self.put(new(), harmless, Content_Type='application/json')[0] == 415)
        self.result('POST: 405', self.ask('POST', '%s/routes/%s' % (ROOT, new()), b'{}', {'Content-Type': MEDIA_TYPE})[0] == 405)

        print('Documents it must refuse')
        w = good['waypoints'][1]
        for what, d in [
                ('not JSON', b'{"icd":'), ('another icd', doc({'icd': 'other'})), ('version 2', doc({'version': 2})), ('no sender', doc({'sender': {}})),
                ('one waypoint', doc({'waypoints': good['waypoints'][:1]})), ('501 waypoints', doc({'waypoints': [w] * 501})),
                ('overwrite "yes"', doc({'overwrite': 'yes'})), ('a local departure time', doc({'departureTime': '2026-12-30T08:15'})),
                ('no altitude', doc(waypoint={'name': 'A', 'lat': 32, 'lng': 34})), ('neither name nor position', doc(waypoint={'altFt': 1000})),
                ('lat without lng', doc(waypoint={'name': 'A', 'lat': 32, 'altFt': 1000})), ('lat 91', doc(waypoint=dict(w, lat=91))),
                ('speed 5 kt', doc(waypoint=dict(w, speedKt=5))), ('an unknown symbol', doc(waypoint=dict(w, symbol='tank'))),
                ('a picture from the web', doc(waypoint=dict(w, symbol='https://example.com/a.png'))), ('markup in a name', doc(waypoint=dict(w, name='<b>A</b>')))]:
            a = self.put(new(), d)
            self.result(what, self.refused(a), a)

        if self.a.load:
            print('A good route ("ask"): answer in SkyTouch, 60 seconds')
            key = new()
            s, r = self.put(key, doc())
            end = time.monotonic() + 60
            while r.get('state') in ('checking', 'waitingForPilot') and time.monotonic() < end:
                time.sleep(1)
                s, r = self.ask('GET', '%s/routes/%s' % (ROOT, key))
            self.result('the route is loaded or declined', r.get('state') in ('loaded', 'declined'), r)
            print('         state: %s %s' % (r.get('state'), r.get('warnings') or ''))
        print('%d ok, %d faults' % (self.ok, self.bad))
        return 1 if self.bad else 0

    def broken(self, key, doc, cut):
        c = self.connect()
        c.putrequest('PUT', '%s/routes/%s' % (ROOT, key))
        for k, v in {'Content-Type': MEDIA_TYPE, 'SkyTouch-SHA256': hashlib.sha256(doc).hexdigest(), 'Content-Length': str(len(doc))}.items():
            c.putheader(k, v)
        c.endheaders()
        c.send(doc[:cut])
        time.sleep(0.2)
        c.close()
        time.sleep(0.2)
        s, r = self.ask('GET', '%s/routes/%s' % (ROOT, key))
        a = self.put(key, doc, cut)
        self.result('broken at byte %d: kept, and the rest completes it' % cut, s == 200 and r.get('receivedBytes') == cut and self.refused(a), (s, r, a))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest='what', required=True)
    q = sub.add_parser('listen')
    q.add_argument('--port', type=int, default=14000)
    q.add_argument('--answer', choices=['loaded', 'declined'], default='loaded')
    q.add_argument('--cut', type=int, default=0)
    q.add_argument('--seconds', type=float, default=0, help='ends by itself')
    q = sub.add_parser('check')
    q.add_argument('host')
    q.add_argument('--port', type=int)
    q.add_argument('--https', metavar='SHA256')
    q.add_argument('--load', action='store_true')
    a = p.parse_args()
    sys.stdout.reconfigure(encoding='utf-8')            # names of every script, also into a file
    return listen(a) if a.what == 'listen' else Checker(a).run()


if __name__ == '__main__':
    sys.exit(main())
