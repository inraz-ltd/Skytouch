// Tester of the SkyTouch Route Sync interface, version 1. https://skytouch.app/external-interfaces#route
#include "route_sync.hpp"
#include "schema.hpp"

#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <mutex>

using skytouch::Json;
using skytouch::format;

static const char* usage =
    "  route_tester listen [--port 14000] [--answer loaded|declined] [--cut 400] [--seconds 60]\n"
    "        You write a SENDER: this stands in for SkyTouch, is found like it, and says what is wrong with each request and route.\n"
    "        --cut: breaks the first connection of each transfer after so many bytes; your sender must go on from there.\n"
    "  route_tester check 192.168.1.20 [--port 14000] [--https SHA256] [--load]\n"
    "        You have a SkyTouch (or another receiver): asks it everything the interface promises. The flight plan is not touched:\n"
    "        the documents it sends are refused on purpose. --load sends a good route at the end (with \"ask\").\n\n"
    "--schema FILE: skytouch-route.schema.json, when it is not found by itself. Exit code 0: no fault found.\n";

static const std::string root = "/routesync/v1", mediaType = "application/vnd.skytouch.route+json";
static const size_t maxBytes = 1024 * 1024;
static const std::vector<Json> symbols{"airport", "vor", "dme", "ndb", "waypoint", "ifr", "vfr", "user"};
static const std::string digits = "0123456789", letters = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";

static bool only(const std::string& v, const std::string& allowed) { return v.find_first_not_of(allowed) == std::string::npos; }
static std::string lower(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
    return s;
}
static std::string trimmed(const std::string& s) {
    const size_t first = s.find_first_not_of(" \t\r");
    return first == std::string::npos ? "" : s.substr(first, s.find_last_not_of(" \t\r") - first + 1);
}

static Json loadSchema(const std::string& given, const std::string& program) {
    namespace fs = std::filesystem;
    std::vector<fs::path> places;
    if (!given.empty()) places.push_back(given);
    else for (fs::path from : {fs::current_path(), fs::absolute(program).parent_path()})
        for (int up = 0; up < 6; up++, from = from.parent_path())
            for (const char* p : {"skytouch-route.schema.json", "RouteSync/skytouch-route.schema.json", "Skytouch/docs/icd/skytouch-route.schema.json"}) places.push_back(from / p);
    for (auto& p : places) {
        std::ifstream file(p, std::ios::binary);
        if (file) return Json::parse(std::string(std::istreambuf_iterator<char>(file), {}));
    }
    throw std::runtime_error("skytouch-route.schema.json is missing: https://skytouch.app/assets/interfaces/skytouch-route.schema.json");
}

// -- listen: a stand-in for SkyTouch --------------------------------------------------------------------------------------
struct Request {
    std::string method, path;
    std::map<std::string, std::string> headers;         // names in small letters
    std::string header(const std::string& name) const { auto h = headers.find(name); return h == headers.end() ? "" : h->second; }
};

struct Ended {};            // the connection is over

// a connection a sender made
class Peer {
public:
    explicit Peer(skytouch::socket_t s) : s_(s) {}
    ~Peer() { skytouch::closeSocket(s_); }
    Peer(const Peer&) = delete;
    Peer& operator=(const Peer&) = delete;

    std::string line() {
        size_t end;
        while ((end = got_.find('\n')) == std::string::npos) {
            if (got_.size() > 64 * 1024 || !more()) throw Ended();
        }
        std::string text = got_.substr(0, end);
        got_.erase(0, end + 1);
        if (!text.empty() && text.back() == '\r') text.pop_back();
        return text;
    }
    // at most so many bytes, what is there; nothing: the connection broke
    std::string read(size_t most) {
        if (got_.empty() && !more()) return "";
        std::string piece = got_.substr(0, most);
        got_.erase(0, piece.size());
        return piece;
    }
    void send(const std::string& text) {
        for (size_t at = 0; at < text.size();) {
            const auto n = ::send(s_, text.data() + at, static_cast<int>(text.size() - at), 0);
            if (n <= 0) throw Ended();
            at += static_cast<size_t>(n);
        }
    }
    void breakIt() {
#ifdef _WIN32
        shutdown(s_, SD_BOTH);
#else
        shutdown(s_, SHUT_RDWR);
#endif
    }
    // the answer is out, the body was not read: closed at once, the sender would lose the answer
    void drain() {
#ifdef _WIN32
        shutdown(s_, SD_SEND);
#else
        shutdown(s_, SHUT_WR);
#endif
        for (int i = 0; i < 1000 && skytouch::waitFor(s_, 1) && more(); i++) got_.clear();
    }

private:
    skytouch::socket_t s_;
    std::string got_;
    bool more() {
        char data[16 * 1024];
        const auto n = recv(s_, data, sizeof data, 0);
        if (n <= 0) return false;
        got_.append(data, static_cast<size_t>(n));
        return true;
    }
};

