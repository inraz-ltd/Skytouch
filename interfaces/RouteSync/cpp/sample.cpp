// Sample: sends a route to SkyTouch. https://skytouch.app/external-interfaces#route
#include "route_sync.hpp"

#include <fstream>
#include <iostream>
#include <iterator>

using skytouch::Json;

static const char* usage =
    "  route_sample find                                       the SkyTouch devices in this network\n"
    "  route_sample send [samples/route.json] [--host 192.168.1.20] [--port 14000] [--https SHA256] [--automatic | --ask]\n"
    "               [--break-at BYTES]                         breaks the connection there and goes on (to try it)\n\n"
    "Without a file it sends the route made in sampleRoute(). Without --host the device is found by its announcement.\n";

// how your program makes a route
static Json sampleRoute() {
    return Json::object({
        {"icd", "skytouch.route"},
        {"version", 1},
        {"sender", Json::object({{"name", "C++ sample"}})},
        {"name", "Haifa - Ben Gurion"},
        {"overwrite", "ask"},                                                               // or "automatic"
        {"cruiseAltFt", 3000},
        {"flightRules", "V"},
        {"waypoints", Json::list({
            Json::object({{"name", "LLHA"}, {"altFt", nullptr}, {"symbol", ""}}),           // null: the cruise altitude; "": SkyTouch chooses the symbol
            Json::object({{"name", "GALIM"}, {"altFt", 2000}, {"speedKt", 100}, {"symbol", ""}}),
            Json::object({{"name", "PHOTO 1"}, {"lat", 32.52}, {"lng", 34.86}, {"altFt", 2500}, {"speedKt", 90}, {"symbol", "user"}}),
            Json::object({{"lat", 32.3}, {"lng", 34.8}, {"altFt", 3000}, {"symbol", nullptr}}),      // null: no symbol
            Json::object({{"name", "LLBG"}, {"altFt", nullptr}, {"symbol", ""}}),
        })},
    });
}

static int run(int argc, char** argv) {
    const skytouch::Arguments a(argc, argv, {"--host", "--port", "--https", "--break-at"}, {"--automatic", "--ask"});
    if (a.word(0) == "find") {
        for (const auto& d : skytouch::find("", false)) std::cout << d.address << " " << d.said.str() << std::endl;
        return 0;
    }
    if (a.word(0) != "send") throw std::invalid_argument("find or send");

    Json route = sampleRoute();
    if (!a.word(1).empty()) {
        std::ifstream file(a.word(1), std::ios::binary);
        if (!file) throw std::runtime_error("No file " + a.word(1));
        route = Json::parse(std::string(std::istreambuf_iterator<char>(file), {}));
    }
    if (a.get("--automatic")) route.set("overwrite", "automatic");
    if (a.get("--ask")) route.set("overwrite", "ask");

    routesync::Target to;
    to.host = a.text("--host", "");
    to.certificateSha256 = a.text("--https", "");
    const std::string kind = to.certificateSha256.empty() ? "http" : "https";
    to.port = kind == "http" ? 14000 : 14443;
    if (to.host.empty()) {
        const auto devices = skytouch::find("RouteSync", false);
        if (devices.empty()) throw std::runtime_error("No SkyTouch that receives routes found in this network: give --host");
        const Json& sync = devices[0].said["RouteSync"];
        to.host = devices[0].address;
        to.port = static_cast<int>(sync[kind].number(to.port));
        to.path = sync["path"].text(to.path);
        for (size_t i = 1; i < devices.size(); i++) std::cout << "Also found: " << devices[i].address << " " << devices[i].said["RouteSync"].str() << std::endl;
    }
    to.port = a.number("--port", to.port);
    std::cout << "To " << to.host << ", port " << to.port << std::endl;

    const size_t breakAt = a.get("--break-at") ? static_cast<size_t>(a.number("--break-at", 0)) : std::string::npos;
    const Json result = routesync::sendRoute(route.str(), to, [](const std::string& text) { std::cout << "  " << text << std::endl; }, breakAt);
    std::cout << result.str() << std::endl;
    return result["state"].text() == "loaded" ? 0 : 1;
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
