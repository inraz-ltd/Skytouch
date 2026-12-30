// Tester of GDL90 senders: listens in the place of SkyTouch and says what is wrong with what comes.
// https://skytouch.app/external-interfaces#gdl90
#include "../../Common/cpp/skytouch.hpp"
#include "gdl90.hpp"

#include <iostream>

using skytouch::Json;
using skytouch::format;
using skytouch::show;

static const char* usage =
    "  gdl90_tester [--port 4000] [--seconds 30] [--verbose]\n\n"
    "SkyTouch on the same computer has port 4000 already: close it, or use another port here and in your sender. The tester announces\n"
    "itself on UDP 63093 as SkyTouch does. GDL90 has no answers, so a SkyTouch itself is tried with the sample and looked at.\n"
    "Exit code 0: messages came and no fault was found.\n";

static const std::string symbols[] = {"airport", "vor", "dme", "ndb", "waypoint", "ifr", "vfr", "user"};
static const std::string kinds[] = {"polyline", "polygon", "points", "symbol"};
static const uint8_t geoAltitude = 0x0B;

template <size_t N> static bool oneOf(const std::string (&list)[N], const std::string& v) { return std::find(std::begin(list), std::end(list), v) != std::end(list); }
template <size_t N> static std::string joined(const std::string (&list)[N]) {
    std::string out;
    for (auto& v : list) out += (out.empty() ? "" : ", ") + v;
    return out;
}
static bool only(const std::string& v, const std::string& allowed) { return v.find_first_not_of(allowed) == std::string::npos; }
static const std::string digits = "0123456789", lower = "abcdefghijklmnopqrstuvwxyz", upper = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";

class Tester {
public:
    explicit Tester(bool verbose) : verbose_(verbose) {}

    void datagram(const gdl90::Bytes& data, double now) {
        std::string wrong;
        const auto message = gdl90::unframe(data, wrong);
        if (!message) return fault(wrong);
        const gdl90::Bytes& m = *message;
        const uint8_t kind = m[0];
        static const std::map<uint8_t, std::string> names{{gdl90::Heartbeat, "Heartbeat"}, {gdl90::Ownship, "Ownship Report"}, {gdl90::Traffic, "Traffic Report"},
            {geoAltitude, "Geometric Altitude"}, {gdl90::Drawing, "SkyTouch Drawing"}, {gdl90::ForeFlight, "ForeFlight"}};
        static const std::map<uint8_t, size_t> lengths{{gdl90::Heartbeat, 7}, {gdl90::Ownship, 28}, {gdl90::Traffic, 28}, {geoAltitude, 5}};
        const auto known = names.find(kind);
        std::string name = known != names.end() ? known->second : format("id 0x%02X", kind);
        const bool attitude = kind == gdl90::ForeFlight && m.size() > 1 && m[1] == 1;
        if (kind == gdl90::ForeFlight && m.size() > 1) name += m[1] == 0 ? " ID" : attitude ? " AHRS" : format(" sub id %d", m[1]);
        times_[name].push_back(now);
        const auto length = lengths.find(kind);
        if (length != lengths.end() && m.size() != length->second) return fault(name + ": " + std::to_string(m.size()) + " bytes, it has " + std::to_string(length->second));
        if (kind == gdl90::Ownship || kind == gdl90::Traffic) report(name, m, kind == gdl90::Ownship);
        else if (attitude) ahrs(m);
        else if (kind == gdl90::Drawing) part(m, now);
        else if (known == names.end()) hint(name + ": SkyTouch does not use it");
    }

