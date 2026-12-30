/*
 * mps_udp_send - a console program to test the MPS UDP plugin: sends one fixed route and one fixed polygon to SkyTouch and
 * prints the answers, then prints the aircraft's position each time SkyTouch sends it, until Ctrl+C.
 * The messages: ../mps_udp_icd.h. Build: build.cmd.
 *
 *     mps_udp_send                   SkyTouch on this computer
 *     mps_udp_send 192.168.1.30      SkyTouch on another device (there: Settings / Plugins / MPS UDP, the station's IP
 *                                    address = this computer's)
 *
 * Without an answer it ends with exit code 1. One station at a time: tools/mps_udp_peer.py uses the same port.
 */
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

#include "../mps_udp_icd.h"

static const uint16_t SKYTOUCH_PORT = 45500;    /* Settings / Plugins / MPS UDP: the port SkyTouch receives on */
static const uint16_t STATION_PORT = 45501;     /* the station's UDP port there: SkyTouch sends the position to it */
static const uint16_t STATION_ID = 2;           /* this program's station number */
static const int TRIES = 3;                     /* a message is sent again when no answer comes in ... */
static const int ANSWER_MS = 1000;
static const int QUIET_MS = 5000;               /* no position for so long: said once */

/* ---- the fixed route: Haifa - Ben Gurion along the coast ---- */

struct Leg {                /* the leg that ends at the waypoint; NAN = none (the departure) */
    const char* name;
    double lat, lng;
    float altFt, climbFpm, gsKt, trueTrack, magTrack, magHeading, distNM, accDistNM, legMin, accMin, fuel, accFuel;
    MpsWaypointType type;
    const char* icon;       /* a picture of the plugin's images folder; "" = no symbol */
    uint8_t iconSizePx;     /* 8 .. 128; 0 = 24 */
};

static const Leg ROUTE[] = {
    /*        latitude longitude  alt   climb  GS   true mag  hdg  dist   acc    min   acc    fuel   acc    type            icon      size */
    { "LLHA", 32.8094, 35.0431,   28,   NAN,  NAN,  NAN, NAN, NAN, NAN,   NAN,   NAN,  NAN,   NAN,   NAN,   MPS_WP_AIRPORT, "airport", 32 },
    { "MPSA", 32.6800, 34.8600, 3000,   413,  101,  230, 225, 229, 12.1f, 12.1f, 7.2f, 7.2f,  1.02f, 1.02f, MPS_WP_USER,    "waypoint", 24 },
    { "MPSB", 32.4200, 34.7800, 3000,     0,  106,  195, 190, 195, 16.1f, 28.2f, 9.1f, 16.3f, 1.29f, 2.31f, MPS_WP_USER,    "flag",    40 },
    { "MPSC", 32.1600, 34.7200, 2000,  -112,  107,  191, 186, 191, 15.9f, 44.1f, 9.0f, 25.3f, 1.27f, 3.58f, MPS_WP_USER,    "",         0 },
    { "LLBG", 32.0114, 34.8867,  134,  -291,  115,  136, 131, 135, 12.3f, 56.4f, 6.4f, 31.7f, 0.91f, 4.49f, MPS_WP_AIRPORT, "airport", 32 },
};

/* ---- the fixed polygon: filled, sloping up from 1,000 ft in the south to 4,000 ft in the north ---- */

static const uint32_t POLYGON_ID = 10;
struct Corner { double lat, lng; float altFt; const char* icon; uint8_t iconSizePx; };
static const Corner POLYGON[] = {
    { 32.60, 34.62, 4000, "warning", 32 },
    { 32.60, 34.74, 4000, "",         0 },
    { 32.52, 34.80, 3000, "target",  28 },
    { 32.44, 34.74, 2000, "",         0 },
    { 32.36, 34.70, 1000, "tower",   48 },
    { 32.36, 34.58, 1000, "",         0 },
};

/* ---- the messages ---- */

typedef std::vector<uint8_t> Bytes;

template <class T> static void Append(Bytes& to, const T& value)
{
    const uint8_t* p = reinterpret_cast<const uint8_t*>(&value);
    to.insert(to.end(), p, p + sizeof value);
}

