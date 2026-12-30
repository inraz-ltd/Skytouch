// What the C++ samples share: JSON, UDP, the SkyTouch devices in the network, the command line. C++17, no libraries.
#pragma once
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <netdb.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif
#include <algorithm>
#include <chrono>
#include <clocale>
#include <cmath>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <limits>
#include <locale>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace skytouch {

// -- text ----------------------------------------------------------------------------------------------------------------
// the characters of a UTF-8 text; throws when it is not one
inline std::u32string codePoints(const std::string& s) {
    std::u32string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        const int more = c < 0x80 ? 0 : c >= 0xC2 && c < 0xE0 ? 1 : c >= 0xE0 && c < 0xF0 ? 2 : c >= 0xF0 && c < 0xF5 ? 3 : -1;
        char32_t v = more == 1 ? c & 0x1F : more == 2 ? c & 0x0F : more == 3 ? c & 0x07 : c;
        bool good = more >= 0 && i + static_cast<size_t>(more) < s.size();
        for (int n = 1; good && n <= more; n++) {
            const unsigned char d = static_cast<unsigned char>(s[i + static_cast<size_t>(n)]);
            good = (d & 0xC0) == 0x80;
            v = v << 6 | (d & 0x3F);
        }
        if (!good || (more == 2 && (v < 0x800 || (v >= 0xD800 && v < 0xE000))) || (more == 3 && (v < 0x10000 || v > 0x10FFFF)))
            throw std::runtime_error("not UTF-8, at byte " + std::to_string(i));
        out += v;
        i += static_cast<size_t>(more) + 1;
    }
    return out;
}

inline void appendUtf8(std::string& out, char32_t u) {
    if (u < 0x80) out += static_cast<char>(u);
    else if (u < 0x800) { out += static_cast<char>(0xC0 | u >> 6); out += static_cast<char>(0x80 | (u & 63)); }
    else if (u < 0x10000) { out += static_cast<char>(0xE0 | u >> 12); out += static_cast<char>(0x80 | (u >> 6 & 63)); out += static_cast<char>(0x80 | (u & 63)); }
    else { out += static_cast<char>(0xF0 | u >> 18); out += static_cast<char>(0x80 | (u >> 12 & 63)); out += static_cast<char>(0x80 | (u >> 6 & 63)); out += static_cast<char>(0x80 | (u & 63)); }
}

// printf, always with a decimal point and never the user's comma
template <class... Values> std::string format(const char* how, Values... values) {
    char out[512];
    const int n = std::snprintf(out, sizeof out, how, values...);
    std::string text(out, static_cast<size_t>(std::min(std::max(n, 0), static_cast<int>(sizeof out) - 1)));
    const std::string comma = std::localeconv()->decimal_point;
    if (comma != ".")
        for (size_t at = 0; (at = text.find(comma, at)) != std::string::npos; at++) text.replace(at, comma.size(), ".");
    return text;
}

// -- JSON ----------------------------------------------------------------------------------------------------------------
// Small on purpose. Has your program a JSON library already? Use that one.
class Json {
public:
    enum class Kind { Null, Bool, Number, Text, List, Object };

    Json(std::nullptr_t = nullptr) {}
    Json(bool v) : kind_(Kind::Bool), number_(v ? 1 : 0) {}
    Json(int v) : kind_(Kind::Number), number_(v) {}
    Json(double v) : kind_(Kind::Number), number_(v) {}
    Json(const char* v) : kind_(Kind::Text), text_(v) {}
    Json(std::string v) : kind_(Kind::Text), text_(std::move(v)) {}         // UTF-8
    static Json list(std::vector<Json> v = {}) { Json j; j.kind_ = Kind::List; j.items_ = std::move(v); return j; }
    static Json object(std::initializer_list<std::pair<std::string, Json>> v = {}) { Json j; j.kind_ = Kind::Object; j.members_.assign(v.begin(), v.end()); return j; }

    Kind kind() const { return kind_; }
    explicit operator bool() const { return kind_ != Kind::Null; }          // is there anything
    std::string text(const std::string& otherwise = "") const { return kind_ == Kind::Text ? text_ : otherwise; }
    double number(double otherwise = 0) const { return kind_ == Kind::Number ? number_ : otherwise; }
    const std::vector<Json>& items() const { return items_; }

    // a member; null when there is none
    const Json& operator[](const std::string& name) const {
        static const Json none;
        for (auto& m : members_)
            if (m.first == name) return m.second;
        return none;
    }
    bool has(const std::string& name) const { for (auto& m : members_) if (m.first == name) return true; return false; }       // also null
    bool isTrue() const { return kind_ == Kind::Bool && number_ != 0; }
    void set(const std::string& name, Json value) {
        for (auto& m : members_)
            if (m.first == name) { m.second = std::move(value); return; }
        members_.emplace_back(name, std::move(value));
    }
    void add(Json value) { items_.push_back(std::move(value)); }