    int end(double seconds) {
        auto r = rate("Ownship Report");
        if (r && *r < 0.8) hint(format("Ownship Report: %.1f a second: 1 or more look better", *r));
        r = rate("ForeFlight AHRS");
        if (r && *r < 4) hint(format("ForeFlight AHRS: %.1f a second: 5 to 10 look smooth", *r));
        for (auto& t : texts_) {
            if (!t.judged) fault(format("Drawing: text number %d: %d of %d parts came", t.number, static_cast<int>(t.parts.size()), t.count));
            double gap = 0;
            for (size_t i = 1; i < t.rounds.size(); i++) gap = std::max(gap, t.rounds[i] - t.rounds[i - 1]);
            if (t.rounds.size() < 2) {
                if (seconds > 10) hint(format("Drawing: text number %d came once: repeat it every 1 to 5 seconds", t.number));
            } else if (gap > t.ttl) fault(format("Drawing: repeated after %.0f s, its ttlSec is %g: it disappears meanwhile", gap, t.ttl));
        }
        std::cout << "\n";
        for (auto& c : times_) {
            r = rate(c.first);
            std::cout << format("%6d  ", static_cast<int>(c.second.size())) << c.first << (r ? format("   %.1f a second", *r) : "") << "\n";
        }
        if (times_.empty()) std::cout << "Nothing came.\n";
        std::cout << faults_ << " faults of " << faultKinds_.size() << " kinds, " << goodTexts_ << " good drawing texts" << std::endl;
        return !times_.empty() && faults_ == 0 ? 0 : 1;
    }

private:
    struct Text {
        int number = 0;
        uint32_t crc = 0;
        int count = 0;
        std::map<int, std::string> parts;
        std::vector<double> rounds;             // when its first part came
        bool judged = false;
        double last = 0, ttl = 60;
    };
    bool verbose_;
    int faults_ = 0, goodTexts_ = 0;
    std::set<std::string> faultKinds_, hintKinds_;
    std::map<std::string, std::vector<double>> times_;
    std::vector<Text> texts_;

    void fault(const std::string& text) {
        faults_++;
        if (faultKinds_.insert(text).second) std::cout << "FAULT  " << text << std::endl;
    }
    void hint(const std::string& text) {
        if (hintKinds_.insert(text).second) std::cout << "hint   " << text << std::endl;
    }
    std::optional<double> rate(const std::string& name) const {
        const auto t = times_.find(name);
        if (t == times_.end() || t->second.size() < 3 || t->second.back() <= t->second.front()) return {};
        return (static_cast<double>(t->second.size()) - 1) / (t->second.back() - t->second.front());
    }

    void report(const std::string& name, const gdl90::Bytes& m, bool own) {
        int trackKind = 0;
        const gdl90::Aircraft a = gdl90::readReport(m, trackKind);
        if (verbose_) {
            auto known = [](std::optional<double> v) { return v ? format("%.0f", *v) : std::string("--"); };
            std::cout << "       " << name << format(" %06X %-8s %.5f %.5f ", a.address, a.callsign.c_str(), a.lat, a.lng) << known(a.altFt) << " ft " << known(a.speedKt) << format(" kt %03.0f", a.trackDeg) << std::endl;
        }
        if (std::fabs(a.lat) > 90) fault(name + format(": latitude %.3f", a.lat));
        if (a.lat == 0 && a.lng == 0) fault(name + ": position 0 N 0 E: send no report without a position");
        if (!a.altFt) hint(name + ": the altitude is \"not known\" (0xFFF): " + (own ? "no altitude and no airspace alerts in SkyTouch" : "SkyTouch warns of this aircraft by its distance alone"));
        if (!a.speedKt) hint(name + ": the speed is \"not known\": SkyTouch takes 0 kt");
        if (trackKind == 0 || trackKind == 2) hint(name + ": the track is not marked as a true track: SkyTouch takes it as one");
        if (!own && a.address == 0) fault(name + ": address 0: aircraft are told apart by it");
    }

    void ahrs(const gdl90::Bytes& m) {
        if (m.size() != 12) return fault("ForeFlight AHRS: " + std::to_string(m.size()) + " bytes, it has 12");
        const gdl90::Attitude a = gdl90::readAhrs(m);
        auto known = [](std::optional<double> v) { return v ? format("%.1f", *v) : std::string("--"); };
        if (verbose_) std::cout << "       AHRS roll " << known(a.roll) << " pitch " << known(a.pitch) << " heading " << known(a.heading) << std::endl;
        auto within = [&](const char* what, std::optional<double> v, double limit) {
            if (v && std::fabs(*v) > limit) fault(format("ForeFlight AHRS: %s %.1f (in tenths of a degree)", what, *v));
        };
        within("roll", a.roll, 180);
        within("pitch", a.pitch, 90);
        within("heading", a.heading, 360);
        if (a.magnetic) hint("ForeFlight AHRS: a magnetic heading: SkyTouch takes it as a true one");
    }