class StandIn {
public:
    StandIn(Json schema, std::string answer, size_t cut) : schema_(std::move(schema)), answer_(std::move(answer)), cut_(cut) {}

    void serve(Peer& peer) {
        for (;;) {
            Request r;
            std::string line = peer.line(), version;
            std::istringstream first(line);
            if (!(first >> r.method >> r.path >> version) || version.compare(0, 5, "HTTP/") != 0) return refuse(peer, r, 400, "not an HTTP request");
            while (!(line = peer.line()).empty()) {
                const size_t colon = line.find(':');
                if (colon != std::string::npos) r.headers.emplace(lower(line.substr(0, colon)), trimmed(line.substr(colon + 1)));
            }
            if (!handle(peer, r) || lower(r.header("connection")) == "close") return;
        }
    }

    int end() {
        const std::lock_guard<std::mutex> hold(lock_);
        size_t good = 0;
        for (auto& t : transfers_) good += t.second->state == "loaded" || t.second->state == "declined" || t.second->state == "waitingForPilot";
        std::cout << transfers_.size() << " transfers, " << good << " good routes, " << faults_ << " faults" << std::endl;
        return faults_ > 0 ? 1 : 0;
    }

private:
    struct Transfer {
        std::string sha, data, state = "receiving";
        size_t total = 0;
        std::vector<std::string> errors;
        int asked = 0;
        bool cutDone = false;
    };
    const Json schema_;
    const std::string answer_;
    const size_t cut_;
    std::mutex lock_, output_;
    std::map<std::string, std::shared_ptr<Transfer>> transfers_;
    int faults_ = 0;

    void say(const std::string& text, bool fault = false, const std::string& more = "") {
        const std::lock_guard<std::mutex> hold(output_);
        if (fault) faults_++;
        const std::time_t now = std::time(nullptr);
        std::tm local{};
#ifdef _WIN32
        localtime_s(&local, &now);
#else
        localtime_r(&now, &local);
#endif
        char time[16];
        std::strftime(time, sizeof time, "%H:%M:%S", &local);
        std::cout << time << (fault ? " FAULT  " : "        ") << text << "\n" << more << std::flush;
    }

    static void answer(Peer& peer, int code, const Json& body, bool last = false) {
        static const std::map<int, std::string> reasons{{200, "OK"}, {400, "Bad Request"}, {403, "Forbidden"}, {404, "Not Found"}, {405, "Method Not Allowed"}, {409, "Conflict"},
            {411, "Length Required"}, {413, "Content Too Large"}, {415, "Unsupported Media Type"}, {422, "Unprocessable Content"}};
        const std::string text = body.str();
        peer.send("HTTP/1.1 " + std::to_string(code) + " " + reasons.at(code) + "\r\nContent-Type: application/json\r\nContent-Length: " + std::to_string(text.size()) + (last ? "\r\nConnection: close" : "") + "\r\n\r\n" + text);
    }
    void refuse(Peer& peer, const Request& r, int code, const std::string& text, const Json& body = {}) {
        say(r.method + " " + r.path + " -> " + std::to_string(code) + ": " + text, true);
        answer(peer, code, body ? body : Json::object({{"error", text}}), true);
        peer.drain();
    }
    static Json number(size_t n) { return Json(static_cast<double>(n)); }
    static Json status(const std::string& id, const Transfer& t) {
        Json s = Json::object({{"transferId", id}, {"state", t.state}, {"receivedBytes", number(t.data.size())}, {"totalBytes", number(t.total)}});
        if (!t.errors.empty()) s.set("errors", Json::list({t.errors.begin(), t.errors.end()}));
        return s;
    }
    std::shared_ptr<Transfer> find(const std::string& id) const { auto t = transfers_.find(id); return t == transfers_.end() ? nullptr : t->second; }

