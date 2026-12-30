#!/usr/bin/env python3
"""Tester of GDL90 senders: listens in the place of SkyTouch and says what is wrong with what comes. Python 3.8+, no packages.

  python tester.py [--port 4000] [--seconds 30] [--verbose]

SkyTouch on the same computer has port 4000 already: close it, or use another port here and in your sender. The tester announces
itself on UDP 63093 as SkyTouch does. GDL90 has no answers, so a SkyTouch itself is tried with sample.py and looked at.
Exit code 0: messages came and no fault was found.
"""
import argparse
import json
import re
import socket
import struct
import sys
import time
import zlib

import gdl90

KINDS = ('polyline', 'polygon', 'points', 'symbol')
SYMBOLS = ('airport', 'vor', 'dme', 'ndb', 'waypoint', 'ifr', 'vfr', 'user')
LENGTHS = {gdl90.HEARTBEAT: 7, gdl90.OWNSHIP: 28, gdl90.TRAFFIC: 28, gdl90.GEO_ALTITUDE: 5}
NAMES = {gdl90.HEARTBEAT: 'Heartbeat', gdl90.OWNSHIP: 'Ownship Report', gdl90.TRAFFIC: 'Traffic Report', gdl90.GEO_ALTITUDE: 'Geometric Altitude',
         gdl90.DRAWING: 'SkyTouch Drawing', gdl90.FOREFLIGHT: 'ForeFlight'}


def show(v):
    """a value in a message"""
    if isinstance(v, list):
        return '[' + ', '.join(show(i) for i in v) + ']'
    return 'an object' if isinstance(v, dict) else json.dumps(v, ensure_ascii=False) if v is None or isinstance(v, (bool, str)) else '%g' % v


def number(v):
    return isinstance(v, (int, float)) and not isinstance(v, bool)


def refuse_constant(name):
    raise ValueError(name + ' is not JSON')