    std::string str() const {
        std::ostringstream out;
        out.imbue(std::locale::classic());          // never a decimal comma, whatever the user's language
        out.precision(std::numeric_limits<double>::max_digits10 - 2);
        write(out);
        return out.str();
    }
    const std::vector<std::pair<std::string, Json>>& members() const { return members_; }

    // once: a key that comes twice is an error (else the last one counts)
    static Json parse(const std::string& s, bool once = false) {
        codePoints(s);              // throws when it is not UTF-8
        Reader r{s, 0, once};
        Json j = r.value(0);
        r.space();
        if (r.i != s.size()) r.bad();
        return j;
    }

private:
    Kind kind_ = Kind::Null;
    double number_ = 0;
    std::string text_;
    std::vector<Json> items_;
    std::vector<std::pair<std::string, Json>> members_;         // in the order they were given

    static void quote(std::ostream& out, const std::string& s) {
        out << '"';
        for (unsigned char c : s) {
            const size_t known = std::string("\b\t\n\f\r").find(static_cast<char>(c));
            if (c == '"' || c == '\\') out << '\\' << c;
            else if (known != std::string::npos) out << '\\' << "btnfr"[known];
            else if (c < 0x20) out << "\\u00" << "0123456789abcdef"[c >> 4] << "0123456789abcdef"[c & 15];
            else out << c;
        }
        out << '"';
    }
    void write(std::ostream& out) const {
        const char* comma = "";
        switch (kind_) {
        case Kind::Null: out << "null"; break;
        case Kind::Bool: out << (number_ != 0 ? "true" : "false"); break;
        case Kind::Number:
            if (std::isfinite(number_)) out << number_; else out << "null";     // JSON has no NaN
            break;
        case Kind::Text: quote(out, text_); break;
        case Kind::List:
            out << '[';
            for (auto& v : items_) { out << comma; v.write(out); comma = ","; }
            out << ']';
            break;
        case Kind::Object:
            out << '{';
            for (auto& m : members_) { out << comma; quote(out, m.first); out << ':'; m.second.write(out); comma = ","; }
            out << '}';
            break;
        }
    }

    struct Reader {
        const std::string& s;
        size_t i;
        bool once;
        [[noreturn]] void bad() const { throw std::runtime_error("not JSON, at character " + std::to_string(i)); }
        void space() { while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) i++; }
        bool take(char c) { space(); if (i < s.size() && s[i] == c) { i++; return true; } return false; }
        bool word(const char* w) { const size_t n = std::string(w).size(); if (s.compare(i, n, w) != 0) return false; i += n; return true; }

        Json value(int depth) {
            if (depth > 64) bad();
            space();
            if (i >= s.size()) bad();
            if (s[i] == '"') return Json(text());
            if (word("null")) return Json();
            if (word("true")) return Json(true);
            if (word("false")) return Json(false);
            if (take('[')) {
                Json j = list();
                if (take(']')) return j;
                do j.add(value(depth + 1)); while (take(','));
                if (!take(']')) bad();
                return j;
            }
            if (take('{')) {
                Json j = object();
                if (take('}')) return j;
                do {
                    space();
                    if (i >= s.size() || s[i] != '"') bad();
                    std::string name = text();
                    if (!take(':')) bad();
                    if (once)
                        for (auto& m : j.members_)
                            if (m.first == name) throw std::runtime_error("the key \"" + name + "\" comes twice");
                    j.set(name, value(depth + 1));
                } while (take(','));
                if (!take('}')) bad();
                return j;
            }
            const size_t from = i;
            auto digits = [&] { const size_t first = i; while (i < s.size() && s[i] >= '0' && s[i] <= '9') i++; if (i == first) bad(); return i - first; };
            if (s[i] == '-') i++;
            const size_t whole = i;
            if (digits() > 1 && s[whole] == '0') { i = whole; bad(); }          // 01
            if (i < s.size() && s[i] == '.') { i++; digits(); }
            if (i < s.size() && (s[i] | 0x20) == 'e') { i++; if (i < s.size() && (s[i] == '+' || s[i] == '-')) i++; digits(); }
            std::istringstream in(s.substr(from, i - from));
            in.imbue(std::locale::classic());
            double number;
            if (!(in >> number) && std::fabs(number) > 1) number = std::copysign(std::numeric_limits<double>::infinity(), number);      // 1e999
            return Json(number);
        }
        unsigned hex4() {
            unsigned v = 0;
            for (int n = 0; n < 4; n++, i++) {
                const size_t digit = i < s.size() ? std::string("0123456789abcdef").find(static_cast<char>(s[i] | 0x20)) : std::string::npos;
                if (digit == std::string::npos) bad();
                v = v * 16 + static_cast<unsigned>(digit);
            }
            return v;
        }
        std::string text() {
            std::string out;
            for (i++;;) {
                if (i >= s.size()) bad();
                char c = s[i++];
                if (c == '"') return out;
                if (static_cast<unsigned char>(c) < 0x20) { i--; bad(); }
                if (c != '\\') { out += c; continue; }
                if (i >= s.size()) bad();
                c = s[i++];
                switch (c) {
                case 'n': out += '\n'; break;
                case 't': out += '\t'; break;
                case 'r': out += '\r'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'u': {
                    unsigned u = hex4();
                    if (u >= 0xD800 && u < 0xE000) {            // one character in two halves
                        const unsigned low = u < 0xDC00 && word("\\u") ? hex4() : 0;
                        if (low < 0xDC00 || low > 0xDFFF) bad();
                        u = 0x10000 + ((u - 0xD800) << 10) + (low - 0xDC00);
                    }
                    appendUtf8(out, u);
                    break;
                }
                case '"': case '\\': case '/': out += c; break;
                default: bad();
                }
            }
        }
    };
};