    static bool isDevice(std::string host) {            // an address or a name of the network at hand, no internet name
        const size_t colon = host.rfind(':');
        if (colon != std::string::npos && colon + 1 < host.size() && only(host.substr(colon + 1), digits)) host.resize(colon);
        while (!host.empty() && (host.front() == '[' || host.front() == ']')) host.erase(0, 1);
        while (!host.empty() && (host.back() == '[' || host.back() == ']')) host.pop_back();
        if (host.empty()) return false;
        return only(host, digits + ".") || only(host, digits + "abcdefABCDEF:%") || host.find('.') == std::string::npos || (host.size() > 6 && host.compare(host.size() - 6, 6, ".local") == 0);
    }

    // false: the connection ends
    bool handle(Peer& peer, const Request& r) {
        if (r.method == "GET" && r.path == root) {
            answer(peer, 200, Json::object({{"app", "Route Sync tester"}, {"icd", "skytouch.route"}, {"versions", Json::list({1})}, {"mediaType", mediaType}, {"maxBytes", number(maxBytes)},
                {"maxWaypoints", 500}, {"automaticAllowed", true}, {"symbols", Json::list(symbols)}, {"httpsPort", nullptr}, {"certificateSha256", nullptr}}));
            return true;
        }
        auto no = [&](int code, const std::string& text, const Json& body = {}) { refuse(peer, r, code, text, body); return false; };
        if (r.method != "GET" && r.method != "PUT" && r.method != "DELETE") return no(405, "a route is sent with PUT");
        if (!r.header("origin").empty()) return no(403, "web pages may not send (Origin)");
        if (!isDevice(r.header("host"))) return no(403, "Host must be the device's address, not a name: " + r.header("host"));
        const std::string before = root + "/routes/", id = r.path.compare(0, before.size(), before) == 0 ? r.path.substr(before.size()) : "";
        if (id.empty() || id.size() > 64 || !only(id, letters + digits + "_.-")) return no(404, "no such address; it is " + root + "/routes/{transferId}, the id 1 to 64 of A-Z a-z 0-9 _ . -");
        if (r.method == "PUT") return put(peer, r, id, no);

        const std::lock_guard<std::mutex> hold(lock_);
        const auto t = find(id);
        if (!t) { answer(peer, 404, Json::object({{"error", "No such transfer"}})); return true; }
        if (r.method == "DELETE") {
            if (t->state != "loaded" && t->state != "declined" && t->state != "failed") t->state = "cancelled";
            say(id + ": taken back");
        } else if (t->state == "waitingForPilot" && ++t->asked > 2) {           // "the pilot" answers after a few questions
            t->state = answer_;
            say(id + ": " + t->state);
        }
        answer(peer, 200, status(id, *t));
        return true;
    }