/* the ICD's texts: filled with 0 */
template <size_t N> static void SetText(char (&field)[N], const char* text)
{
    memset(field, 0, N);
    memcpy(field, text, strnlen(text, N));
}

static Bytes RoutePayload()
{
    Bytes payload;
    MpsRoute route = {};
    route.routeId = 1;
    route.cruiseAltFt = 3000;
    route.waypointCount = static_cast<uint16_t>(std::size(ROUTE));
    route.fuelUnit = MPS_FUEL_GAL;
    SetText(route.name, "TEST ROUTE");
    Append(payload, route);

    for (const Leg& leg : ROUTE) {
        const bool bDeparture = &leg == ROUTE;
        MpsWaypoint w = {};
        w.latDeg = leg.lat;
        w.lngDeg = leg.lng;
        SetText(w.name, leg.name);
        w.altFt = leg.altFt;
        w.iasKt = bDeparture ? NAN : 103.f;
        w.tasKt = bDeparture ? NAN : 108.f;
        w.gsKt = leg.gsKt;
        w.climbFpm = leg.climbFpm;
        w.trueTrackDeg = leg.trueTrack;
        w.magTrackDeg = leg.magTrack;
        w.magVarDeg = 5;
        w.magHeadingDeg = leg.magHeading;
        w.windDirMagDeg = bDeparture ? NAN : 270.f;
        w.windKt = bDeparture ? NAN : 10.f;
        w.oatC = bDeparture ? NAN : 12.f;
        w.distNM = leg.distNM;
        w.accDistNM = leg.accDistNM;
        w.legMin = leg.legMin;
        w.accMin = leg.accMin;
        w.fuel = leg.fuel;
        w.accFuel = leg.accFuel;
        w.fuelFlow = bDeparture ? NAN : 8.5f;
        w.moraFt = NAN;             /* not known */
        w.msaFt = NAN;
        w.speedLimitKt = NAN;
        w.type = static_cast<uint8_t>(leg.type);
        w.iconSizePx = leg.iconSizePx;
        SetText(w.icon, leg.icon);
        Append(payload, w);
    }
    return payload;
}

static Bytes PolygonPayload()
{
    Bytes payload;
    MpsPolygon polygon = {};
    polygon.polygonId = POLYGON_ID;
    polygon.red = 255;
    polygon.green = 109;
    polygon.blue = 0;
    polygon.fillAlpha = 110;
    polygon.vertexCount = static_cast<uint16_t>(std::size(POLYGON));
    polygon.flags = MPS_POLYGON_FILLED;
    polygon.lineWidthPx = 3;
    SetText(polygon.name, "TEST AREA");
    Append(payload, polygon);

    for (const Corner& corner : POLYGON) {
        MpsVertex v = {};
        v.latDeg = corner.lat;
        v.lngDeg = corner.lng;
        v.altFt = corner.altFt;
        v.iconSizePx = corner.iconSizePx;
        SetText(v.icon, corner.icon);
        Append(payload, v);
    }
    return payload;
}

/* header + payload + CRC-32 */
static Bytes Message(uint16_t messageId, uint32_t sequence, const Bytes& payload)
{
    using namespace std::chrono;
    MpsHeader h = {};
    h.sync[0] = MPS_SYNC_0;
    h.sync[1] = MPS_SYNC_1;
    h.sync[2] = MPS_SYNC_2;
    h.sync[3] = MPS_SYNC_3;
    h.versionMajor = MPS_VERSION_MAJOR;
    h.versionMinor = MPS_VERSION_MINOR;
    h.headerLength = sizeof h;
    h.messageId = messageId;
    h.flags = MPS_FLAG_ACK_REQUESTED;
    h.payloadLength = static_cast<uint32_t>(payload.size());
    h.sequence = sequence;
    h.sourceId = STATION_ID;
    h.destinationId = MPS_ID_ANY;
    h.timestampUtcMs = duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();

    Bytes message;
    Append(message, h);
    message.insert(message.end(), payload.begin(), payload.end());
    Append(message, MpsCrc32(0, message.data(), message.size()));
    return message;
}

