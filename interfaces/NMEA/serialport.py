"""A serial port with nothing to install: Windows (kernel32) and Linux / macOS (termios). 8 data bits, no parity, 1 stop bit."""
import os
import sys

if sys.platform == 'win32':
    import ctypes
    from ctypes import wintypes

    k = ctypes.WinDLL('kernel32', use_last_error=True)
    k.CreateFileW.restype = wintypes.HANDLE
    k.CreateFileW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, wintypes.LPVOID, wintypes.DWORD, wintypes.DWORD, wintypes.HANDLE]
    for f in (k.ReadFile, k.WriteFile):
        f.argtypes = [wintypes.HANDLE, wintypes.LPVOID, wintypes.DWORD, ctypes.POINTER(wintypes.DWORD), wintypes.LPVOID]

    class DCB(ctypes.Structure):
        _fields_ = [('DCBlength', wintypes.DWORD), ('BaudRate', wintypes.DWORD), ('flags', wintypes.DWORD), ('wReserved', wintypes.WORD), ('XonLim', wintypes.WORD),
                    ('XoffLim', wintypes.WORD), ('ByteSize', ctypes.c_ubyte), ('Parity', ctypes.c_ubyte), ('StopBits', ctypes.c_ubyte), ('chars', ctypes.c_char * 5),
                    ('wReserved1', wintypes.WORD)]

    k.GetCommState.argtypes = k.SetCommState.argtypes = [wintypes.HANDLE, ctypes.POINTER(DCB)]
    k.SetCommTimeouts.argtypes = [wintypes.HANDLE, ctypes.POINTER(wintypes.DWORD * 5)]
    k.CloseHandle.argtypes = [wintypes.HANDLE]

    class SerialPort:
        def __init__(self, name, baud):
            self.h = k.CreateFileW('\\\\.\\' + name, 0xC0000000, 0, None, 3, 0, None)
            if self.h == wintypes.HANDLE(-1).value:
                raise SystemExit('%s can not be opened: %s' % (name, ctypes.WinError(ctypes.get_last_error()).strerror))
            state = DCB(DCBlength=ctypes.sizeof(DCB))
            self.must(k.GetCommState(self.h, state), name)
            state.BaudRate, state.ByteSize, state.Parity, state.StopBits, state.flags = baud, 8, 0, 0, 0x1011      # binary, DTR and RTS on
            self.must(k.SetCommState(self.h, state), '%s at %d baud' % (name, baud))
            # a read answers with what is there, after half a second with nothing; a write waits a second at most
            self.must(k.SetCommTimeouts(self.h, (wintypes.DWORD * 5)(0xFFFFFFFF, 0xFFFFFFFF, 500, 0, 1000)), name)

        def must(self, good, what):
            if not good:
                raise SystemExit('%s: %s' % (what, ctypes.WinError(ctypes.get_last_error()).strerror))

        def read(self):
            buffer, n = ctypes.create_string_buffer(4096), wintypes.DWORD()
            self.must(k.ReadFile(self.h, buffer, 4096, n, None), 'reading')
            return buffer.raw[:n.value]

        def write(self, data):
            """the bytes taken: fewer when nobody reads the other end of a virtual pair"""
            n = wintypes.DWORD()
            self.must(k.WriteFile(self.h, data, len(data), n, None), 'writing')
            return n.value

        def close(self):
            k.CloseHandle(self.h)
else:
    import select
    import termios
    import tty

    class SerialPort:
        def __init__(self, name, baud):
            try:
                self.f = os.open(name, os.O_RDWR | os.O_NOCTTY)
                tty.setraw(self.f)
                state = termios.tcgetattr(self.f)
                state[4] = state[5] = getattr(termios, 'B%d' % baud)
                termios.tcsetattr(self.f, termios.TCSANOW, state)
            except (OSError, AttributeError, termios.error) as e:
                raise SystemExit('%s at %d baud can not be opened: %s' % (name, baud, e))

        def read(self):
            return os.read(self.f, 4096) if select.select([self.f], [], [], 0.5)[0] else b''

        def write(self, data):
            return os.write(self.f, data)

        def close(self):
            os.close(self.f)