    template <class No> bool put(Peer& peer, const Request& r, const std::string& id, const No& no) {
        const std::string length = r.header("content-length");
        if (!r.header("transfer-encoding").empty() || length.empty() || !only(length, digits)) return no(411, "Content-Length is missing (chunked bodies are not supported)");
        if (lower(trimmed(r.header("content-type").substr(0, r.header("content-type").find(';')))) != mediaType) return no(415, "Content-Type must be " + mediaType);
        const std::string sha = lower(r.header("skytouch-sha256"));
        if (sha.size() != 64 || !only(sha, digits + "abcdef")) return no(400, "SkyTouch-SHA256 must be the SHA-256 of the whole document, 64 hexadecimal digits");
        auto size = [](const std::string& s) { return s.size() > 15 ? static_cast<size_t>(-1) / 4 : static_cast<size_t>(std::stoull(s)); };
        const size_t body = size(length);
        size_t start = 0, total = body;
        const std::string range = r.header("content-range");
        if (!range.empty()) {
            const size_t dash = range.find('-'), slash = range.find('/');
            const bool shape = range.compare(0, 6, "bytes ") == 0 && dash != std::string::npos && slash != std::string::npos && dash > 6 && slash > dash + 1 && slash + 1 < range.size();
            const std::string first = shape ? range.substr(6, dash - 6) : "x", last = shape ? range.substr(dash + 1, slash - dash - 1) : "x", all = shape ? range.substr(slash + 1) : "x";
            if (!only(first + last + all, digits) || size(last) + 1 != size(first) + body || size(last) >= size(all)) return no(400, "Content-Range does not fit Content-Length: bytes first-last/total");
            start = size(first);
            total = size(all);
        }
        if (total > maxBytes) return no(413, "larger than " + std::to_string(maxBytes) + " bytes");

        std::shared_ptr<Transfer> t;
        std::string wrong;
        Json said;
        {
            const std::lock_guard<std::mutex> hold(lock_);
            t = find(id);
            if (!t && start > 0) {
                wrong = "an unknown transfer begins at byte 0";
                said = Json::object({{"transferId", id}, {"state", "receiving"}, {"receivedBytes", 0}, {"totalBytes", number(total)}});
            } else if (!t) {
                t = transfers_[id] = std::make_shared<Transfer>();
                t->sha = sha;
                t->total = total;
                say(id + ": a new transfer, " + std::to_string(total) + " bytes");
            } else if (t->sha != sha || t->total != total) wrong = "this transfer id was used for another document: take a new one";
            else if (start > t->data.size()) {
                wrong = "a gap: go on at byte " + std::to_string(t->data.size());
                said = status(id, *t);
            } else if (start > 0) say(id + ": goes on at byte " + std::to_string(start));
        }
        if (!wrong.empty()) return no(409, wrong, said);
        if (lower(r.header("expect")) == "100-continue") peer.send("HTTP/1.1 100 Continue\r\n\r\n");

        for (size_t at = start, end = start + body; at < end;) {
            size_t limit = std::min<size_t>(end - at, 4096);
            if (cut_ > 0 && !t->cutDone) {
                if (at >= cut_) {
                    t->cutDone = true;
                    say(id + ": connection broken on purpose at byte " + std::to_string(at));
                    peer.breakIt();
                    return false;
                }
                limit = std::min(limit, cut_ - at);
            }
            const std::string piece = peer.read(limit);
            if (piece.empty()) {
                say(id + ": the connection broke at byte " + std::to_string(at) + " of " + std::to_string(total));
                return false;
            }
            const std::lock_guard<std::mutex> hold(lock_);
            const size_t have = t->data.size();
            if (at + piece.size() > have) t->data += piece.substr(have - at);
            at += piece.size();
        }
        const std::lock_guard<std::mutex> hold(lock_);
        if (t->state == "receiving" && t->data.size() == total) whole(id, *t);
        answer(peer, t->state == "failed" ? 422 : 200, status(id, *t));
        return true;
    }

    void whole(const std::string& id, Transfer& t) {
        if (routesync::sha256(t.data) != t.sha) {
            t.state = "failed";
            t.errors = {"The SHA-256 is another one"};
            return say(id + ": the bytes do not have the SHA-256 of the header", true);
        }
        Json v;
        t.errors = routesync::documentFaults(t.data, schema_, v);
        if (!t.errors.empty()) {
            t.state = "failed";
            for (auto& e : t.errors) say(id + ": " + e, true);
            return;
        }
        const std::string overwrite = v["overwrite"].text("ask");
        t.state = overwrite == "automatic" ? answer_ : "waitingForPilot";
        std::string list;
        int n = 0;
        for (auto& w : v["waypoints"].items()) {
            const Json &name = w["name"], &symbol = w["symbol"];
            list += format("                 %3d ", ++n) + (name.text().empty() ? "(no name)" : name.text());
            if (w["lat"]) list += format(" at %.5f %.5f", w["lat"].number(), w["lng"].number());
            list += w["altFt"] ? format(", %g ft", w["altFt"].number()) : ", cruise altitude";
            if (w["speedKt"]) list += format(", %g kt", w["speedKt"].number());
            list += !symbol ? ", no symbol" : symbol.text().empty() ? ", symbol by its kind" : ", symbol " + symbol.text().substr(0, 22);
            list += "\n";
            if (!name.text().empty() && !w["lat"]) list += "                     (a hint: names repeat across the world, send lat and lng too)\n";
        }
        say(id + ": a good route from " + v["sender"]["name"].text() + ", " + std::to_string(n) + " points, overwrite " + overwrite, false, list);
    }
};

static int listenTo(const skytouch::Arguments& a, const std::string& program) {
    const int port = a.number("--port", 14000);
    const std::string answer = a.text("--answer", "loaded");
    if (answer != "loaded" && answer != "declined") throw std::invalid_argument("--answer: loaded or declined");
    // shared with the connections, which may outlive this function
    const auto standIn = std::make_shared<StandIn>(loadSchema(a.text("--schema", ""), program), answer, static_cast<size_t>(a.number("--cut", 0)));
    const double seconds = a.seconds(0);

    skytouch::startSockets();
    const skytouch::socket_t s = socket(AF_INET, SOCK_STREAM, 0);
    const int on = 1;
#ifdef _WIN32
    setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&on), sizeof on);      // never beside a running SkyTouch