class Tester:
    def __init__(self, verbose):
        self.verbose, self.faults, self.hints, self.count, self.times = verbose, {}, {}, {}, {}
        self.texts, self.good_texts = {}, 0

    def note(self, into, text):
        if text not in into:
            print('%s  %s' % ('FAULT' if into is self.faults else 'hint ', text), flush=True)
        into[text] = into.get(text, 0) + 1

    def fault(self, text):
        self.note(self.faults, text)

    def hint(self, text):
        self.note(self.hints, text)

    def datagram(self, data, now):
        m, wrong = gdl90.unframe(data)
        if m is None:
            return self.fault(wrong)
        kind = m[0]
        name = NAMES.get(kind, 'id 0x%02X' % kind)
        if kind == gdl90.FOREFLIGHT and len(m) > 1:
            name += {0: ' ID', 1: ' AHRS'}.get(m[1], ' sub id %d' % m[1])
        self.count[name] = self.count.get(name, 0) + 1
        self.times.setdefault(name, []).append(now)
        if kind in LENGTHS and len(m) != LENGTHS[kind]:
            return self.fault('%s: %d bytes, it has %d' % (name, len(m), LENGTHS[kind]))
        if kind in (gdl90.OWNSHIP, gdl90.TRAFFIC):
            self.report(name, gdl90.read_report(m), kind == gdl90.OWNSHIP)
        elif name.endswith('AHRS'):
            self.ahrs(m)
        elif kind == gdl90.DRAWING:
            self.part(m, now)
        elif kind not in NAMES:
            self.hint('%s: SkyTouch does not use it' % name)

    def report(self, name, r, own):
        if self.verbose:
            known = lambda v: '--' if v is None else '%d' % v
            print('       %s %06X %-8s %.5f %.5f %s ft %s kt %03.0f' % (name, r['address'], r['callsign'], r['lat'], r['lng'], known(r['alt_ft']), known(r['speed_kt']), r['track']))
        if abs(r['lat']) > 90:
            self.fault('%s: latitude %.3f' % (name, r['lat']))
        if r['lat'] == 0 and r['lng'] == 0:
            self.fault('%s: position 0 N 0 E: send no report without a position' % name)
        if r['alt_ft'] is None:
            self.hint('%s: the altitude is "not known" (0xFFF): %s' % (name, 'no altitude and no airspace alerts in SkyTouch' if own else 'SkyTouch warns of this aircraft by its distance alone'))
        if r['speed_kt'] is None:
            self.hint('%s: the speed is "not known": SkyTouch takes 0 kt' % name)
        if r['track_kind'] in (0, 2):
            self.hint('%s: the track is not marked as a true track: SkyTouch takes it as one' % name)
        if not own and r['address'] == 0:
            self.fault('%s: address 0: aircraft are told apart by it' % name)

    def ahrs(self, m):
        if len(m) != 12:
            return self.fault('ForeFlight AHRS: %d bytes, it has 12' % len(m))
        r = gdl90.read_ahrs(m)
        if self.verbose:
            print('       AHRS roll %s pitch %s heading %s' % tuple('--' if r[k] is None else '%.1f' % r[k] for k in ('roll', 'pitch', 'heading')))
        for k, limit in (('roll', 180), ('pitch', 90), ('heading', 360)):
            if r[k] is not None and abs(r[k]) > limit:
                self.fault('ForeFlight AHRS: %s %.1f (in tenths of a degree)' % (k, r[k]))
        if r['magnetic']:
            self.hint('ForeFlight AHRS: a magnetic heading: SkyTouch takes it as a true one')

    def part(self, m, now):
        if len(m) < 14:
            return self.fault('Drawing: shorter than its 13 byte head and one byte of text')
        sub, version, number, index, count, crc = struct.unpack('>BBHHHI', m[1:13])
        if (sub, version) != (1, 1):
            return self.fault('Drawing: sub id %d version %d, they are 1 and 1' % (sub, version))
        if not (1 <= count <= 512) or index >= count:
            return self.fault('Drawing: part %d of %d' % (index, count))
        if len(m) - 13 > gdl90.PART:
            return self.fault('Drawing: a part of %d bytes, at most 1024' % (len(m) - 13))
        t = self.texts.get(number)
        if t is None or t['crc'] != crc or t['count'] != count:
            if t is not None and now - t['last'] < 30:
                self.fault('Drawing: text number %d used for another text: a new text needs a new number' % number)
            same = [n for n, o in self.texts.items() if o['crc'] == crc and n != number]
            if same:
                self.hint('Drawing: the same text comes with a new number: keep the number, then lost parts complete each other')
            t = self.texts[number] = {'crc': crc, 'count': count, 'parts': {}, 'rounds': [], 'judged': False, 'last': now, 'ttl': 60}
        t['last'] = now
        if index == 0:
            t['rounds'].append(now)
        t['parts'][index] = m[13:]
        if len(t['parts']) == count and not t['judged']:
            t['judged'] = True
            text = b''.join(t['parts'][i] for i in range(count))
            if zlib.crc32(text) != crc:
                return self.fault('Drawing: CRC-32 0x%08X, the text has 0x%08X' % (crc, zlib.crc32(text)))
            self.text(text, count, t)

    def text(self, text, count, t):
        try:
            v = json.loads(text.decode('utf-8'), parse_constant=refuse_constant, parse_int=float)
            json.dumps(v, ensure_ascii=False).encode('utf-8')       # half a character ("\\ud800")
        except (ValueError, RecursionError) as e:
            return self.fault('Drawing: not JSON in UTF-8: %s' % e)
        before = sum(self.faults.values())
        for c in v if isinstance(v, list) else [v]:
            self.command(c, t)
        if sum(self.faults.values()) == before:
            self.good_texts += 1
            print('       a good drawing text: %d bytes, %d part(s)' % (len(text), count), flush=True)

    def command(self, c, t):
        if not isinstance(c, dict):
            return self.fault('Drawing: a command is a JSON object')
        if c.get('command') == 'removeAll':
            return
        if c.get('command') != 'draw':
            return self.fault('Drawing: command %s: only draw and removeAll are taken here' % show(c.get('command')))
        name, kind = c.get('drawing', 'button'), c.get('kind', 'polyline')
        if not isinstance(name, str) or not re.fullmatch(r'[A-Za-z0-9_.\-]{1,40}', name):
            self.fault('Drawing: the name %s: 1 to 40 of A-Z a-z 0-9 _ . -' % show(name))
            name = name if isinstance(name, str) else show(name)
        if kind not in KINDS:
            self.fault('Drawing "%s": kind %s: one of %s' % (name, show(kind), ', '.join(KINDS)))
        if 'color' in c and not re.fullmatch('#[0-9a-fA-F]{6}', str(c['color'])):
            self.fault('Drawing "%s": color %s: "#rrggbb"' % (name, show(c['color'])))
        for key, low, high in (('widthPx', 1, 20), ('fillOpacity', 0.05, 1), ('sizePx', 8, 128), ('ttlSec', 5, 3600)):
            v = c.get(key)
            if v is not None and not (number(v) and low <= v <= high):
                self.fault('Drawing "%s": %s %s: %s to %s' % (name, key, show(v), low, high))
        if number(c.get('ttlSec')):
            t['ttl'] = min(t['ttl'], c['ttlSec'])
        if c.get('filled') and kind != 'polygon':
            self.hint('Drawing "%s": filled is for a polygon only' % name)
        if kind == 'symbol' and c.get('image') not in SYMBOLS and not re.match('data:image/[a-z+.-]+;base64,', str(c.get('image'))):
            self.fault('Drawing "%s": image: one of %s, or a base64 data:image URL' % (name, ', '.join(SYMBOLS)))
        points = c.get('points')
        if not isinstance(points, list) or len(points) > 10000:
            return self.fault('Drawing "%s": points: a list of at most 10,000' % name)
        for i, q in enumerate(points):
            if q is None:
                continue
            if not (isinstance(q, list) and 2 <= len(q) <= 4 and number(q[0]) and number(q[1]) and abs(q[0]) <= 90 and abs(q[1]) <= 180
                    and (len(q) < 3 or q[2] is None or number(q[2])) and (len(q) < 4 or isinstance(q[3], str))):
                return self.fault('Drawing "%s": point %d: [lat, lng, altitude in feet or null, "label"]' % (name, i))

    def end(self, seconds):
        rate = lambda name: (len(self.times[name]) - 1) / (self.times[name][-1] - self.times[name][0]) if len(self.times.get(name, [])) > 2 else None
        r = rate('Ownship Report')
        if r is not None and r < 0.8:
            self.hint('Ownship Report: %.1f a second: 1 or more look better' % r)
        r = rate('ForeFlight AHRS')
        if r is not None and r < 4:
            self.hint('ForeFlight AHRS: %.1f a second: 5 to 10 look smooth' % r)
        for number, t in self.texts.items():
            if not t['judged']:
                self.fault('Drawing: text number %d: %d of %d parts came' % (number, len(t['parts']), t['count']))
            gap = max([b - a for a, b in zip(t['rounds'], t['rounds'][1:])], default=None)
            if gap is None and seconds > 10:
                self.hint('Drawing: text number %d came once: repeat it every 1 to 5 seconds' % number)
            elif gap is not None and gap > t['ttl']:
                self.fault('Drawing: repeated after %.0f s, its ttlSec is %g: it disappears meanwhile' % (gap, t['ttl']))
        print()
        for name, n in sorted(self.count.items()):
            r = rate(name)
            print('%6d  %s%s' % (n, name, '' if r is None else '   %.1f a second' % r))
        if not self.count:
            print('Nothing came.')
        print('%d faults of %d kinds, %d good drawing texts' % (sum(self.faults.values()), len(self.faults), self.good_texts))
        return 0 if self.count and not self.faults else 1


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--port', type=int, default=4000)
    p.add_argument('--seconds', type=float, default=30)
    p.add_argument('--verbose', action='store_true')
    a = p.parse_args()
    sys.stdout.reconfigure(encoding='utf-8')
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.bind(('', a.port))
    except OSError as e:
        raise SystemExit('UDP port %d is taken (a SkyTouch on this computer?): %s' % (a.port, e))
    out = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    out.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
    print('Listening on UDP port %d for %g seconds' % (a.port, a.seconds), flush=True)
    t, start, told = Tester(a.verbose), time.monotonic(), -9.0
    try:
        while time.monotonic() - start < a.seconds:
            if time.monotonic() - told > 5:
                told = time.monotonic()
                for to in ('255.255.255.255', '127.0.0.1'):
                    try:
                        out.sendto(json.dumps({'App': 'Skytouch', 'GDL90': {'port': a.port}}).encode(), (to, 63093))
                    except OSError:
                        pass
            s.settimeout(0.5)
            try:
                data, _ = s.recvfrom(65535)
            except socket.timeout:
                continue
            except ConnectionResetError:       # Windows: an answer to the announcement that nobody took
                continue
            t.datagram(data, time.monotonic())
    except KeyboardInterrupt:
        pass
    return t.end(time.monotonic() - start)


if __name__ == '__main__':
    sys.exit(main())