/* ---- the link ---- */

/* the next datagram within that time: its length, 0 = none (or an error: nobody listens on SkyTouch's port yet) */
static size_t Receive(SOCKET sock, uint8_t* data, size_t size, ULONGLONG waitMs)
{
    const long ms = static_cast<long>(waitMs);
    timeval wait = { ms / 1000, (ms % 1000) * 1000 };
    fd_set readable;
    FD_ZERO(&readable);
    FD_SET(sock, &readable);
    if (select(0, &readable, nullptr, nullptr, &wait) <= 0)
        return 0;
    const int length = recv(sock, reinterpret_cast<char*>(data), static_cast<int>(size), 0);
    return (length > 0) ? length : 0;
}

/* true = this datagram is a good message of that kind: its header and payload. An answer is read whatever its version is:
   it can say that the versions differ */
template <class T> static bool Read(const uint8_t* data, size_t length, uint16_t messageId, MpsHeader& h, T& payload)
{
    uint32_t crc;
    if (length < sizeof h + sizeof payload + MPS_CRC_BYTES)
        return false;
    memcpy(&h, data, sizeof h);
    memcpy(&crc, data + length - MPS_CRC_BYTES, sizeof crc);
    if (h.sync[0] != MPS_SYNC_0 || h.sync[1] != MPS_SYNC_1 || h.sync[2] != MPS_SYNC_2 || h.sync[3] != MPS_SYNC_3 ||
        (h.versionMajor != MPS_VERSION_MAJOR && messageId != MPS_MSG_ACK) || h.messageId != messageId || h.headerLength < sizeof h || h.payloadLength < sizeof payload ||
        static_cast<uint64_t>(h.headerLength) + h.payloadLength + MPS_CRC_BYTES != length ||
        crc != MpsCrc32(0, data, length - MPS_CRC_BYTES))
        return false;
    memcpy(&payload, data + h.headerLength, sizeof payload);
    return true;
}

/* sends the message until its answer comes, and prints it */
static bool Send(SOCKET sock, const char* what, uint16_t messageId, uint32_t sequence, const Bytes& payload)
{
    static const char* const RESULTS[] = { "OK", "bad version", "unknown message", "bad length", "bad count", "bad position", "no room", "bad icon" };
    const Bytes message = Message(messageId, sequence, payload);
    printf("%-8s %5zu bytes  ", what, message.size());
    fflush(stdout);

    for (int i = 0; i < TRIES; i++) {
        if (send(sock, reinterpret_cast<const char*>(message.data()), static_cast<int>(message.size()), 0) == SOCKET_ERROR) {
            printf("not sent (error %d)\n", WSAGetLastError());
            return false;
        }
        const ULONGLONG end = GetTickCount64() + ANSWER_MS;
        for (ULONGLONG now; (now = GetTickCount64()) < end; ) {
            uint8_t data[2048];
            const size_t length = Receive(sock, data, sizeof data, end - now);
            MpsHeader h;
            MpsAck ack;
            if (!Read(data, length, MPS_MSG_ACK, h, ack) || ack.ackedSequence != sequence)
                continue;       /* a position in between, or nothing */
            printf("%s", ack.result < std::size(RESULTS) ? RESULTS[ack.result] : "refused");
            if (ack.result != MPS_ACK_OK)
                printf(" (result %d, detail %d)", ack.result, ack.detail);
            if (ack.result == MPS_ACK_BAD_VERSION)
                printf(": the MPS UDP plugin in SkyTouch is not of this program's interface version %d", MPS_VERSION_MAJOR);
            printf("\n");
            return ack.result == MPS_ACK_OK;
        }
    }
    printf("no answer\n");
    return false;
}

