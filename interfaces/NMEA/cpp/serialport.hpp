// A serial port: Windows, Linux, macOS. 8 data bits, no parity, 1 stop bit.
#pragma once
#include <stdexcept>
#include <string>
#include <system_error>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

class SerialPort {
public:
    SerialPort(const std::string& name, int baud) {
        h_ = CreateFileA(("\\\\.\\" + name).c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);      // \\.\ : COM10 and up need it
        if (h_ == INVALID_HANDLE_VALUE) fail(name + " can not be opened");
        DCB state{};
        state.DCBlength = sizeof state;
        if (!GetCommState(h_, &state)) fail(name);
        state.BaudRate = static_cast<DWORD>(baud);
        state.ByteSize = 8;
        state.Parity = NOPARITY;
        state.StopBits = ONESTOPBIT;
        state.fBinary = TRUE;
        state.fParity = state.fOutxCtsFlow = state.fOutxDsrFlow = state.fDsrSensitivity = state.fOutX = state.fInX = FALSE;       // no flow control
        state.fDtrControl = DTR_CONTROL_ENABLE;
        state.fRtsControl = RTS_CONTROL_ENABLE;
        COMMTIMEOUTS times{MAXDWORD, MAXDWORD, 500, 0, 1000};                   // a write waits a second at most
        if (!SetCommState(h_, &state) || !SetCommTimeouts(h_, &times)) fail(name + " at " + std::to_string(baud) + " baud");
    }
    ~SerialPort() { if (h_ != INVALID_HANDLE_VALUE) CloseHandle(h_); }

    // the bytes taken: fewer when nobody reads the other end of a virtual pair
    size_t write(const std::string& data) {
        DWORD n = 0;
        if (!WriteFile(h_, data.data(), static_cast<DWORD>(data.size()), &n, nullptr)) throw std::runtime_error("writing: " + why());
        return n;
    }
    // what came; nothing after half a second without anything
    std::string read() {
        char data[4096];
        DWORD n = 0;
        if (!ReadFile(h_, data, sizeof data, &n, nullptr)) throw std::runtime_error("reading: " + why());
        return std::string(data, n);
    }
private:
    HANDLE h_ = INVALID_HANDLE_VALUE;
    static std::string why() { return std::system_category().message(static_cast<int>(GetLastError())); }
    void fail(const std::string& what) {
        const std::string text = what + ": " + why();
        if (h_ != INVALID_HANDLE_VALUE) CloseHandle(h_);
        throw std::runtime_error(text);
    }
#else
#include <cerrno>
#include <fcntl.h>
#include <map>
#include <sys/select.h>
#include <termios.h>
#include <unistd.h>

class SerialPort {
public:
    SerialPort(const std::string& name, int baud) {
        static const std::map<int, speed_t> rates{{4800, B4800}, {9600, B9600}, {19200, B19200}, {38400, B38400}, {57600, B57600}, {115200, B115200}, {230400, B230400},
#ifdef B460800
            {460800, B460800},
#endif
        };
        const auto rate = rates.find(baud);
        if (rate == rates.end()) throw std::runtime_error(std::to_string(baud) + " baud: not one of the usual rates");
        f_ = ::open(name.c_str(), O_RDWR | O_NOCTTY);
        if (f_ < 0) fail(name + " can not be opened");
        termios state{};
        if (tcgetattr(f_, &state) != 0) fail(name);
        cfmakeraw(&state);
        state.c_cflag |= CLOCAL | CREAD;
        state.c_cflag &= ~static_cast<tcflag_t>(CSTOPB);
        cfsetispeed(&state, rate->second);
        cfsetospeed(&state, rate->second);
        if (tcsetattr(f_, TCSANOW, &state) != 0) fail(name + " at " + std::to_string(baud) + " baud");
    }
    ~SerialPort() { if (f_ >= 0) ::close(f_); }

    size_t write(const std::string& data) {
        const auto n = ::write(f_, data.data(), data.size());
        if (n < 0) throw std::runtime_error("writing: " + std::system_category().message(errno));
        return static_cast<size_t>(n);
    }
    std::string read() {
        fd_set set;
        FD_ZERO(&set);
        FD_SET(f_, &set);
        timeval wait{0, 500000};
        if (select(f_ + 1, &set, nullptr, nullptr, &wait) <= 0) return "";
        char data[4096];
        const auto n = ::read(f_, data, sizeof data);
        if (n < 0) throw std::runtime_error("reading: " + std::system_category().message(errno));
        return std::string(data, static_cast<size_t>(n));
    }
private:
    int f_ = -1;
    void fail(const std::string& what) {
        const std::string text = what + ": " + std::system_category().message(errno);
        if (f_ >= 0) ::close(f_);
        throw std::runtime_error(text);
    }
#endif
public:
    SerialPort(const SerialPort&) = delete;
    SerialPort& operator=(const SerialPort&) = delete;
};