#else
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
#endif
    sockaddr_in here{};
    here.sin_family = AF_INET;
    here.sin_port = htons(static_cast<uint16_t>(port));
    if (bind(s, reinterpret_cast<sockaddr*>(&here), sizeof here) != 0 || listen(s, 16) != 0)
        throw std::runtime_error("TCP port " + std::to_string(port) + " is taken (a SkyTouch on this computer?): " + skytouch::socketErrorText(skytouch::lastSocketError()));
    std::cout << "Listening on port " << port << ", announced on UDP 63093. Ctrl+C ends it." << std::endl;

    const Json said = Json::object({{"App", "Skytouch"}, {"RouteSync", Json::object({{"icd", "skytouch.route"}, {"versions", Json::list({1})}, {"path", root}, {"http", port}, {"https", nullptr}})}});
    skytouch::Announcer announcer;
    const auto start = skytouch::Clock::now();
    auto now = [&] { return std::chrono::duration<double>(skytouch::Clock::now() - start).count(); };
    double told = -9;
    while (!skytouch::stopped && (seconds == 0 || now() < seconds)) {
        if (now() - told > 5) { told = now(); announcer.tell(said); }
        if (!skytouch::waitFor(s, 0.5)) continue;
        const skytouch::socket_t c = accept(s, nullptr, nullptr);
        if (c == skytouch::noSocket) continue;
        std::thread([standIn, c] {
            Peer peer(c);
            try { standIn->serve(peer); } catch (const Ended&) {} catch (const std::exception& e) { std::cerr << e.what() << std::endl; }
        }).detach();
    }
    skytouch::closeSocket(s);
    return standIn->end();
}

// -- check: questions to a receiver ---------------------------------------------------------------------------------------
class Checker {
public:
    Checker(routesync::Target to, bool load) : to_(std::move(to)), load_(load) { to_.path = root; }