// -- sockets -------------------------------------------------------------------------------------------------------------
#ifdef _WIN32
using socket_t = SOCKET;
const socket_t noSocket = INVALID_SOCKET;
inline void closeSocket(socket_t s) { closesocket(s); }
inline int lastSocketError() { return WSAGetLastError(); }
inline void startSockets() { static const int started = [] { WSADATA d; return WSAStartup(MAKEWORD(2, 2), &d); }(); (void)started; }
#else
using socket_t = int;
const socket_t noSocket = -1;
inline void closeSocket(socket_t s) { ::close(s); }
inline int lastSocketError() { return errno; }
inline void startSockets() { std::signal(SIGPIPE, SIG_IGN); }       // a broken connection is an error, not the end of the program
#endif
inline std::string socketErrorText(int code) { return std::system_category().message(code); }

using Clock = std::chrono::steady_clock;
inline std::chrono::milliseconds milliseconds(double seconds) { return std::chrono::milliseconds(static_cast<long long>(seconds * 1000)); }

// is there something to read (or a new connection) within these seconds
inline bool waitFor(socket_t s, double seconds) {
    timeval wait{};
    wait.tv_sec = static_cast<decltype(wait.tv_sec)>(seconds);
    wait.tv_usec = static_cast<decltype(wait.tv_usec)>((seconds - std::floor(seconds)) * 1000000);
    fd_set set;
    FD_ZERO(&set);
    FD_SET(s, &set);
    return select(static_cast<int>(s) + 1, &set, nullptr, nullptr, &wait) > 0;
}

// sends datagrams to one place
class UdpSender {
public:
    UdpSender(const std::string& host, int port) {
        startSockets();
        addrinfo want{}, *found = nullptr;
        want.ai_family = AF_INET;
        want.ai_socktype = SOCK_DGRAM;
        if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &want, &found) != 0 || found == nullptr) throw std::runtime_error("No address: " + host);
        to_ = *reinterpret_cast<sockaddr_in*>(found->ai_addr);
        freeaddrinfo(found);
        s_ = socket(AF_INET, SOCK_DGRAM, 0);
        if (s_ == noSocket) throw std::runtime_error("No socket: " + socketErrorText(lastSocketError()));
        int on = 1;
        setsockopt(s_, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&on), sizeof on);
    }
    ~UdpSender() { closeSocket(s_); }
    UdpSender(const UdpSender&) = delete;
    UdpSender& operator=(const UdpSender&) = delete;
    template <class Bytes> void send(const Bytes& data) {       // nobody there: UDP does not tell
        sendto(s_, reinterpret_cast<const char*>(data.data()), static_cast<int>(data.size()), 0, reinterpret_cast<const sockaddr*>(&to_), sizeof to_);
    }
private:
    socket_t s_ = noSocket;
    sockaddr_in to_{};
};

// says where a stand-in for SkyTouch is, as SkyTouch does: to the network and to this computer
class Announcer {
public:
    void tell(const Json& said) {
        const std::string text = said.str();
        network_.send(text);
        here_.send(text);
    }
private:
    UdpSender network_{"255.255.255.255", 63093}, here_{"127.0.0.1", 63093};
};

