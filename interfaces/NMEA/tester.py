#!/usr/bin/env python3
"""Tester of NMEA 0183 receivers: reads one as SkyTouch does and says which fixes SkyTouch gets. Python 3.8+, no packages.

  python tester.py COM3 [--baud 9600] [--seconds 20]       a serial port (Linux: /dev/ttyUSB0)
  python tester.py COM3 --baud auto                        tries the baud rates SkyTouch has, one after the other
  python tester.py samples/gn.nmea                         a recorded text file

SkyTouch must not be connected to the port meanwhile. Exit code 0: fixes came and no fault was found.
"""
import argparse
import os
import sys
import time

BAUDS = [9600, 4800, 38400, 115200, 19200, 57600, 230400, 460800]


def number(s):
    try:
        return float(s) if s.strip() and set(s.strip()) <= set('0123456789.+-') else None
    except ValueError:
        return None


def degrees(s, letter, plus, minus, limit):
    v = number(s)
    if v is None or v < 0 or letter.upper() not in (plus, minus):
        return None
    minutes = v % 100
    d = v // 100 + minutes / 60
    return None if minutes >= 60 or d > limit else (-d if letter.upper() == minus else d)


def seconds(s):
    v = number(s)
    if v is None or len(s.strip()) < 6:
        return None
    h, m, sec = v // 10000, v // 100 % 100, round(v % 100, 3)
    return None if h > 23 or m > 59 or sec >= 61 else h * 3600 + m * 60 + sec


def shown(text):
    """what a wrong baud rate makes is no text"""
    return ''.join(c if ' ' <= c <= '~' else '?' for c in text)


class Reader:
    def __init__(self, verbose=True):
        self.verbose, self.line, self.inside = verbose, '', False
        self.count, self.faults, self.fixes, self.no_fix, self.with_alt = {}, {}, 0, 0, 0
        self.gga, self.rmc, self.bytes, self.good = {}, None, 0, 0

    def fault(self, text):
        text = shown(text)
        if text not in self.faults and self.verbose:
            print('FAULT  ' + text, flush=True)
        self.faults[text] = self.faults.get(text, 0) + 1

    def feed(self, data):
        self.bytes += len(data)
        for c in data.decode('latin-1'):
            if c == '$':
                if self.inside and self.line:
                    self.fault('a sentence without its end (CR LF)')
                self.line, self.inside = '', True
            if not self.inside:
                continue
            if c in '\r\n':
                self.inside = False
                self.sentence(self.line)
                self.line = ''
            elif len(self.line) < 200:
                self.line += c
            else:
                self.inside, self.line = False, ''
                self.fault('a sentence longer than 200 characters')

    def sentence(self, s):
        if '*' in s:
            s, said = s.rsplit('*', 1)
            right = 0
            for c in s[1:]:
                right ^= ord(c)
            if said.strip().upper().zfill(2) != '%02X' % right:
                return self.fault('a wrong checksum: SkyTouch drops the sentence')
        f = s.split(',')
        if len(f[0]) != 6:
            return
        self.good += 1
        self.count[f[0]] = self.count.get(f[0], 0) + 1
        talker, kind = f[0][1:3].upper(), f[0][3:].upper()
        if kind not in ('RMC', 'GGA'):
            return
        if talker not in ('GP', 'GN'):
            return self.fault('%s: SkyTouch reads $GP and $GN: set the receiver to one of them' % f[0])
        if len(f) < (10 if kind == 'RMC' else 11):
            return self.fault('%s: only %d fields' % (f[0], len(f) - 1))
        t = seconds(f[1])
        if kind == 'GGA':
            if t is not None:
                self.gga = {t: number(f[9]) if f[6].strip() not in ('', '0') and f[10].strip().upper() == 'M' else None}
                self.show()
            return
        self.show(True)
        lat, lng = degrees(f[3], f[4].strip(), 'N', 'S', 90), degrees(f[5], f[6].strip(), 'E', 'W', 180)
        if f[2].strip().upper() != 'A' or None in (lat, lng, t):
            if f[2].strip().upper() == 'A':
                self.fault('%s: says it has a position, but the time or the position can not be read: %s' % (f[0], s))
            self.no_fix += 1
            return
        self.rmc = (t, lat, lng, number(f[7]), number(f[8]), f[9])
        self.show(not self.gga)         # no GGA so far: SkyTouch does not wait for one

    def show(self, now=False):
        """the RMC with its GGA; now: another one came, it goes without"""
        if self.rmc is None or not (now or self.rmc[0] in self.gga):
            return
        t, lat, lng, speed, course, date = self.rmc
        alt = self.gga.get(t)
        self.rmc = None
        self.fixes += 1
        self.with_alt += alt is not None
        if self.verbose and (self.fixes <= 5 or self.fixes % 10 == 0):
            print('fix    %02d:%02d:%05.2fZ %s  %.6f %.6f  %s  %s  %s' % (t // 3600, t // 60 % 60, t % 60, date or '(no date)', lat, lng, 'no altitude' if alt is None else '%.0f ft' % (alt / 0.3048),
                  'no speed' if speed is None else '%.1f kt' % speed, 'no track' if course is None else '%03.0f' % course), flush=True)

    def end(self):
        self.show(True)
        print()
        for name, n in sorted(self.count.items()):
            print('%6d  %s%s' % (n, shown(name), '   used' if name[1:3] in ('GP', 'GN') and name[3:] in ('RMC', 'GGA') else ''))
        if self.bytes == 0:
            print('Nothing came: the receiver, the port, the cable?')
        elif self.good == 0:
            print('%d bytes came and no NMEA sentence: another baud rate? Try --baud auto' % self.bytes)
        elif not any(n[3:] == 'RMC' for n in self.count):
            self.fault('no RMC sentence: SkyTouch gets no position. Switch RMC on in the receiver')
        elif self.fixes and not self.with_alt:
            self.fault('no altitude: no GGA with the same time as the RMC. Switch GGA on in the receiver')
        print('%d fixes (%d with altitude), %d times no position, %d faults' % (self.fixes, self.with_alt, self.no_fix, sum(self.faults.values())))
        return 0 if self.fixes and not self.faults else 1


def read_port(name, baud, duration, verbose=True):
    from serialport import SerialPort
    port, reader, first = SerialPort(name, baud), Reader(verbose), True
    end = time.monotonic() + duration
    try:
        while time.monotonic() < end:
            data = port.read()
            if first and data:                  # we come in the middle of a sentence
                first, data = False, data[data.find(b'$'):] if b'$' in data else b''
            reader.feed(data)
    except KeyboardInterrupt:
        pass
    finally:
        port.close()
    return reader


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('source')
    p.add_argument('--baud', default='9600')
    p.add_argument('--seconds', type=float, default=20)
    a = p.parse_args()
    sys.stdout.reconfigure(encoding='utf-8')
    if os.path.isfile(a.source):
        r = Reader()
        with open(a.source, 'rb') as f:
            r.feed(f.read())
        return r.end()
    baud = a.baud
    if baud == 'auto':
        for baud in BAUDS:
            r = read_port(a.source, baud, 2.5, False)
            print('%6d baud: %d bytes, %d good sentences' % (baud, r.bytes, r.good), flush=True)
            if r.good:
                break
        else:
            print('No NMEA at any baud rate')
            return 1
    return read_port(a.source, int(baud), a.seconds).end()


if __name__ == '__main__':
    sys.exit(main())