    int run() {
        try {
            routesync::Connection c(to_);
        } catch (const routesync::Broken& e) {
            throw std::runtime_error("No connection to " + to_.host + ": " + e.what());
        }
        const Json first = Json::object({{"name", "LLHA"}, {"lat", 32.809}, {"lng", 35.043}, {"altFt", nullptr}, {"symbol", ""}});
        const Json second = Json::object({{"name", "TEST 1"}, {"lat", 32.4}, {"lng", 34.8}, {"altFt", 2500}, {"speedKt", 100}});
        const Json third = Json::object({{"name", "LLBG"}, {"lat", 32.011}, {"lng", 34.887}, {"altFt", nullptr}, {"symbol", ""}});
        const Json good = Json::object({{"icd", "skytouch.route"}, {"version", 1}, {"sender", Json::object({{"name", "Route Sync tester"}})}, {"overwrite", "ask"}, {"waypoints", Json::list({first, second, third})}});
        auto with = [&](const std::string& key, const Json& value) { Json d = good; d.set(key, value); return d.str(); };
        auto waypoint = [&](const Json& w) { return with("waypoints", Json::list({first, w, third})); };
        auto changed = [&](const std::string& key, const Json& value) { Json w = second; w.set(key, value); return waypoint(w); };
        // refused by its content (no altFt), so it can go all the way without touching the flight plan
        const std::string harmless = waypoint(Json::object({{"name", "NO ALTITUDE"}, {"lat", 32.4}, {"lng", 34.8}})) + std::string(3000, ' ');

        std::cout << "What it is\n";
        Said a = ask("GET", root);
        result("GET " + root + ": skytouch.route, version 1", a.status == 200 && a.v["icd"].text() == "skytouch.route" && holds(a.v["versions"], 1), a);
        bool all = a.v["maxBytes"].kind() == Json::Kind::Number && a.v["maxWaypoints"].kind() == Json::Kind::Number;
        for (auto& s : symbols) all = all && holds(a.v["symbols"], s);
        result("it says its limits and symbols", all, a);

        std::cout << "Transport\n";
        result("an unknown transfer: 404", (a = ask("GET", place(newId()))).status == 404, a);
        result("a whole document arrives and is judged", refused(a = put(newId(), harmless)), a);
        std::string id = newId();
        a = put(id, harmless, 0, 399);
        result("a piece: 200, receiving, receivedBytes 400", a.status == 200 && a.state() == "receiving" && a.received() == 400, a);
        a = put(id, harmless, 900, 999);
        result("a gap: 409, receivedBytes 400", a.status == 409 && a.received() == 400, a);
        a = put(id, harmless, 300, 1199);
        result("bytes sent again are ignored", a.status == 200 && a.received() == 1200, a);
        a = put(id, harmless, 1200);
        result("the rest: put together right", refused(a) && a.received() == static_cast<double>(harmless.size()), a);
        a = put(id, harmless);
        result("sent again when finished: only its status", a.state() == "failed", a);
        a = put(id, good.str());
        result("another document with the same id: 409", a.status == 409 && !a.v.has("receivedBytes"), a);
        a = put(newId(), harmless, 500);
        result("the end of an unknown transfer: 409, receivedBytes 0", a.status == 409 && a.received() == 0, a);
        for (size_t cut : {size_t(1), size_t(777), harmless.size() - 1}) broken(harmless, cut);
        a = put(newId(), harmless, 0, all_, {{"SkyTouch-SHA256", std::string(64, '0')}});
        result("a damaged document (another SHA-256): 422", refused(a), a);
        id = newId();
        put(id, harmless, 0, 99);
        a = ask("DELETE", place(id));
        result("DELETE: cancelled", a.status == 200 && a.state() == "cancelled", a);

        std::cout << "Requests it must refuse\n";
        auto status = [&](const std::string& what, int wanted, const Said& said) { result(what + ": " + std::to_string(wanted), said.status == wanted, said); };
        status("a web page (Origin)", 403, put(newId(), harmless, 0, all_, {{"Origin", "https://example.com"}}));
        status("an internet name (Host)", 403, put(newId(), harmless, 0, all_, {{"Host", "example.com"}}));
        status("no SkyTouch-SHA256", 400, put(newId(), harmless, 0, all_, {{"SkyTouch-SHA256", ""}}));
        status("another Content-Type", 415, put(newId(), harmless, 0, all_, {{"Content-Type", "application/json"}}));
        status("POST", 405, ask("POST", place(newId()), "{}", {{"Content-Type", mediaType}, {"Content-Length", "2"}}));

        std::cout << "Documents it must refuse\n";
        const std::vector<std::pair<std::string, std::string>> documents{
            {"not JSON", "{\"icd\":"}, {"another icd", with("icd", "other")}, {"version 2", with("version", 2)}, {"no sender", with("sender", Json::object())},
            {"one waypoint", with("waypoints", Json::list({first}))}, {"501 waypoints", with("waypoints", Json::list(std::vector<Json>(501, second)))},
            {"overwrite \"yes\"", with("overwrite", "yes")}, {"a local departure time", with("departureTime", "2026-12-30T08:15")},
            {"no altitude", waypoint(Json::object({{"name", "A"}, {"lat", 32}, {"lng", 34}}))}, {"neither name nor position", waypoint(Json::object({{"altFt", 1000}}))},
            {"lat without lng", waypoint(Json::object({{"name", "A"}, {"lat", 32}, {"altFt", 1000}}))}, {"lat 91", changed("lat", 91)}, {"speed 5 kt", changed("speedKt", 5)},
            {"an unknown symbol", changed("symbol", "tank")}, {"a picture from the web", changed("symbol", "https://example.com/a.png")}, {"markup in a name", changed("name", "<b>A</b>")}};
        for (auto& d : documents) result(d.first, refused(a = put(newId(), d.second)), a);

        if (load_) {
            std::cout << "A good route (\"ask\"): answer in SkyTouch, 60 seconds" << std::endl;
            id = newId();
            a = put(id, good.str());
            const auto end = skytouch::Clock::now() + std::chrono::seconds(60);
            while ((a.state() == "checking" || a.state() == "waitingForPilot") && skytouch::Clock::now() < end) {
                std::this_thread::sleep_for(std::chrono::seconds(1));
                a = ask("GET", place(id));
            }
            result("the route is loaded or declined", a.state() == "loaded" || a.state() == "declined", a);
            std::cout << "         state: " << a.state() << " " << (a.v["warnings"] ? a.v["warnings"].str() : "") << "\n";
        }
        std::cout << ok_ << " ok, " << bad_ << " faults" << std::endl;
        return bad_ > 0 ? 1 : 0;
    }

private:
    using Headers = std::map<std::string, std::string>;
    struct Said {
        int status = 0;             // 0: no answer, "why"
        Json v;
        std::string why;
        std::string state() const { return v["state"].text(); }
        double received() const { return v["receivedBytes"].number(-1); }
    };
    static constexpr size_t all_ = static_cast<size_t>(-1);
    routesync::Target to_;
    const bool load_;
    int ok_ = 0, bad_ = 0;

