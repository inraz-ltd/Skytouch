#!/usr/bin/env python3
"""Sample: a GDL90 receiver for SkyTouch, made up. Python 3.8+, no packages.

  python sample.py fly [--host 192.168.1.20] [--port 4000] [--seconds 60]       an aircraft that turns, two others, attitude, a drawing
                [--no-altitude own|traffic]                                     its altitude, or the second other one's, is "not known"
  python sample.py draw samples/drawing.json [--host ...] [--seconds 60]        only your drawing, repeated

Without --host SkyTouch is found by its announcement on UDP 63093. In SkyTouch choose Traffic / ADS-B traffic to see the others.
https://skytouch.app/external-interfaces#gdl90
"""
import argparse
import json
import math
import socket
import time

import gdl90


def find(seconds=6.0):
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        s.bind(('', 63093))
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            s.settimeout(max(0.05, end - time.monotonic()))
            try:
                data, address = s.recvfrom(4096)
                said = json.loads(data)
            except (socket.timeout, ValueError):
                continue
            if isinstance(said, dict) and said.get('App') == 'Skytouch' and said.get('GDL90'):
                return address[0], said['GDL90'].get('port', 4000)
    raise SystemExit('No SkyTouch found in this network: give --host')


def around(lat, lng, nm, bearing):
    b = math.radians(bearing)
    return lat + nm / 60 * math.cos(b), lng + nm / 60 * math.sin(b) / math.cos(math.radians(lat))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('what', choices=['fly', 'draw'])
    p.add_argument('file', nargs='?')
    p.add_argument('--host')
    p.add_argument('--port', type=int)
    p.add_argument('--seconds', type=float, default=60)
    p.add_argument('--no-altitude', choices=['own', 'traffic'])
    a = p.parse_args()
    if a.what == 'draw' and a.file is None:
        p.error('a drawing file is needed')
    host, port = (a.host, a.port or 4000) if a.host else find()
    print('To %s, UDP port %d' % (host, port))

    centre, radius, speed = (32.45, 34.75), 3.0, 100.0
    if a.what == 'draw':
        with open(a.file, encoding='utf-8') as f:
            content = json.load(f)
    else:
        circle = [[*(round(v, 5) for v in around(*centre, radius, b)), 2000] for b in range(0, 360, 10)]
        content = [{'command': 'draw', 'drawing': 'area', 'kind': 'polygon', 'color': '#ff8800', 'widthPx': 3, 'filled': True, 'fillOpacity': 0.2, 'ttlSec': 15, 'points': circle}]
    text, number = json.dumps(content, separators=(',', ':')).encode(), int(time.time()) & 0xFFFF
    parts = gdl90.drawing(text, number)        # the same text, the same number: only repeated

    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
    send = lambda f: s.sendto(f, (host, port))              # one message in each datagram
    turn = speed / 3600 / radius * 180 / math.pi            # degrees a second on the circle
    bank = math.degrees(math.atan(speed * 0.514444 * math.radians(turn) / 9.80665))
    start, tick = time.monotonic(), 0
    while time.monotonic() - start < a.seconds:             # 5 a second
        t = tick / 5
        if a.what == 'fly':
            place = turn * t
            track = (place + 90) % 360
            send(gdl90.ahrs(bank, 2.0, track))
            if tick % 5 == 0:
                now = time.time() % 86400
                send(gdl90.heartbeat(now))
                send(gdl90.report(gdl90.OWNSHIP, 0x738001, *around(*centre, radius, place), None if a.no_altitude == 'own' else 2000, speed, track, 0, '4XTST'))
                send(gdl90.report(gdl90.TRAFFIC, 0x738002, *around(*centre, 6, 360 - 2 * t), 3500, 140, (270 - 2 * t) % 360, 0, 'SAMPLE1'))
                send(gdl90.report(gdl90.TRAFFIC, 0xA1B2C3, *around(32.62, 34.75, t * 120 / 3600, 180), None if a.no_altitude == 'traffic' else 1500, 120, 180, -320, 'SAMPLE2'))
        if tick % 10 == 0:
            for f in parts:
                send(f)
        tick += 1
        time.sleep(max(0, start + tick / 5 - time.monotonic()))
    print('Done')


if __name__ == '__main__':
    main()
