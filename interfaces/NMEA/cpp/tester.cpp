// Tester of NMEA 0183 receivers: reads one as SkyTouch does and says which fixes SkyTouch gets.
// https://skytouch.app/external-interfaces#gps
#include "../../Common/cpp/skytouch.hpp"
#include "serialport.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>

using skytouch::format;

static const char* usage =
    "  nmea_tester COM3 [--baud 9600] [--seconds 20]       a serial port (Linux: /dev/ttyUSB0)\n"
    "  nmea_tester COM3 --baud auto                        tries the baud rates SkyTouch has, one after the other\n"
    "  nmea_tester samples/gn.nmea                         a recorded text file\n\n"
    "SkyTouch must not be connected to the port meanwhile. Exit code 0: fixes came and no fault was found.\n";

static std::string trimmed(const std::string& s) {
    const char* blank = " \t\r\n\v\f";
    const size_t first = s.find_first_not_of(blank);
    return first == std::string::npos ? "" : s.substr(first, s.find_last_not_of(blank) - first + 1);
}
static std::string upper(std::string s) {
    for (char& c : s) if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 32);
    return s;
}

// what a wrong baud rate makes is no text
static std::string shown(std::string s) {
    for (char& c : s) if (c < ' ' || c > '~') c = '?';
    return s;
}

// digits, a sign, one decimal point: nothing else is a number here
static std::optional<double> number(const std::string& field) {
    const std::string s = trimmed(field);
    size_t digits = 0, points = 0;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] >= '0' && s[i] <= '9') digits++;
        else if (s[i] == '.') points++;
        else if (i > 0 || (s[i] != '+' && s[i] != '-')) return {};
    }
    if (digits == 0 || points > 1) return {};
    std::istringstream in(s);
    in.imbue(std::locale::classic());
    double v = 0;
    in >> v;
    return v;
}

static std::optional<double> degrees(const std::string& field, const std::string& letter, const char* plus, const char* minus, double limit) {
    const auto v = number(field);
    const std::string l = upper(letter);
    if (!v || *v < 0 || (l != plus && l != minus)) return {};
    const double minutes = std::fmod(*v, 100), d = std::floor(*v / 100) + minutes / 60;
    if (minutes >= 60 || d > limit) return {};
    return l == minus ? -d : d;
}

static std::optional<double> secondsOf(const std::string& field) {
    const auto v = number(field);
    if (!v || trimmed(field).size() < 6) return {};
    const double h = std::floor(*v / 10000), m = std::fmod(std::floor(*v / 100), 100), s = std::nearbyint(std::fmod(*v, 100) * 1000) / 1000;
    if (*v < 0 || h > 23 || m > 59 || s >= 61) return {};
    return h * 3600 + m * 60 + s;
}

class Reader {
public:
    explicit Reader(bool verbose = true) : verbose_(verbose) {}
    size_t bytes = 0;
    int good = 0;

    void feed(const std::string& data) {
        bytes += data.size();
        for (char c : data) {
            if (c == '$') {
                if (inside_ && !line_.empty()) fault("a sentence without its end (CR LF)");
                line_.clear();
                inside_ = true;
            }
            if (!inside_) continue;
            if (c == '\r' || c == '\n') {
                inside_ = false;
                sentence(line_);
                line_.clear();
            } else if (line_.size() < 200) line_ += c;
            else {
                inside_ = false;
                line_.clear();
                fault("a sentence longer than 200 characters");
            }
        }
    }

    int end() {
        show(true);
        std::cout << "\n";
        bool rmc = false;
        for (auto& c : count_) {
            const std::string talker = c.first.substr(1, 2), kind = c.first.substr(3);
            const bool used = (talker == "GP" || talker == "GN") && (kind == "RMC" || kind == "GGA");
            rmc = rmc || kind == "RMC";
            std::cout << format("%6d  ", c.second) << shown(c.first) << (used ? "   used" : "") << "\n";
        }
        if (bytes == 0) std::cout << "Nothing came: the receiver, the port, the cable?\n";
        else if (good == 0) std::cout << bytes << " bytes came and no NMEA sentence: another baud rate? Try --baud auto\n";
        else if (!rmc) fault("no RMC sentence: SkyTouch gets no position. Switch RMC on in the receiver");
        else if (fixes_ > 0 && withAltitude_ == 0) fault("no altitude: no GGA with the same time as the RMC. Switch GGA on in the receiver");
        std::cout << fixes_ << " fixes (" << withAltitude_ << " with altitude), " << noFix_ << " times no position, " << faults_ << " faults" << std::endl;
        return fixes_ > 0 && faults_ == 0 ? 0 : 1;
    }

private:
    struct Rmc {
        double time, lat, lng;
        std::optional<double> speed, course;
        std::string date;
    };
    bool verbose_, inside_ = false;
    std::string line_;
    std::map<std::string, int> count_;
    std::set<std::string> faultKinds_;
    int faults_ = 0, fixes_ = 0, noFix_ = 0, withAltitude_ = 0;
    std::optional<double> ggaTime_, ggaAltitude_;
    std::optional<Rmc> rmc_;