    void part(const gdl90::Bytes& m, double now) {
        if (m.size() < 14) return fault("Drawing: shorter than its 13 byte head and one byte of text");
        const int number = static_cast<int>(gdl90::bigAt(m, 3, 2)), index = static_cast<int>(gdl90::bigAt(m, 5, 2)), count = static_cast<int>(gdl90::bigAt(m, 7, 2));
        const uint32_t crc = gdl90::bigAt(m, 9, 4);
        if (m[1] != 1 || m[2] != 1) return fault(format("Drawing: sub id %d version %d, they are 1 and 1", m[1], m[2]));
        if (count < 1 || count > 512 || index >= count) return fault(format("Drawing: part %d of %d", index, count));
        if (m.size() - 13 > 1024) return fault(format("Drawing: a part of %d bytes, at most 1024", static_cast<int>(m.size() - 13)));
        auto t = std::find_if(texts_.begin(), texts_.end(), [&](const Text& o) { return o.number == number; });
        if (t == texts_.end() || t->crc != crc || t->count != count) {
            if (t != texts_.end() && now - t->last < 30) fault(format("Drawing: text number %d used for another text: a new text needs a new number", number));
            for (auto& o : texts_)
                if (o.crc == crc && o.number != number) { hint("Drawing: the same text comes with a new number: keep the number, then lost parts complete each other"); break; }
            if (t == texts_.end()) t = texts_.insert(texts_.end(), Text());
            *t = Text();
            t->number = number;
            t->crc = crc;
            t->count = count;
        }
        t->last = now;
        if (index == 0) t->rounds.push_back(now);
        t->parts[index] = std::string(m.begin() + 13, m.end());
        if (static_cast<int>(t->parts.size()) < count || t->judged) return;
        t->judged = true;
        std::string all;
        for (auto& p : t->parts) all += p.second;
        const uint32_t right = gdl90::crc32(all);
        if (right != crc) return fault(format("Drawing: CRC-32 0x%08X, the text has 0x%08X", crc, right));
        text(all, *t);
    }

    void text(const std::string& all, Text& t) {
        Json v;
        try {
            v = Json::parse(all);
        } catch (const std::exception& e) {
            return fault(std::string("Drawing: not JSON in UTF-8: ") + e.what());
        }
        const int before = faults_;
        if (v.kind() == Json::Kind::List) for (auto& c : v.items()) command(c, t);
        else command(v, t);
        if (faults_ > before) return;
        goodTexts_++;
        std::cout << "       a good drawing text: " << all.size() << " bytes, " << t.count << " part(s)" << std::endl;
    }