    static std::string newId() { return "test-" + routesync::newId().substr(0, 13); }
    static std::string place(const std::string& id) { return root + "/routes/" + id; }
    static bool holds(const Json& list, const Json& v) {
        return std::any_of(list.items().begin(), list.items().end(), [&](const Json& i) { return i.kind() == v.kind() && i.str() == v.str(); });
    }
    static bool refused(const Said& a) { return a.status == 422 && a.state() == "failed" && (!a.v["errors"].items().empty() || !a.v["text"].text().empty()); }

    void result(const std::string& what, bool good, const Said& got) {
        (good ? ok_ : bad_)++;
        std::cout << (good ? "  ok     " : "  FAULT  ") << what;
        if (!good) std::cout << "   (got " << (got.status == 0 ? got.why : std::to_string(got.status) + " " + got.v.str()) << ")";
        std::cout << std::endl;
    }

    // an empty header is left out
    Said ask(const std::string& method, const std::string& path, const std::string& body = "", Headers headers = {}) {
        headers.emplace("Host", to_.host + ":" + std::to_string(to_.port));
        std::string head = method + " " + path + " HTTP/1.1\r\nConnection: close\r\n";
        for (auto& h : headers) if (!h.second.empty()) head += h.first + ": " + h.second + "\r\n";
        Said said;
        try {
            routesync::Connection c(to_);
            c.send(head + "\r\n");
            try { c.send(body); } catch (const routesync::Broken&) {}           // refused already: its answer says why
            const std::string text = c.receiveText(said.status);
            try { said.v = Json::parse(text); } catch (const std::exception&) {}
        } catch (const routesync::Broken& e) {
            said.status = 0;
            said.why = e.what();
        }
        return said;
    }
    Said put(const std::string& id, const std::string& doc, size_t first = 0, size_t last = all_, const Headers& change = {}) {
        last = std::min(last, doc.size() - 1);
        Headers h{{"Content-Type", mediaType}, {"SkyTouch-SHA256", routesync::sha256(doc)}, {"Content-Length", std::to_string(last + 1 - first)}};
        if (first != 0 || last != doc.size() - 1) h["Content-Range"] = "bytes " + std::to_string(first) + "-" + std::to_string(last) + "/" + std::to_string(doc.size());
        for (auto& c : change) h[c.first] = c.second;
        return ask("PUT", place(id), doc.substr(first, last + 1 - first), h);
    }
    void broken(const std::string& doc, size_t cut) {
        const std::string id = newId();
        try {
            routesync::Connection c(to_);
            c.send("PUT " + place(id) + " HTTP/1.1\r\nHost: " + to_.host + ":" + std::to_string(to_.port) + "\r\nContent-Type: " + mediaType + "\r\nSkyTouch-SHA256: " + routesync::sha256(doc) +
                   "\r\nContent-Length: " + std::to_string(doc.size()) + "\r\n\r\n");
            c.send(doc.substr(0, cut));
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
        } catch (const routesync::Broken&) {}
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        const Said kept = ask("GET", place(id)), a = put(id, doc, cut);
        const bool good = kept.status == 200 && kept.received() == static_cast<double>(cut);
        result("broken at byte " + std::to_string(cut) + ": kept, and the rest completes it", good && refused(a), good ? a : kept);
    }
};

static int run(int argc, char** argv) {
    const skytouch::Arguments a(argc, argv, {"--port", "--answer", "--cut", "--seconds", "--https", "--schema"}, {"--load"});
    skytouch::startTester();
    if (a.word(0) == "listen") return listenTo(a, argv[0]);
    if (a.word(0) != "check" || a.word(1).empty()) throw std::invalid_argument("listen, or check and a host");
    routesync::Target to;
    to.host = a.word(1);
    to.certificateSha256 = a.text("--https", "");
    to.port = a.number("--port", to.certificateSha256.empty() ? 14000 : 14443);
    return Checker(to, a.get("--load") != nullptr).run();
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