    void fault(const std::string& said) {
        const std::string text = shown(said);
        faults_++;
        if (faultKinds_.insert(text).second && verbose_) std::cout << "FAULT  " << text << std::endl;
    }

    void sentence(std::string s) {
        const size_t star = s.rfind('*');
        if (star != std::string::npos) {
            std::string said = upper(trimmed(s.substr(star + 1)));
            s.resize(star);
            unsigned right = 0;
            for (size_t i = 1; i < s.size(); i++) right ^= static_cast<unsigned char>(s[i]);
            if (said.size() < 2) said.insert(0, 2 - said.size(), '0');
            if (said != format("%02X", right)) return fault("a wrong checksum: SkyTouch drops the sentence");
        }
        std::vector<std::string> f;
        for (size_t at = 0;;) {
            const size_t comma = s.find(',', at);
            f.push_back(s.substr(at, comma - at));
            if (comma == std::string::npos) break;
            at = comma + 1;
        }
        if (f[0].size() != 6) return;
        good++;
        count_[f[0]]++;
        const std::string talker = upper(f[0].substr(1, 2)), kind = upper(f[0].substr(3));
        if (kind != "RMC" && kind != "GGA") return;
        if (talker != "GP" && talker != "GN") return fault(f[0] + ": SkyTouch reads $GP and $GN: set the receiver to one of them");
        if (f.size() < (kind == "RMC" ? 10u : 11u)) return fault(f[0] + ": only " + std::to_string(f.size() - 1) + " fields");
        const auto time = secondsOf(f[1]);
        if (kind == "GGA") {
            if (!time) return;
            const std::string quality = trimmed(f[6]);
            ggaTime_ = time;
            ggaAltitude_ = quality != "" && quality != "0" && upper(trimmed(f[10])) == "M" ? number(f[9]) : std::nullopt;
            return show(false);
        }
        show(true);
        const auto lat = degrees(f[3], trimmed(f[4]), "N", "S", 90), lng = degrees(f[5], trimmed(f[6]), "E", "W", 180);
        const bool valid = upper(trimmed(f[2])) == "A";
        if (!valid || !lat || !lng || !time) {
            if (valid) fault(f[0] + ": says it has a position, but the time or the position can not be read: " + s);
            noFix_++;
            return;
        }
        rmc_ = Rmc{*time, *lat, *lng, number(f[7]), number(f[8]), f[9]};
        show(!ggaTime_);            // no GGA so far: SkyTouch does not wait for one
    }

    // the RMC with its GGA; now: another one came, it goes without
    void show(bool now) {
        if (!rmc_ || !(now || ggaTime_ == rmc_->time)) return;
        const Rmc r = *rmc_;
        const bool known = ggaTime_ == r.time && ggaAltitude_;
        const double feet = known ? *ggaAltitude_ / 0.3048 : 0;
        rmc_.reset();
        fixes_++;
        if (known) withAltitude_++;
        if (!verbose_ || (fixes_ > 5 && fixes_ % 10 != 0)) return;
        const int whole = static_cast<int>(r.time);
        std::cout << format("fix    %02d:%02d:%05.2fZ ", whole / 3600, whole / 60 % 60, std::fmod(r.time, 60)) << (r.date.empty() ? "(no date)" : r.date) << format("  %.6f %.6f  ", r.lat, r.lng)
                  << (known ? format("%.0f ft", feet) : "no altitude") << "  " << (r.speed ? format("%.1f kt", *r.speed) : "no speed") << "  "
                  << (r.course ? format("%03.0f", *r.course) : "no track") << std::endl;
    }
};

static Reader readPort(const std::string& name, int baud, double seconds, bool verbose = true) {
    SerialPort port(name, baud);
    Reader reader(verbose);
    bool first = true;
    const auto end = skytouch::Clock::now() + skytouch::milliseconds(seconds);
    while (skytouch::Clock::now() < end && !skytouch::stopped) {
        std::string data = port.read();
        if (first && !data.empty()) {               // we come in the middle of a sentence
            first = false;
            data.erase(0, std::min(data.find('$'), data.size()));
        }
        reader.feed(data);
    }
    return reader;
}

static int run(int argc, char** argv) {
    const skytouch::Arguments a(argc, argv, {"--baud", "--seconds"}, {});
    const std::string source = a.word(0);
    if (source.empty()) throw std::invalid_argument("a serial port or a file");
    skytouch::startTester();
    if (std::filesystem::is_regular_file(source)) {
        std::ifstream file(source, std::ios::binary);
        Reader r;
        r.feed(std::string(std::istreambuf_iterator<char>(file), {}));
        return r.end();
    }
    int baud = 0;
    if (a.text("--baud", "") == "auto") {
        for (int b : {9600, 4800, 38400, 115200, 19200, 57600, 230400, 460800}) {
            const Reader r = readPort(source, b, 2.5, false);
            std::cout << format("%6d baud: %d bytes, %d good sentences", b, static_cast<int>(r.bytes), r.good) << std::endl;
            if (r.good > 0) { baud = b; break; }
            if (skytouch::stopped) return 1;
        }
        if (baud == 0) { std::cout << "No NMEA at any baud rate" << std::endl; return 1; }
    } else baud = a.number("--baud", 9600);
    return readPort(source, baud, a.seconds(20)).end();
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