    void command(const Json& c, Text& t) {
        using Kind = Json::Kind;
        if (c.kind() != Kind::Object) return fault("Drawing: a command is a JSON object");
        const std::string what = c["command"].text();
        if (what == "removeAll") return;
        if (what != "draw") return fault("Drawing: command " + show(c["command"]) + ": only draw and removeAll are taken here");
        const Json name = c.has("drawing") ? c["drawing"] : Json("button"), kind = c.has("kind") ? c["kind"] : Json("polyline");
        const std::string label = name.text(show(name)), of = "Drawing \"" + label + "\": ";
        if (name.kind() != Kind::Text || label.empty() || label.size() > 40 || !only(label, upper + lower + digits + "_.-")) fault("Drawing: the name " + show(name) + ": 1 to 40 of A-Z a-z 0-9 _ . -");
        if (!oneOf(kinds, kind.text())) fault(of + "kind " + show(kind) + ": one of " + joined(kinds));
        const std::string color = c["color"].text(), image = c["image"].text();
        if (c.has("color") && (color.size() != 7 || color[0] != '#' || !only(color.substr(1), digits + "abcdefABCDEF"))) fault(of + "color " + show(c["color"]) + ": \"#rrggbb\"");
        auto within = [&](const char* key, double low, double high) {
            const Json& v = c[key];
            if (v && !(v.kind() == Kind::Number && v.number() >= low && v.number() <= high)) fault(of + key + " " + show(v) + format(": %g to %g", low, high));
        };
        within("widthPx", 1, 20);
        within("fillOpacity", 0.05, 1);
        within("sizePx", 8, 128);
        within("ttlSec", 5, 3600);
        t.ttl = std::min(t.ttl, c["ttlSec"].number(t.ttl));
        const Json& filled = c["filled"];
        if (kind.text() != "polygon" && (filled.isTrue() || filled.number() != 0 || !filled.text().empty() || !filled.items().empty() || !filled.members().empty())) hint(of + "filled is for a polygon only");
        const size_t type = image.find(';');
        if (kind.text() == "symbol" && !oneOf(symbols, image) &&
            (image.compare(0, 11, "data:image/") != 0 || type == std::string::npos || type == 11 || !only(image.substr(11, type - 11), lower + "+.-") || image.compare(type, 8, ";base64,") != 0))
            fault(of + "image: one of " + joined(symbols) + ", or a base64 data:image URL");
        const Json& points = c["points"];
        if (points.kind() != Kind::List || points.items().size() > 10000) return fault(of + "points: a list of at most 10,000");
        for (size_t i = 0; i < points.items().size(); i++) {
            const Json& p = points.items()[i];
            if (!p) continue;                       // null: the line ends here, another one begins
            const auto& q = p.items();
            auto angle = [&](size_t n, double limit) { return q[n].kind() == Kind::Number && std::fabs(q[n].number()) <= limit; };
            if (q.size() < 2 || q.size() > 4 || !angle(0, 90) || !angle(1, 180) || (q.size() > 2 && q[2] && q[2].kind() != Kind::Number) || (q.size() > 3 && q[3].kind() != Kind::Text))
                return fault(of + "point " + std::to_string(i) + ": [lat, lng, altitude in feet or null, \"label\"]");
        }
    }
};

static int run(int argc, char** argv) {
    const skytouch::Arguments a(argc, argv, {"--port", "--seconds"}, {"--verbose"});
    if (!a.word(0).empty()) throw std::invalid_argument("not known: " + a.word(0));
    const int port = a.number("--port", 4000);
    const double seconds = a.seconds(30);
    skytouch::startTester();
    skytouch::startSockets();
    const skytouch::socket_t s = socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in here{};
    here.sin_family = AF_INET;
    here.sin_port = htons(static_cast<uint16_t>(port));
    if (bind(s, reinterpret_cast<sockaddr*>(&here), sizeof here) != 0)
        throw std::runtime_error("UDP port " + std::to_string(port) + " is taken (a SkyTouch on this computer?): " + skytouch::socketErrorText(skytouch::lastSocketError()));
    std::cout << "Listening on UDP port " << port << format(" for %g seconds", seconds) << std::endl;

    Tester tester(a.get("--verbose") != nullptr);
    skytouch::Announcer announcer;
    const auto start = skytouch::Clock::now();
    auto now = [&] { return std::chrono::duration<double>(skytouch::Clock::now() - start).count(); };
    double told = -9;
    gdl90::Bytes data(65536);
    while (now() < seconds && !skytouch::stopped) {
        if (now() - told > 5) {
            told = now();
            announcer.tell(Json::object({{"App", "Skytouch"}, {"GDL90", Json::object({{"port", port}})}}));
        }
        if (!skytouch::waitFor(s, 0.5)) continue;
        const auto n = recvfrom(s, reinterpret_cast<char*>(data.data()), static_cast<int>(data.size()), 0, nullptr, nullptr);
        if (n >= 0) tester.datagram(gdl90::Bytes(data.begin(), data.begin() + n), now());
    }
    skytouch::closeSocket(s);
    return tester.end(now());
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
