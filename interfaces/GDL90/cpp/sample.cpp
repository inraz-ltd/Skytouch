// Sample: a GDL90 receiver for SkyTouch, made up. https://skytouch.app/external-interfaces#gdl90
#include "../../Common/cpp/skytouch.hpp"
#include "gdl90.hpp"

#include <fstream>
#include <iostream>
#include <iterator>
#include <thread>

using skytouch::Json;

static const char* usage =
    "  gdl90_sample fly [--host 192.168.1.20] [--port 4000] [--seconds 60]     an aircraft that turns, two others, attitude, a drawing\n"
    "               [--no-altitude own|traffic]                                its altitude, or the second other one's, is \"not known\"\n"
    "  gdl90_sample draw samples/drawing.json [--host ...] [--seconds 60]      only your drawing, repeated\n\n"
    "Without --host SkyTouch is found by its announcement. In SkyTouch choose Traffic / ADS-B traffic to see the others.\n";

struct Place { double lat, lng; };
static const double pi = 3.14159265358979323846, radian = pi / 180;

static Place around(Place c, double nm, double bearing) {
    return {c.lat + nm / 60 * std::cos(bearing * radian), c.lng + nm / 60 * std::sin(bearing * radian) / std::cos(c.lat * radian)};
}

static int run(int argc, char** argv) {
    const skytouch::Arguments a(argc, argv, {"--host", "--port", "--seconds", "--no-altitude"}, {});
    const std::string what = a.word(0), unknown = a.text("--no-altitude", "");
    if ((what != "fly" && what != "draw") || (what == "draw" && a.word(1).empty())) throw std::invalid_argument("fly, or draw and a file");
    if (!unknown.empty() && unknown != "own" && unknown != "traffic") throw std::invalid_argument("--no-altitude: own or traffic");

    const Place centre{32.45, 34.75};
    const double radius = 3, speed = 100;
    std::string text;
    if (what == "draw") {
        std::ifstream file(a.word(1), std::ios::binary);
        if (!file) throw std::runtime_error("No file " + a.word(1));
        text = Json::parse(std::string(std::istreambuf_iterator<char>(file), {})).str();         // without its blanks: fewer parts
    } else {
        Json circle = Json::list();
        for (int b = 0; b < 360; b += 10) {
            const Place p = around(centre, radius, b);
            circle.add(Json::list({std::round(p.lat * 1e5) / 1e5, std::round(p.lng * 1e5) / 1e5, 2000}));
        }
        text = Json::object({{"command", "draw"}, {"drawing", "area"}, {"kind", "polygon"}, {"color", "#ff8800"}, {"widthPx", 3},
                             {"filled", true}, {"fillOpacity", 0.2}, {"ttlSec", 15}, {"points", circle}}).str();
    }

    std::string host = a.text("--host", "");
    int port = a.number("--port", 4000);
    if (host.empty()) {
        const auto devices = skytouch::find("GDL90", true);
        if (devices.empty()) throw std::runtime_error("No SkyTouch found in this network: give --host");
        host = devices[0].address;
        port = a.number("--port", static_cast<int>(devices[0].said["GDL90"]["port"].number(4000)));
    }
    std::cout << "To " << host << ", UDP port " << port << std::endl;

    // the same text, the same number: only repeated
    const auto drawing = gdl90::drawing(text, static_cast<uint16_t>(std::chrono::system_clock::now().time_since_epoch() / std::chrono::seconds(1)));
    skytouch::UdpSender out(host, port);
    const double turn = speed / 3600 / radius / radian;                                         // degrees a second on the circle
    const double bank = std::atan(speed * 0.514444 * turn * radian / 9.80665) / radian;
    const auto start = skytouch::Clock::now();
    const int ticks = a.number("--seconds", 60) * 5;                                            // 5 a second
    for (int tick = 0; tick < ticks; tick++) {
        const double t = tick / 5.0;
        if (what == "fly") {
            const double place = turn * t, track = std::fmod(place + 90, 360);
            out.send(gdl90::ahrs(bank, 2.0, track));
            if (tick % 5 == 0) {
                const auto now = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
                out.send(gdl90::heartbeat(static_cast<uint32_t>(now % 86400)));

                gdl90::Aircraft own;
                Place p = around(centre, radius, place);
                own.address = 0x738001; own.lat = p.lat; own.lng = p.lng; own.speedKt = speed; own.trackDeg = track; own.callsign = "4XTST";
                if (unknown != "own") own.altFt = 2000;
                out.send(gdl90::report(gdl90::Ownship, own));

                gdl90::Aircraft one;
                p = around(centre, 6, 360 - 2 * t);
                one.address = 0x738002; one.lat = p.lat; one.lng = p.lng; one.altFt = 3500; one.speedKt = 140; one.callsign = "SAMPLE1";
                one.trackDeg = 270 - 2 * t - 360 * std::floor((270 - 2 * t) / 360);
                out.send(gdl90::report(gdl90::Traffic, one));

                gdl90::Aircraft two;
                p = around({32.62, 34.75}, t * 120 / 3600, 180);
                two.address = 0xA1B2C3; two.lat = p.lat; two.lng = p.lng; two.speedKt = 120; two.trackDeg = 180; two.verticalFpm = -320; two.callsign = "SAMPLE2";
                if (unknown != "traffic") two.altFt = 1500;
                out.send(gdl90::report(gdl90::Traffic, two));
            }
        }
        if (tick % 10 == 0)
            for (const auto& f : drawing) out.send(f);
        std::this_thread::sleep_until(start + std::chrono::milliseconds(200) * (tick + 1));
    }
    std::cout << "Done" << std::endl;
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
