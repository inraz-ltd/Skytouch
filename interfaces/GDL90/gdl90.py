"""GDL90 messages as SkyTouch reads them: made (for sample.py) and read back (for tester.py). Python 3.8+, no packages.

The frame, the Heartbeat, the Ownship and the Traffic Report: GDL 90 Data Interface Specification, 560-1058-00 Rev A.
AHRS: https://www.foreflight.com/connect/spec/ . Drawing (id 0x60): https://skytouch.app/external-interfaces#drawing
"""
import struct
import zlib

HEARTBEAT, OWNSHIP, GEO_ALTITUDE, TRAFFIC, DRAWING, FOREFLIGHT = 0x00, 0x0A, 0x0B, 0x14, 0x60, 0x65
PART = 1024


def fcs(data):
    crc = 0
    for b in data:
        t = crc & 0xFF00
        for _ in range(8):
            t = ((t << 1) ^ (0x1021 if t & 0x8000 else 0)) & 0xFFFF
        crc = (t ^ (crc << 8) ^ b) & 0xFFFF
    return crc


def frame(message):
    """message: id and data. One frame is one datagram"""
    m = message + struct.pack('<H', fcs(message))
    return b'\x7e' + m.replace(b'\x7d', b'\x7d\x5d').replace(b'\x7e', b'\x7d\x5e') + b'\x7e'


def heartbeat(utc_seconds):
    """utc_seconds: of the day"""
    s = int(utc_seconds)
    return frame(bytes([HEARTBEAT, 0x81, 0x01 | ((s >> 16) & 1) << 7]) + struct.pack('<H', s & 0xFFFF) + b'\x00\x00')


def report(kind, address, lat, lng, alt_ft, speed_kt, track_deg, vertical_fpm=0, callsign='', emitter=1, airborne=True):
    """an Ownship Report (kind OWNSHIP) or a Traffic Report (kind TRAFFIC)"""
    angle = lambda deg: (int(round(deg * 0x800000 / 180)) & 0xFFFFFF).to_bytes(3, 'big')
    altitude = 0xFFF if alt_ft is None else max(0, min(0xFFE, int(round((alt_ft + 1000) / 25))))
    speed = 0xFFF if speed_kt is None else min(0xFFE, int(round(speed_kt)))
    climb = max(-510, min(510, int(round(vertical_fpm / 64)))) & 0xFFF
    return frame(bytes([kind, 0]) + address.to_bytes(3, 'big') + angle(lat) + angle(lng)
                 + ((altitude << 4) | (8 if airborne else 0) | 1).to_bytes(2, 'big')        # 1: a true track
                 + b'\xaa' + ((speed << 12) | climb).to_bytes(3, 'big')
                 + bytes([int(round(track_deg * 256 / 360)) & 0xFF, emitter]) + callsign.upper().encode('ascii')[:8].ljust(8) + b'\x00')


def ahrs(roll, pitch, heading_true, ias_kt=None, tas_kt=None):
    """ForeFlight AHRS; None = not known"""
    tenth = lambda v: 0x7FFF if v is None else int(round(v * 10))
    speed = lambda v: 0xFFFF if v is None else int(round(v))
    heading = 0xFFFF if heading_true is None else int(round((heading_true % 360) * 10)) % 3600
    return frame(bytes([FOREFLIGHT, 1]) + struct.pack('>hhHHH', tenth(roll), tenth(pitch), heading, speed(ias_kt), speed(tas_kt)))


def drawing(text, number):
    """the frames of a drawing: text = the JSON as UTF-8 bytes; the same number while the text is the same"""
    count = max(1, (len(text) + PART - 1) // PART)
    return [frame(bytes([DRAWING, 1, 1]) + struct.pack('>HHHI', number, i, count, zlib.crc32(text)) + text[i * PART:(i + 1) * PART]) for i in range(count)]


# -- reading ---------------------------------------------------------------------------------------------------------------
def unframe(datagram):
    """(message without its FCS, None) or (None, what is wrong)"""
    if len(datagram) < 5 or datagram[0] != 0x7E or datagram[-1] != 0x7E:
        return None, 'a datagram is one message between two flag bytes 0x7E'
    inside, out, i = datagram[1:-1], bytearray(), 0
    if 0x7E in inside:
        return None, 'more than one message in the datagram: SkyTouch reads one message in each'
    while i < len(inside):
        if inside[i] == 0x7D:
            i += 1
            if i == len(inside) or inside[i] not in (0x5D, 0x5E):
                return None, 'byte stuffing: after 0x7D only 0x5D or 0x5E'
            out.append(inside[i] ^ 0x20)
        else:
            out.append(inside[i])
        i += 1
    if len(out) < 3:
        return None, 'an empty message'
    said, right = struct.unpack('<H', out[-2:])[0], fcs(bytes(out[:-2]))
    if said != right:
        return None, 'FCS 0x%04X, it must be 0x%04X (low byte first)' % (said, right)
    return bytes(out[:-2]), None


def read_report(m):
    """an Ownship or Traffic Report of 28 bytes -> its fields, None = not known"""
    angle = lambda b: int.from_bytes(b, 'big', signed=True) * 180 / 0x800000
    altitude, speed = (m[11] << 4) | (m[12] >> 4), (m[14] << 4) | (m[15] >> 4)
    climb = ((m[15] & 0xF) << 8) | m[16]
    climb = climb - 0x1000 if climb & 0x800 else climb
    return {'address': int.from_bytes(m[2:5], 'big'), 'lat': angle(m[5:8]), 'lng': angle(m[8:11]), 'alt_ft': None if altitude == 0xFFF else altitude * 25 - 1000,
            'track_kind': m[12] & 3, 'airborne': bool(m[12] & 8), 'nic': m[13] >> 4, 'speed_kt': None if speed == 0xFFF else speed,
            'vertical_fpm': None if climb == -2048 else climb * 64, 'track': m[17] * 360 / 256, 'emitter': m[18], 'callsign': ''.join(chr(b) if 32 <= b < 127 else '?' for b in m[19:27]).strip()}


def read_ahrs(m):
    roll, pitch, heading, ias, tas = struct.unpack('>hhHHH', m[2:12])
    return {'roll': None if roll == 0x7FFF else roll / 10, 'pitch': None if pitch == 0x7FFF else pitch / 10,
            'heading': None if heading == 0xFFFF else (heading & 0x7FFF) / 10, 'magnetic': heading != 0xFFFF and bool(heading & 0x8000)}