// -- finding SkyTouch ----------------------------------------------------------------------------------------------------
struct Device {
    std::string address;
    Json said;                  // its announcement: "GDL90": {"port"}, "RouteSync": {"http", "https", "path"}
};

// SkyTouch says where it is every 5 seconds, on UDP 63093. part: only devices that have it ("GDL90", "RouteSync")
inline std::vector<Device> find(const std::string& part, bool firstOnly, double seconds = 6) {
    startSockets();
    std::vector<Device> found;
    socket_t s = socket(AF_INET, SOCK_DGRAM, 0);
    int on = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&on), sizeof on);
    sockaddr_in here{};
    here.sin_family = AF_INET;
    here.sin_port = htons(63093);
    if (bind(s, reinterpret_cast<sockaddr*>(&here), sizeof here) != 0) {
        const std::string why = socketErrorText(lastSocketError());
        closeSocket(s);
        throw std::runtime_error("UDP 63093 can not be listened to: " + why);
    }
    const auto end = Clock::now() + milliseconds(seconds);
    while (Clock::now() < end) {
        if (!waitFor(s, std::max(0.0, std::chrono::duration<double>(end - Clock::now()).count()))) break;
        char data[4096], address[INET_ADDRSTRLEN] = "";
        sockaddr_in from{};
        socklen_t size = sizeof from;
        const auto n = recvfrom(s, data, sizeof data, 0, reinterpret_cast<sockaddr*>(&from), &size);
        if (n <= 0) continue;
        Json said;
        try { said = Json::parse(std::string(data, static_cast<size_t>(n))); } catch (const std::exception&) { continue; }       // another program's
        if (said["App"].text() != "Skytouch" || (!part.empty() && !said[part])) continue;
        inet_ntop(AF_INET, &from.sin_addr, address, sizeof address);
        bool known = false;
        for (auto& d : found) known = known || (d.address == address && d.said.str() == said.str());       // two on one computer: their ports differ
        if (known) continue;
        found.push_back({address, said});
        if (firstOnly) break;
    }
    closeSocket(s);
    return found;
}

// -- for the testers -----------------------------------------------------------------------------------------------------
inline volatile std::sig_atomic_t stopped = 0;          // Ctrl+C: the end, with the result
inline void startTester() {
    std::signal(SIGINT, [](int) { stopped = 1; });
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif
}

// a value in a message
inline std::string show(const Json& v) {
    switch (v.kind()) {
    case Json::Kind::Number: return format("%g", v.number());
    case Json::Kind::Object: return "an object";
    case Json::Kind::List: {
        std::string out;
        for (auto& i : v.items()) out += (out.empty() ? "" : ", ") + show(i);
        return "[" + out + "]";
    }
    default: return v.str();
    }
}

// -- the command line ----------------------------------------------------------------------------------------------------
class Arguments {
public:
    // with: the options that have a value; flags: those that have none
    Arguments(int argc, char** argv, const std::set<std::string>& with, const std::set<std::string>& flags) {
        for (int i = 1; i < argc; i++) {
            const std::string a = argv[i];
            if (flags.count(a)) values_[a] = "yes";
            else if (with.count(a)) {
                if (i + 1 == argc) throw std::invalid_argument(a + ": its value is missing");
                values_[a] = argv[++i];
            }
            else if (a.size() > 1 && a[0] == '-') throw std::invalid_argument("not known: " + a);
            else words_.push_back(a);
        }
    }
    const std::string* get(const std::string& name) const { auto v = values_.find(name); return v == values_.end() ? nullptr : &v->second; }
    std::string text(const std::string& name, const std::string& otherwise) const { auto v = get(name); return v ? *v : otherwise; }
    int number(const std::string& name, int otherwise) const {
        auto v = get(name);
        if (!v) return otherwise;
        size_t used = 0;
        int n = 0;
        try { n = std::stoi(*v, &used); } catch (const std::exception&) {}
        if (used != v->size() || n < 0) throw std::invalid_argument(name + ": a number, not " + *v);
        return n;
    }
    double seconds(double otherwise) const {
        auto v = get("--seconds");
        if (!v) return otherwise;
        std::istringstream in(*v);
        in.imbue(std::locale::classic());
        double n;
        if (!(in >> n) || in.peek() != std::istringstream::traits_type::eof() || n < 0) throw std::invalid_argument("--seconds: a number, not " + *v);
        return n;
    }
    std::string word(size_t i) const { return i < words_.size() ? words_[i] : ""; }
private:
    std::map<std::string, std::string> values_;
    std::vector<std::string> words_;
};

}  // namespace skytouch
