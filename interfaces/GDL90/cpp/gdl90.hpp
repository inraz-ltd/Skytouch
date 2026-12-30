// GDL90 messages as SkyTouch reads them. C++17, nothing else needed: take this file into your own program.
//
// The frame, the Heartbeat, the Ownship and the Traffic Report: GDL 90 Data Interface Specification, 560-1058-00 Rev A.
// AHRS: https://www.foreflight.com/connect/spec/ . Drawing (id 0x60): https://skytouch.app/external-interfaces#drawing
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

namespace gdl90 {

using Bytes = std::vector<uint8_t>;         // one frame = one datagram

enum MessageId : uint8_t { Heartbeat = 0x00, Ownship = 0x0A, Traffic = 0x14, Drawing = 0x60, ForeFlight = 0x65 };

inline uint16_t fcs(const Bytes& data) {
    uint16_t crc = 0;
    for (uint8_t b : data) {
        uint16_t t = crc & 0xFF00;
        for (int i = 0; i < 8; i++) t = static_cast<uint16_t>((t << 1) ^ (t & 0x8000 ? 0x1021 : 0));
        crc = static_cast<uint16_t>(t ^ (crc << 8) ^ b);
    }
    return crc;
}

inline uint32_t crc32(const std::string& data) {            // as in zip and PNG
    uint32_t crc = 0xFFFFFFFF;
    for (unsigned char b : data) {
        crc ^= b;
        for (int i = 0; i < 8; i++) crc = (crc >> 1) ^ (crc & 1 ? 0xEDB88320u : 0);
    }
    return ~crc;
}

inline long roundedTo(double v) { return std::lrint(v); }

inline void big(Bytes& to, uint32_t value, int bytes) { for (int i = bytes - 1; i >= 0; i--) to.push_back(static_cast<uint8_t>(value >> (8 * i))); }

// message: its id and data
inline Bytes frame(Bytes message) {
    const uint16_t check = fcs(message);
    message.push_back(static_cast<uint8_t>(check & 0xFF));      // low byte first
    message.push_back(static_cast<uint8_t>(check >> 8));
    Bytes out{0x7E};
    for (uint8_t b : message) {
        if (b == 0x7D || b == 0x7E) { out.push_back(0x7D); out.push_back(b ^ 0x20); }
        else out.push_back(b);
    }
    out.push_back(0x7E);
    return out;
}

// once a second. utcSeconds: of the day
inline Bytes heartbeat(uint32_t utcSeconds) {
    return frame({Heartbeat, 0x81, static_cast<uint8_t>(0x01 | ((utcSeconds >> 16) & 1) << 7),
                  static_cast<uint8_t>(utcSeconds & 0xFF), static_cast<uint8_t>((utcSeconds >> 8) & 0xFF), 0, 0});
}

struct Aircraft {
    uint32_t address = 0;                   // 24 bits
    double lat = 0, lng = 0;                // degrees
    std::optional<double> altFt;            // none = not known
    std::optional<double> speedKt;
    double trackDeg = 0;                    // true
    double verticalFpm = 0;
    std::string callsign;                   // at most 8: A-Z, 0-9
    uint8_t emitter = 1;                    // 1 = light
    bool airborne = true;
};

// kind Ownship: the aircraft itself, once a second at least; kind Traffic: another one
inline Bytes report(MessageId kind, const Aircraft& a) {
    auto angle = [](double deg) { return static_cast<uint32_t>(roundedTo(deg * 0x800000 / 180)) & 0xFFFFFF; };
    const uint32_t altitude = a.altFt ? static_cast<uint32_t>(std::clamp(roundedTo((*a.altFt + 1000) / 25), 0L, 0xFFEL)) : 0xFFF;
    const uint32_t speed = a.speedKt ? static_cast<uint32_t>(std::clamp(roundedTo(*a.speedKt), 0L, 0xFFEL)) : 0xFFF;
    const uint32_t climb = static_cast<uint32_t>(std::clamp(roundedTo(a.verticalFpm / 64), -510L, 510L)) & 0xFFF;
    Bytes m{kind, 0};
    big(m, a.address, 3);
    big(m, angle(a.lat), 3);
    big(m, angle(a.lng), 3);
    big(m, altitude << 4 | (a.airborne ? 8 : 0) | 1, 2);        // 1: a true track
    m.push_back(0xAA);                                          // how exact the position is: NIC 10, NACp 10
    big(m, speed << 12 | climb, 3);
    m.push_back(static_cast<uint8_t>(roundedTo(a.trackDeg * 256 / 360)));
    m.push_back(a.emitter);
    for (size_t i = 0; i < 8; i++) {
        const char c = i < a.callsign.size() ? a.callsign[i] : ' ';
        m.push_back(static_cast<uint8_t>(c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c));
    }
    m.push_back(0);
    return frame(std::move(m));
}

// ForeFlight AHRS, 5 times a second; none = not known
inline Bytes ahrs(std::optional<double> roll, std::optional<double> pitch, std::optional<double> headingTrue,
                  std::optional<double> iasKt = {}, std::optional<double> tasKt = {}) {
    auto tenth = [](std::optional<double> v) { return static_cast<uint32_t>(v ? roundedTo(*v * 10) : 0x7FFF); };
    auto speed = [](std::optional<double> v) { return static_cast<uint32_t>(v ? roundedTo(*v) : 0xFFFF); };
    uint32_t heading = 0xFFFF;
    if (headingTrue) heading = static_cast<uint32_t>(roundedTo((*headingTrue - 360 * std::floor(*headingTrue / 360)) * 10)) % 3600;
    Bytes m{ForeFlight, 1};
    for (uint32_t v : {tenth(roll), tenth(pitch), heading, speed(iasKt), speed(tasKt)}) big(m, v, 2);
    return frame(std::move(m));
}

// The frames of a drawing. json: the "draw" command or a list of them, UTF-8; the same number while the text is the same
inline std::vector<Bytes> drawing(const std::string& json, uint16_t number) {
    const size_t part = 1024, count = std::max<size_t>(1, (json.size() + part - 1) / part);
    std::vector<Bytes> frames;
    for (size_t i = 0; i < count; i++) {
        Bytes m{Drawing, 1, 1};
        big(m, number, 2);
        big(m, static_cast<uint32_t>(i), 2);
        big(m, static_cast<uint32_t>(count), 2);
        big(m, crc32(json), 4);                                 // of the whole text, in each part
        const std::string piece = json.substr(i * part, part);
        m.insert(m.end(), piece.begin(), piece.end());
        frames.push_back(frame(std::move(m)));
    }
    return frames;
}

// -- reading -------------------------------------------------------------------------------------------------------------
// the message in a datagram, without its FCS; none: "wrong" says why
inline std::optional<Bytes> unframe(const Bytes& datagram, std::string& wrong) {
    if (datagram.size() < 5 || datagram.front() != 0x7E || datagram.back() != 0x7E) { wrong = "a datagram is one message between two flag bytes 0x7E"; return {}; }
    if (std::find(datagram.begin() + 1, datagram.end() - 1, 0x7E) != datagram.end() - 1) { wrong = "more than one message in the datagram: SkyTouch reads one message in each"; return {}; }
    Bytes out;
    for (size_t i = 1; i + 1 < datagram.size(); i++) {
        if (datagram[i] != 0x7D) { out.push_back(datagram[i]); continue; }
        i++;
        if (datagram[i] != 0x5D && datagram[i] != 0x5E) { wrong = "byte stuffing: after 0x7D only 0x5D or 0x5E"; return {}; }
        out.push_back(datagram[i] ^ 0x20);
    }
    if (out.size() < 3) { wrong = "an empty message"; return {}; }
    const unsigned said = out[out.size() - 2] | out[out.size() - 1] << 8;
    out.resize(out.size() - 2);
    const unsigned right = fcs(out);
    if (said != right) {
        char text[80];
        std::snprintf(text, sizeof text, "FCS 0x%04X, it must be 0x%04X (low byte first)", said, right);
        wrong = text;
        return {};
    }
    return out;
}

inline uint32_t bigAt(const Bytes& m, size_t at, size_t bytes) { uint32_t v = 0; for (size_t i = 0; i < bytes; i++) v = v << 8 | m[at + i]; return v; }

// an Ownship or Traffic Report: 28 bytes. trackKind: 1 = true track, 2 magnetic heading, 3 true heading, 0 none
inline Aircraft readReport(const Bytes& m, int& trackKind) {
    auto angle = [&](size_t at) { const uint32_t v = bigAt(m, at, 3); return (v & 0x800000 ? static_cast<double>(v) - 0x1000000 : static_cast<double>(v)) * 180 / 0x800000; };
    Aircraft a;
    a.address = bigAt(m, 2, 3);
    a.lat = angle(5);
    a.lng = angle(8);
    const uint32_t altitude = bigAt(m, 11, 2) >> 4, speed = bigAt(m, 14, 2) >> 4;
    if (altitude != 0xFFF) a.altFt = static_cast<double>(altitude) * 25 - 1000;
    if (speed != 0xFFF) a.speedKt = speed;
    trackKind = m[12] & 3;
    a.airborne = (m[12] & 8) != 0;
    a.trackDeg = m[17] * 360 / 256.0;
    a.emitter = m[18];
    for (size_t i = 19; i < 27; i++) a.callsign += m[i] >= 32 && m[i] < 127 ? static_cast<char>(m[i]) : '?';
    a.callsign.erase(0, std::min(a.callsign.find_first_not_of(' '), a.callsign.size()));
    a.callsign.erase(a.callsign.find_last_not_of(' ') + 1);
    return a;
}

struct Attitude {
    std::optional<double> roll, pitch, heading;
    bool magnetic = false;
};

inline Attitude readAhrs(const Bytes& m) {                  // 12 bytes
    auto tenths = [&](size_t at) { const uint32_t v = bigAt(m, at, 2); return v == 0x7FFF ? std::optional<double>() : static_cast<int16_t>(v) / 10.0; };
    Attitude a;
    a.roll = tenths(2);
    a.pitch = tenths(4);
    const uint32_t heading = bigAt(m, 6, 2);
    if (heading != 0xFFFF) { a.heading = (heading & 0x7FFF) / 10.0; a.magnetic = (heading & 0x8000) != 0; }
    return a;
}

}  // namespace gdl90
