"""A mission planning station to try the mps_udp plugin with (Python 3, no packages): the other side of mps_udp_icd.h.

    python mps_udp_peer.py                          prints the aircraft's positions SkyTouch sends (Ctrl+C ends)
    python mps_udp_peer.py --route --polygon        first sends a demo route and polygons (LLHA - LLBG), waits for each ACK
    python mps_udp_peer.py --clear                  removes them
    python mps_udp_peer.py --host 192.168.1.30      SkyTouch on another device (there: Settings / Plugins / MPS UDP,
                                                    the station's IP address = this computer's)
"""
import argparse
import math
import socket
import struct
import time
import zlib

SYNC = bytes((0xEB, 0x90, 0x4D, 0x50))
ROUTE, POLYGON, AIRCRAFT, ACK = 0x0101, 0x0102, 0x0201, 0x0202
ACK_REQUESTED = 1
ANY, ALL_POLYGONS = 0xFFFF, 0xFFFFFFFF
HEADER = struct.Struct('<4sBBHHHIIHHQ')         # MpsHeader, 32 bytes
ROUTE_HEAD = struct.Struct('<QIfHBBI32s')       # MpsRoute, 56
WAYPOINT = struct.Struct('<ddQ16s16s22fBBB5x24s')   # MpsWaypoint, 176
POLYGON_HEAD = struct.Struct('<IBBBBHBBI32s')   # MpsPolygon, 48
VERTEX = struct.Struct('<ddfB3x24s')               # MpsVertex, 48
AIRCRAFT_BODY = struct.Struct('<IIdd6f')        # MpsAircraft, 48
ACK_BODY = struct.Struct('<IHBBi')              # MpsAck, 12
RESULTS = ('ok', 'bad version', 'unknown message', 'bad length', 'bad count', 'bad position', 'no room', 'bad icon')
NAN = math.nan
WP_FLOATS = ('alt', 'ias', 'tas', 'gs', 'climb', 'true_track', 'mag_track', 'mag_var', 'mag_heading', 'wind_dir', 'wind',
             'oat', 'dist', 'acc_dist', 'leg_min', 'acc_min', 'fuel', 'acc_fuel', 'fuel_flow', 'mora', 'msa', 'speed_limit')


def message(message_id, payload, sequence, source=2, destination=ANY, flags=ACK_REQUESTED, version=2):
    data = HEADER.pack(SYNC, version, 0, HEADER.size, message_id, flags, len(payload), sequence, source, destination,
                       int(time.time() * 1000)) + payload
    return data + struct.pack('<I', zlib.crc32(data))


def parse(data):
    """(header tuple, payload) or None when it is not a message of the ICD"""
    if len(data) < HEADER.size + 4 or data[:4] != SYNC:
        return None
    h = HEADER.unpack_from(data)
    if h[3] + h[6] + 4 != len(data) or zlib.crc32(data[:-4]) != struct.unpack('<I', data[-4:])[0]:
        return None
    return h, data[h[3]:-4]


def waypoint(name, lat, lng, kind=0, airway='', eta_ms=0, flags=0, icon='', icon_size=0, **values):
    """icon: a picture of the plugin's images folder, '' = no symbol; icon_size 8 .. 128 px, 0 = 24"""
    return WAYPOINT.pack(lat, lng, eta_ms, name.encode('ascii'), airway.encode('ascii'),
                         *(values.get(k, NAN) for k in WP_FLOATS), kind, flags, icon_size, icon.encode('ascii'))


def route(route_id, name, waypoints, cruise=NAN, fuel_unit=0, departure_ms=0):
    return ROUTE_HEAD.pack(departure_ms, route_id, cruise, len(waypoints), fuel_unit, 0, 0, name.encode('ascii')) + b''.join(waypoints)


def polygon(polygon_id, name, points, rgb=(255, 0, 0), filled=False, alpha=0, width=0):
    """points: (lat, lng, alt ft) or (lat, lng, alt ft, icon, icon size px)"""
    return POLYGON_HEAD.pack(polygon_id, *rgb, alpha, len(points), 1 if filled else 0, width, 0, name.encode('ascii')) + \
        b''.join(VERTEX.pack(p[0], p[1], p[2], p[4] if len(p) > 4 else 0, p[3].encode('ascii') if len(p) > 3 else b'') for p in points)


def track(lat1, lng1, lat2, lng2):
    """(NM, true degrees) of the great circle"""
    a1, a2, d = math.radians(lat1), math.radians(lat2), math.radians(lng2 - lng1)
    h = math.sin((a2 - a1) / 2) ** 2 + math.cos(a1) * math.cos(a2) * math.sin(d / 2) ** 2
    bearing = math.atan2(math.sin(d) * math.cos(a2), math.cos(a1) * math.sin(a2) - math.sin(a1) * math.cos(a2) * math.cos(d))
    return 2 * math.asin(math.sqrt(h)) * 6371.0088 / 1.852, math.degrees(bearing) % 360