static void PrintAircraft(const MpsHeader& h, const MpsAircraft& a)
{
    const time_t seconds = static_cast<time_t>(h.timestampUtcMs / 1000);
    tm utc = {};
    gmtime_s(&utc, &seconds);
    printf("%02d:%02d:%02dZ  ", utc.tm_hour, utc.tm_min, utc.tm_sec);
    if (!(a.valid & MPS_AC_POSITION)) {
        printf("no position (GPS tracking off, or no fix)\n");
        return;
    }
    printf("lat %.6f  lng %.6f", a.latDeg, a.lngDeg);
    if (a.valid & MPS_AC_ALTITUDE)
        printf("  alt %.0f ft", a.altFt);
    if (a.valid & MPS_AC_SPEED)
        printf("  GS %.0f kt", a.groundSpeedKt);
    if (a.valid & MPS_AC_COURSE)
        printf("  course %03.0f", a.trueCourseDeg);
    if (a.valid & MPS_AC_HEADING)
        printf("  heading %03.0f", a.trueHeadingDeg);
    if (a.valid & MPS_AC_ATTITUDE)
        printf("  pitch %.1f  roll %.1f", a.pitchDeg, a.rollDeg);
    printf("\n");
}

/* every position SkyTouch sends, until Ctrl+C */
static void PrintPositions(SOCKET sock)
{
    printf("\nThe aircraft's position on UDP port %u (Ctrl+C ends):\n", STATION_PORT);
    ULONGLONG last = GetTickCount64();
    bool bQuiet = false;
    for (;;) {
        uint8_t data[2048];
        const size_t length = Receive(sock, data, sizeof data, 1000);
        MpsHeader h;
        MpsAircraft aircraft;
        if (Read(data, length, MPS_MSG_AIRCRAFT, h, aircraft)) {
            PrintAircraft(h, aircraft);
            last = GetTickCount64();
            bQuiet = false;
        }
        else if (!bQuiet && GetTickCount64() - last > QUIET_MS) {
            printf("Nothing for %d s: SkyTouch closed, the plugin off or its position rate 0? Waiting ...\n", QUIET_MS / 1000);
            bQuiet = true;
        }
        fflush(stdout);
    }
}

static int Run(const char* address)
{
    sockaddr_in to = {};
    to.sin_family = AF_INET;
    to.sin_port = htons(SKYTOUCH_PORT);
    if (inet_pton(AF_INET, address, &to.sin_addr) != 1) {
        printf("Not an IPv4 address: %s\nUse: mps_udp_send [SkyTouch's IP address]\n", address);
        return 1;
    }

    /* the station's port: the positions come to it, the answers to the port a message came from. SkyTouch on this computer:
       the loopback address only (no question from the Windows firewall) */
    sockaddr_in from = {};
    from.sin_family = AF_INET;
    from.sin_port = htons(STATION_PORT);
    if (to.sin_addr.s_net == 127)
        from.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    SOCKET sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock != INVALID_SOCKET && bind(sock, reinterpret_cast<sockaddr*>(&from), sizeof from) == SOCKET_ERROR) {
        printf("UDP port %u is in use: is another mps_udp_send or mps_udp_peer.py running?\n", STATION_PORT);
        return 1;
    }
    if (sock == INVALID_SOCKET || connect(sock, reinterpret_cast<sockaddr*>(&to), sizeof to) == SOCKET_ERROR) {
        printf("No UDP socket (error %d)\n", WSAGetLastError());
        return 1;
    }

    printf("To SkyTouch at %s, UDP port %u\n", address, SKYTOUCH_PORT);
    const bool bRoute = Send(sock, "Route", MPS_MSG_ROUTE, 1, RoutePayload());
    const bool bPolygon = Send(sock, "Polygon", MPS_MSG_POLYGON, 2, PolygonPayload());
    if (bRoute && bPolygon) {
        printf("On the map now, between Haifa and Tel Aviv.\n");
        PrintPositions(sock);
    }
    printf("If there was no answer: is SkyTouch open, the MPS UDP plugin on, its port %u and the station's IP address right?\n", SKYTOUCH_PORT);
    return 1;
}

int main(int argc, char** argv)
{
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        printf("No Windows sockets\n");
        return 1;
    }
    const int result = Run(argc > 1 ? argv[1] : "127.0.0.1");
    WSACleanup();

    /* started with a double click: the window would close at once */
    DWORD processes[2];
    if (GetConsoleProcessList(processes, 2) == 1) {
        printf("\nPress Enter to close.");
        getchar();
    }
    return result;
}
