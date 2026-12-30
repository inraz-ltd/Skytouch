#!/usr/bin/env python3
"""Sample: an NMEA 0183 GPS receiver, made up, for SkyTouch. Python 3.8+, no packages.

  python sample.py COM10 [--baud 9600] [--talker GN|GP] [--seconds 60]      sends to a serial port (Linux: /dev/ttyUSB0)
  python sample.py - [--seconds 10]                                         writes the text here

On one computer: a pair of virtual ports (com0com). This writes to one end, SkyTouch connects to the other
(Settings / General / Serial GPS receiver: the same baud rate; then the GPS page, Connect).
https://skytouch.app/external-interfaces#gps
"""
import argparse
import datetime
import math
import sys
import time


def sentence(body):
    checksum = 0
    for c in body.encode('ascii'):
        checksum ^= c
    return '$%s*%02X\r\n' % (body, checksum)


def angle(value, plus, minus, digits):
    """degrees -> ddmm.mmmmm,N"""
    minutes = round(abs(value) * 60, 5)
    return '%0*d%08.5f,%s' % (digits, minutes // 60, minutes % 60, plus if value >= 0 else minus)


def second(talker, now, lat, lng, alt_m, speed_kt, track):
    """what a receiver says once a second. SkyTouch uses RMC, and the GGA of the same time"""
    t, place = now.strftime('%H%M%S.') + '%02d' % (now.microsecond // 10000), angle(lat, 'N', 'S', 2) + ',' + angle(lng, 'E', 'W', 3)
    course = '%.1f' % track if speed_kt > 0.5 else ''           # standing: receivers leave it empty
    return (sentence('%sRMC,%s,A,%s,%.1f,%s,%s,,,A' % (talker, t, place, speed_kt, course, now.strftime('%d%m%y')))
            + sentence('%sVTG,%s,T,,M,%.1f,N,%.1f,K,A' % (talker, course, speed_kt, speed_kt * 1.852))
            + sentence('%sGGA,%s,%s,1,12,0.80,%.1f,M,18.0,M,,' % (talker, t, place, alt_m))
            + sentence('%sGSA,A,3,02,05,07,09,13,15,,,,,,,1.50,0.80,1.30' % talker)
            + sentence('GPGSV,1,1,02,02,45,213,40,05,30,120,38'))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('port')
    p.add_argument('--baud', type=int, default=9600)
    p.add_argument('--talker', choices=['GN', 'GP'], default='GN')
    p.add_argument('--seconds', type=int, default=60)
    a = p.parse_args()
    if a.port == '-':
        write = lambda data: (sys.stdout.write(data.decode()), len(data))[1]
    else:
        from serialport import SerialPort
        port = SerialPort(a.port, a.baud)
        write = port.write
        print('Sending on %s, %d baud' % (a.port, a.baud), flush=True)
    lat, lng, speed, track, lost = 32.45, 34.75, 0.0, 350.0, 0
    now = datetime.datetime.now(datetime.timezone.utc).replace(microsecond=0)
    for i in range(a.seconds):
        speed = min(100.0, max(0, i - 3) * 10.0)                # stands, then goes, then turns
        track = (track + (3 if i > 15 else 0)) % 360
        lat += speed / 3600 / 60 * math.cos(math.radians(track))
        lng += speed / 3600 / 60 * math.sin(math.radians(track)) / math.cos(math.radians(lat))
        data = second(a.talker, now, lat, lng, 30 + 8 * max(0, i - 8), speed, track).encode('ascii')
        if write(data) < len(data):
            lost += 1
        now += datetime.timedelta(seconds=1)
        if a.port != '-':
            time.sleep(max(0, (now - datetime.datetime.now(datetime.timezone.utc)).total_seconds()))
    if a.port != '-':
        print('Done' + (', %d seconds not taken: nobody reads the other end' % lost if lost else ''))


if __name__ == '__main__':
    main()
