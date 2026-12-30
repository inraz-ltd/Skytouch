// Sample: an NMEA 0183 GPS receiver, made up, for SkyTouch. https://skytouch.app/external-interfaces#gps
#include "../../Common/cpp/skytouch.hpp"
#include "nmea.hpp"
#include "serialport.hpp"

#include <algorithm>
#include <iostream>
#include <memory>
#include <thread>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

static const char* usage =
    "  nmea_sample COM10 [--baud 9600] [--talker GN|GP] [--seconds 60]      sends to a serial port (Linux: /dev/ttyUSB0)\n"
    "  nmea_sample - [--seconds 10]                                         writes the text here\n\n"
    "On one computer: a pair of virtual ports (com0com). This writes to one end, SkyTouch connects to the other\n"
    "(Settings / General / Serial GPS receiver: the same baud rate; then the GPS page, Connect).\n";

static int run(int argc, char** argv) {
    const skytouch::Arguments a(argc, argv, {"--baud", "--talker", "--seconds"}, {});
    const std::string name = a.word(0), talker = a.text("--talker", "GN");
    const int baud = a.number("--baud", 9600), seconds = a.number("--seconds", 60);
    if (name.empty()) throw std::invalid_argument("a serial port, or -");
    if (talker != "GN" && talker != "GP") throw std::invalid_argument("--talker: GN or GP");

    std::unique_ptr<SerialPort> port;
    if (name != "-") {
        port = std::make_unique<SerialPort>(name, baud);
        std::cout << "Sending on " << name << ", " << baud << " baud" << std::endl;
    }
#ifdef _WIN32
    else _setmode(_fileno(stdout), _O_BINARY);          // the lines end with CR LF already
#endif
    const double radian = 3.14159265358979323846 / 180;
    nmea::Fix f;
    f.utc = std::chrono::time_point_cast<std::chrono::seconds>(std::chrono::system_clock::now());
    f.lat = 32.45; f.lng = 34.75; f.trackDeg = 350;
    int lost = 0;
    for (int i = 0; i < seconds; i++) {
        f.speedKt = std::min(100.0, std::max(0, i - 3) * 10.0);         // stands, then goes, then turns
        f.trackDeg = std::fmod(f.trackDeg + (i > 15 ? 3 : 0), 360);
        f.lat += f.speedKt / 3600 / 60 * std::cos(f.trackDeg * radian);
        f.lng += f.speedKt / 3600 / 60 * std::sin(f.trackDeg * radian) / std::cos(f.lat * radian);
        f.altM = 30 + 8 * std::max(0, i - 8);
        const std::string data = nmea::second(talker, f);
        if (!port) std::cout << data;
        else if (port->write(data) < data.size()) lost++;
        f.utc += std::chrono::seconds(1);
        if (port) std::this_thread::sleep_until(f.utc);
    }
    if (port) {
        std::cout << "Done";
        if (lost > 0) std::cout << ", " << lost << " seconds not taken: nobody reads the other end";
        std::cout << std::endl;
    }
    return 0;
}

int main(int argc, char** argv) {
    try {
        return run(argc, argv);
    } catch (const std::invalid_argument& e) {
        std::cerr << e.what() << "\n\n" << usage;
        return 2;
    } catch (const std::exception& e) {
        std::cerr << e.what() << std::endl;
        return 1;
    }
}
