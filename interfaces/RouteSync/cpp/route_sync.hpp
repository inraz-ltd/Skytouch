// Sends a route to SkyTouch: SkyTouch Route Sync, version 1. https://skytouch.app/external-interfaces#route
// C++17, no libraries. HTTPS needs OpenSSL: define SKYTOUCH_OPENSSL (CMakeLists.txt does when it finds it).
#pragma once
#include "../../Common/cpp/skytouch.hpp"

#include <algorithm>
#include <array>
#include <functional>
#include <random>
#include <thread>
#ifdef SKYTOUCH_OPENSSL
#include <openssl/ssl.h>
#include <openssl/x509.h>
#endif

namespace routesync {

using skytouch::Json;

struct Target {
    std::string host;
    int port = 14000;
    std::string path = "/routesync/v1";
    std::string certificateSha256;          // empty = HTTP. HTTPS: the device's certificate is its own, known by this (Settings / General)
};

struct Broken : std::runtime_error { using std::runtime_error::runtime_error; };        // the connection: worth another try
struct Refused : std::runtime_error { using std::runtime_error::runtime_error; };       // the answer is no: it stays no

inline std::string hexOf(const unsigned char* data, size_t size) {
    std::string out;
    for (size_t i = 0; i < size; i++) { out += "0123456789abcdef"[data[i] >> 4]; out += "0123456789abcdef"[data[i] & 15]; }
    return out;
}

inline std::string sha256(std::string data) {
    static const uint32_t k[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    std::array<uint32_t, 8> h{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    const uint64_t bits = static_cast<uint64_t>(data.size()) * 8;
    data += static_cast<char>(0x80);
    while (data.size() % 64 != 56) data += '\0';
    for (int i = 7; i >= 0; i--) data += static_cast<char>(bits >> (8 * i));
    auto turn = [](uint32_t v, int n) { return v >> n | v << (32 - n); };
    for (size_t at = 0; at < data.size(); at += 64) {
        uint32_t w[64];
        for (size_t i = 0; i < 16; i++) {
            w[i] = 0;
            for (size_t b = 0; b < 4; b++) w[i] = w[i] << 8 | static_cast<unsigned char>(data[at + 4 * i + b]);
        }
        for (int i = 16; i < 64; i++)
            w[i] = w[i - 16] + (turn(w[i - 15], 7) ^ turn(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] + (turn(w[i - 2], 17) ^ turn(w[i - 2], 19) ^ w[i - 2] >> 10);
        auto v = h;
        for (int i = 0; i < 64; i++) {
            const uint32_t t1 = v[7] + (turn(v[4], 6) ^ turn(v[4], 11) ^ turn(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + k[i] + w[i];
            const uint32_t t2 = (turn(v[0], 2) ^ turn(v[0], 13) ^ turn(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
            v = {t1 + t2, v[0], v[1], v[2], v[3] + t1, v[4], v[5], v[6]};
        }
        for (size_t i = 0; i < 8; i++) h[i] += v[i];
    }
    unsigned char out[32];
    for (size_t i = 0; i < 32; i++) out[i] = static_cast<unsigned char>(h[i / 4] >> (24 - 8 * (i % 4)));
    return hexOf(out, 32);
}

inline std::string newId() {            // a version 4 UUID
    std::random_device random;
    unsigned char b[16];
    for (auto& v : b) v = static_cast<unsigned char>(random());
    b[6] = static_cast<unsigned char>((b[6] & 0x0F) | 0x40);
    b[8] = static_cast<unsigned char>((b[8] & 0x3F) | 0x80);
    const std::string h = hexOf(b, 16);
    return h.substr(0, 8) + "-" + h.substr(8, 4) + "-" + h.substr(12, 4) + "-" + h.substr(16, 4) + "-" + h.substr(20);
}

struct Answer {
    int status = 0;
    Json said;
};

// one connection, one request
class Connection {
public:
    explicit Connection(const Target& to) {
        skytouch::startSockets();
        addrinfo want{}, *found = nullptr;
        want.ai_family = AF_UNSPEC;
        want.ai_socktype = SOCK_STREAM;
        if (getaddrinfo(to.host.c_str(), std::to_string(to.port).c_str(), &want, &found) != 0) throw Broken("no address: " + to.host);
        int error = 0;
        for (addrinfo* a = found; a != nullptr && s_ == skytouch::noSocket; a = a->ai_next) {
            s_ = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
            if (s_ == skytouch::noSocket) continue;
#ifdef _WIN32
            const DWORD wait = 15000;
#else
            const timeval wait{15, 0};
#endif
            setsockopt(s_, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&wait), sizeof wait);
            setsockopt(s_, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&wait), sizeof wait);
            if (connect(s_, a->ai_addr, static_cast<socklen_t>(a->ai_addrlen)) != 0) {
                error = skytouch::lastSocketError();
                skytouch::closeSocket(s_);
                s_ = skytouch::noSocket;
            }
        }
        freeaddrinfo(found);
        if (s_ == skytouch::noSocket) throw Broken(skytouch::socketErrorText(error));
        try {
            if (!to.certificateSha256.empty()) startTls(to.certificateSha256);
        } catch (...) {
            close();
            throw;
        }
    }
    ~Connection() { close(); }
    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;

    void send(const char* data, size_t size) {
        while (size > 0) {
            const int piece = static_cast<int>(std::min<size_t>(size, 16 * 1024)), n = sendSome(data, piece);
            if (n <= 0) throw Broken("the connection broke while sending");
            data += n;
            size -= static_cast<size_t>(n);
        }
    }
    void send(const std::string& text) { send(text.data(), text.size()); }

    Answer receive() {
        Answer answer;
        const std::string body = receiveText(answer.status);
        try {
            answer.said = Json::parse(body);
        } catch (const std::exception&) {
            throw Refused("HTTP " + std::to_string(answer.status) + ", not an answer of SkyTouch");
        }
        return answer;
    }

    // the body of the answer, whatever it is
    std::string receiveText(int& status) {
        std::string got;
        size_t head;
        while ((head = got.find("\r\n\r\n")) == std::string::npos) {
            if (got.size() > 64 * 1024) throw Refused("Not an answer of SkyTouch");
            more(got);
        }
        std::istringstream lines(got.substr(0, head));
        std::string line, version;
        std::getline(lines, line);
        if (!(std::istringstream(line) >> version >> status) || version.compare(0, 5, "HTTP/") != 0) throw Refused("Not an answer of SkyTouch");
        size_t length = 0;
        while (std::getline(lines, line)) {
            const size_t colon = line.find(':');
            std::string name = line.substr(0, colon);
            for (char& c : name) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
            if (name == "content-length" && colon != std::string::npos) length = std::strtoul(line.c_str() + colon + 1, nullptr, 10);
        }
        if (length > 1024 * 1024) throw Refused("Not an answer of SkyTouch");
        while (got.size() < head + 4 + length) more(got);
        return got.substr(head + 4, length);
    }

private:
    skytouch::socket_t s_ = skytouch::noSocket;

    void more(std::string& got) {
        char data[4096];
        const int n = receiveSome(data, sizeof data);
        if (n <= 0) throw Broken("the connection broke before the answer");
        got.append(data, static_cast<size_t>(n));
    }
#ifdef SKYTOUCH_OPENSSL
    SSL_CTX* context_ = nullptr;
    SSL* tls_ = nullptr;

    void startTls(const std::string& expected) {
        context_ = SSL_CTX_new(TLS_client_method());
        if (context_ == nullptr) throw Broken("TLS");
        SSL_CTX_set_verify(context_, SSL_VERIFY_NONE, nullptr);     // checked here instead of by an authority:
        tls_ = SSL_new(context_);
        SSL_set_fd(tls_, static_cast<int>(s_));
        if (SSL_connect(tls_) != 1) throw Broken("no TLS connection");
        X509* certificate = SSL_get_peer_certificate(tls_);
        unsigned char digest[EVP_MAX_MD_SIZE];
        unsigned size = 0;
        const bool good = certificate != nullptr && X509_digest(certificate, EVP_sha256(), digest, &size) == 1;
        X509_free(certificate);
        std::string wanted;
        for (char c : expected) if (c != ':' && c != ' ') wanted += static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c);
        if (!good || hexOf(digest, size) != wanted) throw Refused("Not the SkyTouch this SHA-256 belongs to: nothing sent");
    }
    int sendSome(const char* data, int size) { return tls_ ? SSL_write(tls_, data, size) : static_cast<int>(::send(s_, data, static_cast<size_t>(size), 0)); }
    int receiveSome(char* data, int size) { return tls_ ? SSL_read(tls_, data, size) : static_cast<int>(::recv(s_, data, static_cast<size_t>(size), 0)); }
    void close() {
        if (tls_) SSL_free(tls_);
        if (context_) SSL_CTX_free(context_);
        tls_ = nullptr;
        context_ = nullptr;
#else
    void startTls(const std::string&) { throw Refused("This program was built without OpenSSL: HTTP only"); }
    int sendSome(const char* data, int size) { return static_cast<int>(::send(s_, data, static_cast<size_t>(size), 0)); }
    int receiveSome(char* data, int size) { return static_cast<int>(::recv(s_, data, static_cast<size_t>(size), 0)); }
    void close() {
#endif
        if (s_ != skytouch::noSocket) skytouch::closeSocket(s_);
        s_ = skytouch::noSocket;
    }
};

inline std::string requestHead(const std::string& method, const Target& to, const std::string& id, const std::string& headers = "") {
    return method + " " + to.path + "/routes/" + id + " HTTP/1.1\r\nHost: " + to.host + ":" + std::to_string(to.port) + "\r\nConnection: close\r\n" + headers + "\r\n";
}

inline Answer statusOf(const Target& to, const std::string& id) {
    Connection c(to);
    c.send(requestHead("GET", to, id));
    return c.receive();
}

// Sends the document and goes on after broken connections; returns what became of it ("state": loaded, declined, invalid ...).
// tell: what happens meanwhile. breakAt: breaks the connection there once, to try it.
inline Json sendRoute(const std::string& document, const Target& to, const std::function<void(const std::string&)>& tell, size_t breakAt = std::string::npos) {
    const std::string id = newId(), hash = sha256(document);        // a new route = a new id; the same id again = going on with this one
    const size_t total = document.size();
    size_t start = 0;
    Json said;
    for (int tries = 0;;) {
        try {
            if (tries > 0) {                // how much came through?
                const Answer a = statusOf(to, id);
                said = a.said;
                start = a.status == 200 ? static_cast<size_t>(said["receivedBytes"].number()) : 0;
                tell("going on at byte " + std::to_string(start) + " of " + std::to_string(total));
            }
            if (start >= total) break;
            std::string headers = "Content-Type: application/vnd.skytouch.route+json\r\nSkyTouch-SHA256: " + hash + "\r\nContent-Length: " + std::to_string(total - start) + "\r\n";
            if (start > 0) headers += "Content-Range: bytes " + std::to_string(start) + "-" + std::to_string(total - 1) + "/" + std::to_string(total) + "\r\n";
            Connection c(to);
            c.send(requestHead("PUT", to, id, headers));
            if (breakAt > start && breakAt < total) {
                c.send(document.data() + start, breakAt - start);
                breakAt = std::string::npos;
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
                throw Broken("broken on purpose");
            }
            c.send(document.data() + start, total - start);
            const Answer a = c.receive();
            said = a.said;
            if (a.status == 409 && said["receivedBytes"]) throw Broken("SkyTouch has another part of it");
            if (a.status != 200 && a.status != 422) throw Refused("Refused, HTTP " + std::to_string(a.status) + ": " + said["error"].text());
            break;
        } catch (const Broken& e) {
            if (++tries > 8) throw Refused(std::string("No connection to SkyTouch: ") + e.what());
            tell(std::string("connection broken (") + e.what() + "), again");
            std::this_thread::sleep_for(std::chrono::milliseconds(std::min(5000, 500 * tries)));
        }
    }
    // what became of it: the pilot may be asked
    std::string last;
    for (int lost = 0;;) {
        const std::string state = said["state"].text();
        if (state != "receiving" && state != "checking" && state != "waitingForPilot") return said;
        if (state != last) tell(last = state);
        std::this_thread::sleep_for(std::chrono::seconds(1));
        try {
            const Answer a = statusOf(to, id);
            if (a.status != 200) throw Refused("SkyTouch does not know the transfer any more");
            said = a.said;
            lost = 0;
        } catch (const Broken& e) {
            if (++lost > 30) throw Refused(std::string("No connection to SkyTouch: ") + e.what());
        }
    }
}

}  // namespace routesync