def demo_route(icons=True):
    symbols = {'LLHA': ('airport', 32), 'MPS1': ('waypoint', 24), 'MPS2': ('flag', 40), 'LLBG': ('airport', 32)} if icons else {}
    places = [('LLHA', 32.8094, 35.0431, 28, 1), ('MPS1', 32.70, 34.85, 3000, 0), ('MPS2', 32.40, 34.75, 3000, 0),
              ('MPS3', 32.15, 34.70, 2000, 0), ('LLBG', 32.0114, 34.8867, 134, 1)]
    departure = int(time.time() * 1000) + 3600000
    out, dist, minutes, fuel = [], 0.0, 0.0, 0.0
    for i, (name, lat, lng, alt, kind) in enumerate(places):
        icon, size = symbols.get(name, ('', 0))
        if i == 0:
            out.append(waypoint(name, lat, lng, kind, eta_ms=departure, icon=icon, icon_size=size, alt=alt, mag_var=5.1))
            continue
        nm, true = track(places[i - 1][1], places[i - 1][2], lat, lng)
        leg = nm / 104 * 60
        burn = leg / 60 * 8.5
        dist, minutes, fuel = dist + nm, minutes + leg, fuel + burn
        out.append(waypoint(name, lat, lng, kind, eta_ms=departure + int(minutes * 60000), icon=icon, icon_size=size, alt=alt, ias=100, tas=108, gs=104,
                            climb=(alt - places[i - 1][3]) / leg, true_track=true, mag_track=(true - 5.1) % 360, mag_var=5.1,
                            mag_heading=(true - 3.0) % 360, wind_dir=270, wind=10, oat=12, dist=nm, acc_dist=dist, leg_min=leg,
                            acc_min=minutes, fuel=burn, acc_fuel=fuel, fuel_flow=8.5, mora=3500))
    return route(1, 'DEMO', out, cruise=3000, departure_ms=departure)


def demo_polygons(icons=True):
    circle = [(32.55 + 0.05 * math.cos(a), 34.95 + 0.06 * math.sin(a), 2500 + 1500 * math.sin(a))
              for a in (2 * math.pi * i / 150 for i in range(150))]
    return [polygon(1, 'FILLED 150', circle, (0, 200, 83), True, 110),
            polygon(2, 'OUTLINE', [(32.30, 34.60, 4000) + (('warning', 32) if icons else ()), (32.30, 34.72, 4000),
                                   (32.20, 34.72, 1000) + (('tower', 48) if icons else ()), (32.20, 34.60, 1000)], (255, 214, 0))]


class Station:
    def __init__(self, host, port, listen):
        self.to = (host, port)
        self.sequence = 0
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.bind(('', listen))

    def receive(self, seconds):
        """the next message of the ICD within that time, or None"""
        end = time.monotonic() + seconds
        while (left := end - time.monotonic()) > 0:
            self.sock.settimeout(left)
            try:
                data = self.sock.recvfrom(65535)[0]
            except (socket.timeout, ConnectionResetError):
                continue
            if (m := parse(data)) is not None:
                return m
        return None

    def send(self, message_id, payload, tries=3, **header):
        """sent until its ACK comes (at most 3 times): (result, detail), or None without one"""
        self.sequence += 1
        for _ in range(tries):
            self.sock.sendto(message(message_id, payload, self.sequence, **header), self.to)
            end = time.monotonic() + 1
            while (left := end - time.monotonic()) > 0:
                m = self.receive(left)
                if m and m[0][4] == ACK:
                    sequence, _, result, _, detail = ACK_BODY.unpack(m[1])
                    if sequence == self.sequence:
                        return result, detail
        return None


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--host', default='127.0.0.1', help="SkyTouch's address")
    p.add_argument('--port', type=int, default=45500, help='the port SkyTouch receives on')
    p.add_argument('--listen', type=int, default=45501, help='the port SkyTouch sends to')
    p.add_argument('--route', action='store_true', help='send the demo route')
    p.add_argument('--polygon', action='store_true', help='send the demo polygons')
    p.add_argument('--clear', action='store_true', help='remove the route and all polygons')
    a = p.parse_args()
    station = Station(a.host, a.port, a.listen)
    messages = []
    if a.clear:
        messages += [('no route', ROUTE, route(0, '', [])), ('no polygons', POLYGON, polygon(ALL_POLYGONS, '', []))]
    if a.route:
        messages.append(('route', ROUTE, demo_route()))
    if a.polygon:
        messages += [('polygon %d' % (i + 1), POLYGON, x) for i, x in enumerate(demo_polygons())]
    for name, message_id, payload in messages:
        answer = station.send(message_id, payload)
        print(name, '->', 'no answer' if answer is None else RESULTS[answer[0]] if answer[0] < len(RESULTS) else answer[0])
    print('Waiting for positions on UDP port %d (Ctrl+C ends)' % a.listen)
    try:
        while True:
            m = station.receive(60)
            if m and m[0][4] == AIRCRAFT:
                valid, age, lat, lng, alt, heading, pitch, roll, speed, course = AIRCRAFT_BODY.unpack(m[1])
                print('#%d' % m[0][7], 'no position' if not valid & 1 else
                      '%.6f %.6f  %.0f ft  hdg %.0f  pitch %.1f  roll %.1f  %.0f kt  course %.0f  (%d ms old)' %
                      (lat, lng, alt, heading, pitch, roll, speed, course, age))
    except KeyboardInterrupt:
        pass


if __name__ == '__main__':
    main()
