/*
 * mps_udp - the mps sample (everything it does: ../mps/mps.c, included below) with a UDP link to a mission planning
 * station (MPS). The messages: mps_udp_icd.h, as tables ICD.md; a station to try it with: tools/mps_udp_peer.py.
 *
 *   Received: a ROUTE (at most 50 waypoints, each a nav log row) and POLYGONS (at most 150 vertices with altitudes, a
 *   colour, filled or not). They are drawn as they come (SkyPlugin_Poll: "draw" commands), on the 2D map and the 3D view.
 *   Sent: the AIRCRAFT's position, "sendRateHz" times a second, and an ACK to a message that asks for one.
 *
 *   Side menu: mps's Edit and Add target, and a group "UDP link":
 *     Received route    a dialog: the route's nav log, "Use as flight plan" (setRoute: SkyTouch asks the pilot first)
 *     Clear received    the route and the polygons removed
 *   Settings (Settings / Plugins): the ports, the station's address, whose datagrams are taken, the rate, the station number.
 *   Hidden while it runs: north up / heads up, instruments, terrain, holding, stopwatch, record.
 *
 * No thread of its own: the socket does not block, and SkyPlugin_Poll (10 times a second, also without GPS) reads what
 * came and sends what is due. Windows and Android only: a WebAssembly plugin has no network.
 */
#ifdef _WIN32
  #ifndef _CRT_SECURE_NO_WARNINGS
  #define _CRT_SECURE_NO_WARNINGS
  #endif
  #define WIN32_LEAN_AND_MEAN
  #include <winsock2.h>
  #include <ws2tcpip.h>
  #include <windows.h>
  typedef SOCKET Socket;
  #define NO_SOCKET INVALID_SOCKET
#else
  #include <arpa/inet.h>
  #include <errno.h>
  #include <fcntl.h>
  #include <netinet/in.h>
  #include <sys/socket.h>
  #include <time.h>
  #include <unistd.h>
  typedef int Socket;
  #define NO_SOCKET (-1)
#endif
#include <stdarg.h>
#include "skytouch_plugin.h"
#include "mps_udp_icd.h"

/* ---- the mps sample: its functions of the plugin interface become functions of this file (Mps_...), called below ---- */
#undef SKYPLUGIN_EXPORT
#define SKYPLUGIN_EXPORT static
#define SkyPlugin_ApiVersion      Mps_ApiVersion
#define SkyPlugin_Init            Mps_Init
#define SkyPlugin_GetVersion      Mps_GetVersion
#define SkyPlugin_Setup           Mps_Setup
#define SkyPlugin_SetupUI         Mps_SetupUI
#define SkyPlugin_ExecuteFrame    Mps_ExecuteFrame
#define SkyPlugin_Close           Mps_Close
#define SkyPlugin_UIButtonPressed Mps_UIButtonPressed
#define SkyPlugin_PickOnMap       Mps_PickOnMap
#include "../mps/mps.c"
#undef SkyPlugin_ApiVersion
#undef SkyPlugin_Init
#undef SkyPlugin_GetVersion
#undef SkyPlugin_Setup
#undef SkyPlugin_SetupUI
#undef SkyPlugin_ExecuteFrame
#undef SkyPlugin_Close
#undef SkyPlugin_UIButtonPressed
#undef SkyPlugin_PickOnMap
#undef SKYPLUGIN_EXPORT
#ifdef _WIN32
  #define SKYPLUGIN_EXPORT __declspec(dllexport)
#else
  #define SKYPLUGIN_EXPORT __attribute__((visibility("default")))
#endif

#define DEFAULT_LISTEN_PORT 45500
#define DEFAULT_PEER_PORT   45501
#define DEFAULT_PEER        "127.0.0.1"
#define MAX_POLYGONS        32
#define POSITION_MAX_AGE_MS 10000       /* an older position is sent as not valid */
#define REOPEN_MS           5000        /* a port that could not be opened is tried again */
#define DATAGRAMS_PER_POLL  64
#define ROUTE_DRAWING       "udpRoute"
#define ROUTE_COLOR         "#e040fb"
#define GC_STEP_NM          10.0        /* a leg is drawn along its great circle: a point every 10 NM, */
#define GC_MAX_STEPS        30          /* at most 30 a leg */
#define MAX_ICON_GROUPS     64          /* different icon + size: one symbol drawing each */
#define ICON_DRAWINGS_PER_POLL 8

/* ---- what came ---- */

static struct {
    int bThere;
    MpsRoute head;
    MpsWaypoint wp[MPS_MAX_WAYPOINTS];
} route;
static int bRouteDirty = 0;                 /* its drawing has to be made again */

typedef struct RxPolygon {
    int bThere, bDirty;
    MpsPolygon head;
    MpsVertex v[MPS_MAX_VERTICES];
} RxPolygon;
static RxPolygon polygons[MAX_POLYGONS];

/* the symbols: a drawing has one picture and one size, so the points of the route and of every polygon are drawn in
   groups of the same icon and size ("udpIcon0" ..) */
typedef struct IconGroup { char file[MPS_ICON_CHARS + 5]; int sizePx; } IconGroup;
static IconGroup iconGroups[MAX_ICON_GROUPS];
static int iconGroupCount = 0;
static uint32_t iconSent[MAX_ICON_GROUPS];  /* the CRC of each drawing as it was sent, 0 = there is none */
static int bIconsDirty = 0, iconNext = 0;   /* to be looked at again, from this group on */

static char notice[160];                    /* a toast for the next Poll; "" = none */

/* ---- the link ---- */

static Socket sock = NO_SOCKET;
static int bOpenWanted = 0;
static uint64_t openAgainMs = 0;            /* MonotonicMs of the next try */
static struct sockaddr_in peer;
static int bPeerOK = 0, bOnlyPeer = 1, listenPort = DEFAULT_LISTEN_PORT, ownId = 1;
static double sendRateHz = 1;
static char linkError[120];
static uint32_t txSequence = 0, received = 0, sent = 0, dropped = 0;
static uint64_t nextSendMs = 0;
static SkyFrame lastFrame;
static uint64_t lastFrameMs = 0;            /* MonotonicMs; 0 = no position yet */
static int bPolled = 0;

static uint8_t rx[65536];
static uint8_t tx[sizeof(MpsHeader) + sizeof(MpsAircraft) + MPS_CRC_BYTES];
static char pollAnswer[262144];
static char routeAnswer[65536];

/* ---- time ---- */

static uint64_t MonotonicMs(void)
{
#ifdef _WIN32
    return GetTickCount64() + 1;
#else
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000 + 1;
#endif
}

static uint64_t UtcMs(void)
{
#ifdef _WIN32
    FILETIME f;
    GetSystemTimeAsFileTime(&f);        /* 100 ns since 1601 */
    return ((((uint64_t)f.dwHighDateTime << 32) | f.dwLowDateTime) / 10000) - 11644473600000ULL;
#else
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000;
#endif
}

/* ---- texts ---- */

/* a text being made; bFull: it did not fit (then it is not used) */
typedef struct Text { char* p; size_t size, n; int bFull; } Text;

static void Add(Text* t, const char* format, ...)
{
    va_list args;
    int n;
    if (t->bFull)
        return;
    va_start(args, format);
    n = vsnprintf(t->p + t->n, t->size - t->n, format, args);
    va_end(args);
    if ((n < 0) || ((size_t)n >= t->size - t->n))
        t->bFull = 1;
    else
        t->n += (size_t)n;
}

/* a text field of a message (perhaps without an ending 0) safe for JSON and HTML; out holds at least size + 1 */
static void FieldText(const char* field, int size, char* out)
{
    char copy[64];
    memcpy(copy, field, (size_t)size);
    copy[size] = 0;
    CleanText(copy, out, size + 1, 0);
}

/* a finite number, else NaN */
static double Known(double v) { return isfinite(v) ? v : NAN; }

/* ---- the socket ---- */

static void CloseSocket(void)
{
    if (sock == NO_SOCKET)
        return;
#ifdef _WIN32
    closesocket(sock);
#else
    close(sock);
#endif
    sock = NO_SOCKET;
}

static int SocketError(void)
{
#ifdef _WIN32
    return WSAGetLastError();
#else
    return errno;
#endif
}

static void OpenSocket(void)
{
    struct sockaddr_in a;
    int on = 1;
    CloseSocket();
    openAgainMs = MonotonicMs() + REOPEN_MS;
    sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock == NO_SOCKET) {
        snprintf(linkError, sizeof linkError, "no UDP socket (error %d)", SocketError());
        return;
    }
    setsockopt(sock, SOL_SOCKET, SO_BROADCAST, (const char*)&on, sizeof on);    /* the peer may be a broadcast address */
#ifdef _WIN32
    {
        u_long nonBlocking = 1;
        BOOL bReset = FALSE;
        DWORD bytes = 0;
        ioctlsocket(sock, FIONBIO, &nonBlocking);
        /* else a send to a port nobody listens on makes the next recvfrom fail (SIO_UDP_CONNRESET) */
        WSAIoctl(sock, _WSAIOW(IOC_VENDOR, 12), &bReset, sizeof bReset, NULL, 0, &bytes, NULL, NULL);
    }
#else
    fcntl(sock, F_SETFL, fcntl(sock, F_GETFL, 0) | O_NONBLOCK);
#endif
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    a.sin_port = htons((uint16_t)listenPort);
    if (bind(sock, (struct sockaddr*)&a, sizeof a) != 0) {
        snprintf(linkError, sizeof linkError, "UDP port %d can not be opened (error %d)", listenPort, SocketError());
        CloseSocket();
        return;
    }
    linkError[0] = 0;
}

/* sends one message: header, payload, CRC (payload at most sizeof(MpsAircraft)) */
static void Send(uint16_t messageId, const void* payload, uint32_t length, const struct sockaddr_in* to, uint16_t destinationId)
{
    MpsHeader h;
    uint32_t crc, total = (uint32_t)sizeof h + length;
    if ((sock == NO_SOCKET) || (total + MPS_CRC_BYTES > sizeof tx))
        return;
    memset(&h, 0, sizeof h);
    h.sync[0] = MPS_SYNC_0; h.sync[1] = MPS_SYNC_1; h.sync[2] = MPS_SYNC_2; h.sync[3] = MPS_SYNC_3;
    h.versionMajor = MPS_VERSION_MAJOR;
    h.versionMinor = MPS_VERSION_MINOR;
    h.headerLength = sizeof h;
    h.messageId = messageId;
    h.payloadLength = length;
    h.sequence = ++txSequence;
    h.sourceId = (uint16_t)ownId;
    h.destinationId = destinationId;
    h.timestampUtcMs = UtcMs();
    memcpy(tx, &h, sizeof h);
    memcpy(tx + sizeof h, payload, length);
    crc = MpsCrc32(0, tx, total);
    memcpy(tx + total, &crc, sizeof crc);
    if (sendto(sock, (const char*)tx, (int)(total + MPS_CRC_BYTES), 0, (const struct sockaddr*)to, sizeof *to) == (int)(total + MPS_CRC_BYTES))
        sent++;
}

static void SendAircraft(void)
{
    MpsAircraft a;
    uint64_t age = (lastFrameMs != 0) ? MonotonicMs() - lastFrameMs : 0xFFFFFFFFu;
    a.valid = 0;
    a.ageMs = (age < 0xFFFFFFFFu) ? (uint32_t)age : 0xFFFFFFFFu;
    a.latDeg = a.lngDeg = NAN;
    a.altFt = a.trueHeadingDeg = a.pitchDeg = a.rollDeg = a.groundSpeedKt = a.trueCourseDeg = NAN;
    if ((lastFrameMs != 0) && (age <= POSITION_MAX_AGE_MS) && ValidPlace(lastFrame.latDeg, lastFrame.lngDeg)) {
        a.valid |= MPS_AC_POSITION;
        a.latDeg = lastFrame.latDeg;
        a.lngDeg = lastFrame.lngDeg;
        if (isfinite(lastFrame.altFt)) { a.valid |= MPS_AC_ALTITUDE; a.altFt = (float)lastFrame.altFt; }
        if (isfinite(lastFrame.yawDeg)) { a.valid |= MPS_AC_HEADING; a.trueHeadingDeg = (float)lastFrame.yawDeg; }
        if (isfinite(lastFrame.pitchDeg) && isfinite(lastFrame.rollDeg)) {
            a.valid |= MPS_AC_ATTITUDE;
            a.pitchDeg = (float)lastFrame.pitchDeg;
            a.rollDeg = (float)lastFrame.rollDeg;
        }
        if (isfinite(lastFrame.speedK)) { a.valid |= MPS_AC_SPEED; a.groundSpeedKt = (float)lastFrame.speedK; }
        if (isfinite(lastFrame.courseDeg)) { a.valid |= MPS_AC_COURSE; a.trueCourseDeg = (float)lastFrame.courseDeg; }
    }
    Send(MPS_MSG_AIRCRAFT, &a, sizeof a, &peer, MPS_ID_ANY);
}

/* ---- the icons ---- */

/* the picture's file of an icon field: 1 = file holds it, 0 = empty (no symbol), -1 = not a name */
static int IconFile(const char* field, char file[MPS_ICON_CHARS + 5])
{
    static const char* endings[] = { "svg", "png", "jpg", "jpeg" };
    const char* dot;
    int i, k;
    memcpy(file, field, MPS_ICON_CHARS);
    file[MPS_ICON_CHARS] = 0;
    if (file[0] == 0)
        return 0;
    for (i = 0; file[i] != 0; i++)
        if (!(((file[i] >= 'a') && (file[i] <= 'z')) || ((file[i] >= 'A') && (file[i] <= 'Z')) || ((file[i] >= '0') && (file[i] <= '9')) ||
              (file[i] == '_') || (file[i] == '-') || (file[i] == '.')))
            return -1;
    dot = strrchr(file, '.');
    if (dot == NULL) {
        strcpy(file + i, ".svg");
        return 1;
    }
    if (dot == file)
        return -1;
    for (k = 0; k < (int)(sizeof endings / sizeof endings[0]); k++)
        if (strcmp(dot + 1, endings[k]) == 0)
            return 1;
    return -1;
}

static int HasIcon(const char* field) { return field[0] != 0; }

/* ---- the messages received ---- */

static uint8_t TakeRoute(const uint8_t* p, uint32_t length, int32_t* detail)
{
    static MpsWaypoint wp[MPS_MAX_WAYPOINTS];
    MpsRoute head;
    char file[MPS_ICON_CHARS + 5];
    int i, bNew;
    if (length < sizeof head)
        return MPS_ACK_BAD_LENGTH;
    memcpy(&head, p, sizeof head);
    if ((head.waypointCount == 1) || (head.waypointCount > MPS_MAX_WAYPOINTS))
        return MPS_ACK_BAD_COUNT;
    if (length != sizeof head + head.waypointCount * sizeof(MpsWaypoint))
        return MPS_ACK_BAD_LENGTH;
    memset(wp, 0, sizeof wp);
    memcpy(wp, p + sizeof head, head.waypointCount * sizeof(MpsWaypoint));
    for (i = 0; i < head.waypointCount; i++)
        if (!ValidPlace(wp[i].latDeg, wp[i].lngDeg)) {
            *detail = i;
            return MPS_ACK_BAD_POSITION;
        }
    for (i = 0; i < head.waypointCount; i++)
        if (IconFile(wp[i].icon, file) < 0) {
            *detail = i;
            return MPS_ACK_BAD_ICON;
        }
    if (head.waypointCount == 0) {
        if (route.bThere) {
            route.bThere = 0;
            bRouteDirty = 1;
            snprintf(notice, sizeof notice, "The route was removed by the station");
        }
        return MPS_ACK_OK;
    }
    if (route.bThere && (memcmp(&route.head, &head, sizeof head) == 0) && (memcmp(route.wp, wp, sizeof wp) == 0))
        return MPS_ACK_OK;      /* the same again */
    /* told to the pilot when it goes somewhere else, not when its times or fuel are updated */
    bNew = !route.bThere || (route.head.routeId != head.routeId) || (route.head.waypointCount != head.waypointCount);
    for (i = 0; !bNew && (i < head.waypointCount); i++)
        bNew = (route.wp[i].latDeg != wp[i].latDeg) || (route.wp[i].lngDeg != wp[i].lngDeg);
    route.bThere = 1;
    route.head = head;
    memcpy(route.wp, wp, sizeof wp);
    bRouteDirty = 1;
    if (bNew) {
        char name[33];
        FieldText(head.name, sizeof head.name, name);
        snprintf(notice, sizeof notice, "Route %s%sreceived: %d waypoints (UDP link, Received route)", name, (name[0] != 0) ? " " : "", (int)head.waypointCount);
    }
    return MPS_ACK_OK;
}

static void RemovePolygon(RxPolygon* g)
{
    if (g->bThere) {
        g->bThere = 0;
        g->bDirty = 1;          /* its drawing goes */
    }
}

static uint8_t TakePolygon(const uint8_t* p, uint32_t length, int32_t* detail)
{
    static MpsVertex v[MPS_MAX_VERTICES];
    MpsPolygon head;
    RxPolygon* g = NULL;
    char file[MPS_ICON_CHARS + 5];
    int i;
    if (length < sizeof head)
        return MPS_ACK_BAD_LENGTH;
    memcpy(&head, p, sizeof head);
    if ((head.vertexCount == 1) || (head.vertexCount == 2) || (head.vertexCount > MPS_MAX_VERTICES))
        return MPS_ACK_BAD_COUNT;
    if (length != sizeof head + head.vertexCount * sizeof(MpsVertex))
        return MPS_ACK_BAD_LENGTH;
    memset(v, 0, sizeof v);
    memcpy(v, p + sizeof head, head.vertexCount * sizeof(MpsVertex));
    for (i = 0; i < head.vertexCount; i++)
        if (!ValidPlace(v[i].latDeg, v[i].lngDeg)) {
            *detail = i;
            return MPS_ACK_BAD_POSITION;
        }
    for (i = 0; i < head.vertexCount; i++)
        if (IconFile(v[i].icon, file) < 0) {
            *detail = i;
            return MPS_ACK_BAD_ICON;
        }
    if (head.vertexCount == 0) {
        for (i = 0; i < MAX_POLYGONS; i++)
            if ((head.polygonId == MPS_ALL_POLYGONS) || (polygons[i].head.polygonId == head.polygonId))
                RemovePolygon(&polygons[i]);
        return MPS_ACK_OK;
    }
    if (head.polygonId == MPS_ALL_POLYGONS)
        return MPS_ACK_BAD_COUNT;       /* that number is only for removing */
    for (i = 0; (g == NULL) && (i < MAX_POLYGONS); i++)
        if (polygons[i].bThere && (polygons[i].head.polygonId == head.polygonId))
            g = &polygons[i];
    if ((g != NULL) && (memcmp(&g->head, &head, sizeof head) == 0) && (memcmp(g->v, v, sizeof v) == 0))
        return MPS_ACK_OK;
    if (g == NULL) {
        char name[33];
        for (i = 0; (g == NULL) && (i < MAX_POLYGONS); i++)
            if (!polygons[i].bThere)
                g = &polygons[i];
        if (g == NULL) {
            *detail = MAX_POLYGONS;
            return MPS_ACK_NO_ROOM;
        }
        FieldText(head.name, sizeof head.name, name);
        if (notice[0] == 0)
            snprintf(notice, sizeof notice, "Polygon %s%sreceived: %d points", name, (name[0] != 0) ? " " : "", (int)head.vertexCount);
    }
    g->bThere = g->bDirty = 1;
    g->head = head;
    memcpy(g->v, v, sizeof v);
    return MPS_ACK_OK;
}

static void TakeDatagram(const uint8_t* d, uint32_t length, const struct sockaddr_in* from)
{
    MpsHeader h;
    MpsAck ack;
    uint32_t crc;
    if (bOnlyPeer && (!bPeerOK || (from->sin_addr.s_addr != peer.sin_addr.s_addr)))
        { dropped++; return; }
    if (length < sizeof h + MPS_CRC_BYTES)
        { dropped++; return; }
    memcpy(&h, d, sizeof h);
    if ((h.sync[0] != MPS_SYNC_0) || (h.sync[1] != MPS_SYNC_1) || (h.sync[2] != MPS_SYNC_2) || (h.sync[3] != MPS_SYNC_3) ||
        (h.headerLength < sizeof h) || (h.payloadLength > length) ||
        ((uint64_t)h.headerLength + h.payloadLength + MPS_CRC_BYTES != length))
        { dropped++; return; }
    memcpy(&crc, d + length - MPS_CRC_BYTES, sizeof crc);
    if (crc != MpsCrc32(0, d, length - MPS_CRC_BYTES))
        { dropped++; return; }
    if ((h.destinationId != MPS_ID_ANY) && (h.destinationId != ownId))
        return;                 /* for another station */
    received++;
    memset(&ack, 0, sizeof ack);
    ack.detail = -1;
    if (h.versionMajor != MPS_VERSION_MAJOR)
        ack.result = MPS_ACK_BAD_VERSION;
    else if (h.messageId == MPS_MSG_ROUTE)
        ack.result = TakeRoute(d + h.headerLength, h.payloadLength, &ack.detail);
    else if (h.messageId == MPS_MSG_POLYGON)
        ack.result = TakePolygon(d + h.headerLength, h.payloadLength, &ack.detail);
    else
        ack.result = MPS_ACK_UNKNOWN_MESSAGE;
    if (h.flags & MPS_FLAG_ACK_REQUESTED) {
        ack.ackedSequence = h.sequence;
        ack.ackedMessageId = h.messageId;
        Send(MPS_MSG_ACK, &ack, sizeof ack, from, h.sourceId);
    }
}

/* reads what came and sends what is due; never waits */
static void ServiceLink(void)
{
    uint64_t now = MonotonicMs();
    int i;
    if (bOpenWanted && (sock == NO_SOCKET) && (now >= openAgainMs))
        OpenSocket();
    if (sock == NO_SOCKET)
        return;
    for (i = 0; i < DATAGRAMS_PER_POLL; i++) {
        struct sockaddr_in from;
        socklen_t fromLength = sizeof from;
        int n = (int)recvfrom(sock, (char*)rx, sizeof rx, 0, (struct sockaddr*)&from, &fromLength);
        if (n < 0)
            break;              /* nothing more */
        TakeDatagram(rx, (uint32_t)n, &from);
    }
    if (bPeerOK && (sendRateHz > 0) && (now >= nextSendMs)) {
        uint64_t period = (uint64_t)(1000 / sendRateHz + 0.5);
        /* on its own beat, not later and later; after a pause from now on */
        nextSendMs = ((nextSendMs != 0) && (now - nextSendMs < period)) ? nextSendMs + period : now + period;
        SendAircraft();
    }
}

/* ---- settings ---- */

static double NumberSetting(const char* key, double byDefault, double least, double most)
{
    const char* s = host->GetSetting(host, key);
    char* end;
    double v;
    if ((s == NULL) || (s[0] == 0))
        return byDefault;
    v = strtod(s, &end);
    if ((end == s) || !isfinite(v))
        return byDefault;
    return (v < least) ? least : (v > most) ? most : v;
}

static void ReadSettings(void)
{
    const char* s;
    char address[64];
    int port = (int)NumberSetting("listenPort", DEFAULT_LISTEN_PORT, 1, 65535);
    sendRateHz = NumberSetting("sendRateHz", 1, 0, 10);
    ownId = (int)NumberSetting("stationId", 1, 0, 65534);
    s = host->GetSetting(host, "onlyPeer");
    bOnlyPeer = (s == NULL) || (strcmp(s, "false") != 0);
    s = host->GetSetting(host, "peerAddress");
    snprintf(address, sizeof address, "%s", ((s != NULL) && (s[0] != 0)) ? s : DEFAULT_PEER);
    memset(&peer, 0, sizeof peer);
    peer.sin_family = AF_INET;
    peer.sin_port = htons((uint16_t)NumberSetting("peerPort", DEFAULT_PEER_PORT, 1, 65535));
    bPeerOK = inet_pton(AF_INET, address, &peer.sin_addr) == 1;
    nextSendMs = 0;
    if ((port != listenPort) || (sock == NO_SOCKET)) {
        CloseSocket();
        listenPort = port;
        openAgainMs = 0;        /* at the next Poll */
    }
}

/* ---- drawings ---- */

/* the points of the great circle from a to b without b, "[lat,lng,alt]," each; the first with the label */
static void AddLeg(Text* t, double lat1, double lng1, double alt1, double lat2, double lng2, double alt2, const char* label)
{
    double la1 = lat1 * PI / 180, lo1 = lng1 * PI / 180, la2 = lat2 * PI / 180, lo2 = lng2 * PI / 180;
    double s = sin((la2 - la1) / 2), u = sin((lo2 - lo1) / 2);
    double h = s * s + cos(la1) * cos(la2) * u * u;
    double d = 2 * asin(sqrt(h < 1 ? h : 1));                   /* the angle between them */
    int i, steps = (int)ceil(d * EARTH_RADIUS_M / 1852 / GC_STEP_NM);
    if ((steps < 1) || (sin(d) < 1e-12))
        steps = 1;
    if (steps > GC_MAX_STEPS)
        steps = GC_MAX_STEPS;
    for (i = 0; i < steps; i++) {
        double f = (double)i / steps, lat = lat1, lng = lng1, alt = alt1 + (alt2 - alt1) * f;
        if (i > 0) {
            double a = sin((1 - f) * d) / sin(d), b = sin(f * d) / sin(d);
            double x = a * cos(la1) * cos(lo1) + b * cos(la2) * cos(lo2);
            double y = a * cos(la1) * sin(lo1) + b * cos(la2) * sin(lo2);
            double z = a * sin(la1) + b * sin(la2);
            lat = atan2(z, sqrt(x * x + y * y)) * 180 / PI;
            lng = atan2(y, x) * 180 / PI;
        }
        else
            alt = alt1;
        Add(t, "[%.7f,%.7f,", lat, lng);
        if (isfinite(alt)) Add(t, "%.0f", alt); else Add(t, "null");
        if ((i == 0) && (label != NULL) && (label[0] != 0)) Add(t, ",\"%s\"", label);
        Add(t, "],");
    }
}

static void WaypointLabel(const MpsWaypoint* w, char label[40])
{
    char name[17];
    FieldText(w->name, sizeof w->name, name);
    if (isfinite(w->altFt))
        snprintf(label, 40, "%s %.0f ft", name, w->altFt);
    else
        snprintf(label, 40, "%s", name);
}

/* a point with an icon has its label under its symbol (AddIconDrawing), not under the line */
static void AddRouteDrawing(Text* t)
{
    int i;
    Add(t, "{\"command\":\"draw\",\"drawing\":\"" ROUTE_DRAWING "\",\"kind\":\"polyline\",\"color\":\"" ROUTE_COLOR "\",\"widthPx\":4,\"points\":[");
    for (i = 0; route.bThere && (i < route.head.waypointCount); i++) {
        const MpsWaypoint* w = &route.wp[i];
        const MpsWaypoint* next = (i + 1 < route.head.waypointCount) ? &route.wp[i + 1] : w;
        char label[40];
        WaypointLabel(w, label);
        AddLeg(t, w->latDeg, w->lngDeg, Known(w->altFt), next->latDeg, next->lngDeg, Known(next->altFt), HasIcon(w->icon) ? NULL : label);
    }
    if (route.bThere && !t->bFull)
        t->n--;                 /* the last comma */
    Add(t, "]}");
}

static void AddPolygonDrawing(Text* t, int slot)
{
    const RxPolygon* g = &polygons[slot];
    int i, count = g->bThere ? g->head.vertexCount : 0;
    char name[33];
    FieldText(g->head.name, sizeof g->head.name, name);
    Add(t, "{\"command\":\"draw\",\"drawing\":\"udpPolygon%d\",\"kind\":\"polygon\",\"color\":\"#%02x%02x%02x\",\"widthPx\":%d,\"filled\":%s",
        slot, g->head.red, g->head.green, g->head.blue, (g->head.lineWidthPx != 0) ? g->head.lineWidthPx : 3,
        (g->head.flags & MPS_POLYGON_FILLED) ? "true" : "false");
    if (g->head.fillAlpha != 0)
        Add(t, ",\"fillOpacity\":%.3f", g->head.fillAlpha / 255.0);
    Add(t, ",\"points\":[");
    for (i = 0; i < count; i++) {
        const MpsVertex* a = &g->v[i];
        const MpsVertex* b = &g->v[(i + 1) % count];
        AddLeg(t, a->latDeg, a->lngDeg, Known(a->altFt), b->latDeg, b->lngDeg, Known(b->altFt), ((i == 0) && !HasIcon(a->icon)) ? name : NULL);
    }
    if ((count > 0) && !t->bFull)
        t->n--;
    Add(t, "]}");
}

/* the points that have a symbol, one after the other: the route's, then the polygons' */
typedef struct IconPoint {
    int slot, i;                /* where it is: slot -1 = the route; start with { -1, -1 } */
    double lat, lng, alt;
    IconGroup icon;
    char label[40];
} IconPoint;

static int NextIcon(IconPoint* p)
{
    for (;;) {
        int count = (p->slot < 0) ? (route.bThere ? route.head.waypointCount : 0) : (polygons[p->slot].bThere ? polygons[p->slot].head.vertexCount : 0);
        const char* field;
        int size;
        if (++p->i >= count) {
            p->i = -1;
            if (++p->slot >= MAX_POLYGONS)
                return 0;
            continue;
        }
        p->label[0] = 0;
        if (p->slot < 0) {
            const MpsWaypoint* w = &route.wp[p->i];
            field = w->icon; size = w->iconSizePx; p->lat = w->latDeg; p->lng = w->lngDeg; p->alt = Known(w->altFt);
            if (HasIcon(field))
                WaypointLabel(w, p->label);
        }
        else {
            const RxPolygon* g = &polygons[p->slot];
            const MpsVertex* v = &g->v[p->i];
            field = v->icon; size = v->iconSizePx; p->lat = v->latDeg; p->lng = v->lngDeg; p->alt = Known(v->altFt);
            if (HasIcon(field) && (p->i == 0))
                FieldText(g->head.name, sizeof g->head.name, p->label);
        }
        if (IconFile(field, p->icon.file) <= 0)
            continue;
        p->icon.sizePx = (size == 0) ? MPS_ICON_DEFAULT_PX : (size < 8) ? 8 : (size > 128) ? 128 : size;
        return 1;
    }
}

static int SameIcon(const IconGroup* a, const IconGroup* b) { return (a->sizePx == b->sizePx) && (strcmp(a->file, b->file) == 0); }

static void FindIconGroups(void)
{
    IconPoint p;
    int k;
    p.slot = p.i = -1;
    iconGroupCount = 0;
    while (NextIcon(&p)) {
        for (k = 0; (k < iconGroupCount) && !SameIcon(&iconGroups[k], &p.icon); k++) { }
        if (k < iconGroupCount)
            continue;
        if (iconGroupCount == MAX_ICON_GROUPS) {
            if (notice[0] == 0)
                snprintf(notice, sizeof notice, "More than %d different icons and sizes: the others are not shown", MAX_ICON_GROUPS);
            return;
        }
        iconGroups[iconGroupCount++] = p.icon;
    }
}

/* group k's symbols; no such group any more = its drawing removed */
static void AddIconDrawing(Text* t, int k)
{
    IconPoint p;
    int n = 0;
    p.slot = p.i = -1;
    if (k >= iconGroupCount) {
        Add(t, "{\"command\":\"draw\",\"drawing\":\"udpIcon%d\",\"points\":[]}", k);
        return;
    }
    Add(t, "{\"command\":\"draw\",\"drawing\":\"udpIcon%d\",\"kind\":\"symbol\",\"color\":\"" ROUTE_COLOR "\",\"image\":\"%s\",\"sizePx\":%d,\"points\":[",
        k, iconGroups[k].file, iconGroups[k].sizePx);
    while (NextIcon(&p)) {
        if (!SameIcon(&p.icon, &iconGroups[k]))
            continue;
        Add(t, "%s[%.7f,%.7f,", (n++ > 0) ? "," : "", p.lat, p.lng);
        if (isfinite(p.alt)) Add(t, "%.0f", p.alt); else Add(t, "null");
        if (p.label[0] != 0) Add(t, ",\"%s\"", p.label);
        Add(t, "]");
    }
    Add(t, "]}");
}

/* the symbol drawings that are not as they were sent, some a Poll; what does not fit waits for the next one */
static void AddIconDrawings(Text* t)
{
    int made = 0;
    if (t->bFull)
        return;
    FindIconGroups();
    for (; (iconNext < MAX_ICON_GROUPS) && (made < ICON_DRAWINGS_PER_POLL); iconNext++) {
        size_t before = t->n, start;
        uint32_t crc;
        if ((iconNext >= iconGroupCount) && (iconSent[iconNext] == 0))
            continue;
        if (t->n > 1)
            Add(t, ",");
        start = t->n;
        AddIconDrawing(t, iconNext);
        if (t->bFull) {
            t->bFull = 0;
            t->n = before;
            return;
        }
        crc = MpsCrc32(0, t->p + start, t->n - start) | 1;
        if (crc == iconSent[iconNext]) {
            t->n = before;
            continue;
        }
        iconSent[iconNext] = (iconNext < iconGroupCount) ? crc : 0;
        made++;
    }
    if (iconNext == MAX_ICON_GROUPS)
        iconNext = bIconsDirty = 0;
}

static const char* ClearReceived(void)
{
    int i;
    route.bThere = 0;
    bRouteDirty = 1;
    for (i = 0; i < MAX_POLYGONS; i++)
        RemovePolygon(&polygons[i]);
    notice[0] = 0;
    return "[{\"command\":\"closeDialog\",\"id\":\"udpRoute\"},{\"command\":\"toast\",\"type\":\"info\",\"text\":\"The received route and polygons were removed\"}]";
}

/* ---- the received route: its dialog and its route text ---- */

static void Cell(Text* t, const char* format, double v)
{
    Add(t, "<td style='text-align:right;padding:2px 6px'>");
    if (isfinite(v))
        Add(t, format, v);
    Add(t, "</td>");
}

static const char* RouteDialog(void)
{
    static const char* units[] = { "gal", "kg", "lb", "L" };
    static const char* titles[] = { "Airway", "Alt ft", "Track M", "Dist NM", "TAS", "GS", "Wind", "Leg min", "ETA", "Fuel" };
    Text t = { routeAnswer, sizeof routeAnswer, 0, 0 };
    const MpsWaypoint* last;
    char name[33];
    int i;
    if (!route.bThere)
        return "{\"command\":\"toast\",\"type\":\"info\",\"text\":\"No route was received yet\"}";
    last = &route.wp[route.head.waypointCount - 1];
    FieldText(route.head.name, sizeof route.head.name, name);
    Add(&t, "{\"command\":\"dialogBox\",\"id\":\"udpRoute\",\"caption\":\"Received route %s\",\"widthPx\":720,\"html\":\"", name);
    Add(&t, "<p>%d waypoints", (int)route.head.waypointCount);
    if (isfinite(last->accDistNM)) Add(&t, ", %.0f NM", last->accDistNM);
    if (isfinite(last->accMin)) Add(&t, ", %d:%02d h", (int)(last->accMin + 0.5) / 60, (int)(last->accMin + 0.5) % 60);
    if (isfinite(last->accFuel)) Add(&t, ", fuel %.1f %s", last->accFuel, units[route.head.fuelUnit & 3]);
    Add(&t, "</p><div style='overflow:auto;max-height:55vh'><table style='border-collapse:collapse;white-space:nowrap;font-size:0.85em'><tr><th style='text-align:left;padding:2px 6px'>Waypoint</th>");
    for (i = 0; i < (int)(sizeof titles / sizeof titles[0]); i++)
        Add(&t, "<th style='text-align:right;padding:2px 6px'>%s</th>", titles[i]);
    Add(&t, "</tr>");
    for (i = 0; i < route.head.waypointCount; i++) {
        const MpsWaypoint* w = &route.wp[i];
        char wpName[17], airway[17];
        FieldText(w->name, sizeof w->name, wpName);
        FieldText(w->airway, sizeof w->airway, airway);
        Add(&t, "<tr><td style='padding:2px 6px'><b>%s</b></td><td style='text-align:right;padding:2px 6px'>%s</td>", wpName, airway);
        Cell(&t, "%.0f", w->altFt);
        Cell(&t, "%03.0f", w->magTrackDeg);
        Cell(&t, "%.1f", w->distNM);
        Cell(&t, "%.0f", w->tasKt);
        Cell(&t, "%.0f", w->gsKt);
        Add(&t, "<td style='text-align:right;padding:2px 6px'>");
        if (isfinite(w->windDirMagDeg) && isfinite(w->windKt))
            Add(&t, "%03.0f/%.0f", w->windDirMagDeg, w->windKt);
        Add(&t, "</td>");
        Cell(&t, "%.0f", w->legMin);
        Add(&t, "<td style='text-align:right;padding:2px 6px'>");
        if (w->etaUtcMs != 0)
            Add(&t, "%02d:%02dZ", (int)(w->etaUtcMs / 3600000 % 24), (int)(w->etaUtcMs / 60000 % 60));
        Add(&t, "</td>");
        Cell(&t, "%.1f", w->fuel);
        Add(&t, "</tr>");
    }
    Add(&t, "</table></div><p style='display:flex;gap:8px;justify-content:flex-end'><button name='udpRouteClose'>Close</button>"
        "<button name='udpRouteUse'>Use as flight plan</button></p>\"}");
    return t.bFull ? NULL : routeAnswer;
}

/* a place as SkyTouch's route text has it: N32.30.000,E034.57.000 (degrees, minutes, whole seconds) */
static void PlaceText(double lat, double lng, char* out, size_t size)
{
    long a = lround(fabs(lat) * 3600), o = lround(fabs(lng) * 3600);
    snprintf(out, size, "%c%02ld.%02ld.%03ld,%c%03ld.%02ld.%03ld", (lat >= 0) ? 'N' : 'S', a / 3600, a % 3600 / 60, a % 60,
        (lng >= 0) ? 'E' : 'W', o / 3600, o % 3600 / 60, o % 60);
}

/* the route as SkyTouch's route text: published points by their ident, the others by their place; no altitudes (the
   route text has none) */
static const char* UseRoute(void)
{
    Text t = { routeAnswer, sizeof routeAnswer, 0, 0 };
    int i, n = 0;
    if (!route.bThere)
        return "{\"command\":\"toast\",\"type\":\"info\",\"text\":\"The route is not there any more\"}";
    Add(&t, "[{\"command\":\"closeDialog\",\"id\":\"udpRoute\"},{\"command\":\"setRoute\",\"route\":\"");
    for (i = 0; i < route.head.waypointCount; i++) {
        const MpsWaypoint* w = &route.wp[i];
        char field[17], ident[16], place[32];
        if ((w->type == MPS_WP_TOC) || (w->type == MPS_WP_TOD))
            continue;
        memcpy(field, w->name, sizeof w->name);
        field[sizeof w->name] = 0;
        CleanIdent(field, ident);
        PlaceText(w->latDeg, w->lngDeg, place, sizeof place);
        Add(&t, "%s%s", (n++ > 0) ? " " : "",
            ((w->type >= MPS_WP_AIRPORT) && (w->type <= MPS_WP_FIX) && (strlen(ident) >= 2) && (strcmp(ident, field) == 0)) ? ident : place);
    }
    Add(&t, "\"}]");
    return t.bFull ? NULL : routeAnswer;
}

/* ---- the plugin interface ---- */

SKYPLUGIN_EXPORT int32_t SKYPLUGIN_CALL SkyPlugin_ApiVersion(void) { return SKYPLUGIN_API_VERSION; }
SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_GetVersion(void) { return "1.4.0"; }

SKYPLUGIN_EXPORT int32_t SKYPLUGIN_CALL SkyPlugin_Init(const SkyHost* h)
{
    int32_t rc = Mps_Init(h);
    if (rc != 0)
        return rc;
#ifdef _WIN32
    {
        WSADATA data;
        if (WSAStartup(MAKEWORD(2, 2), &data) != 0)
            return 10;
    }
#endif
    /* SkyTouch has none of the plugin's drawings after a start (a library that stayed loaded keeps what it had received) */
    {
        int i;
        bRouteDirty = route.bThere;
        for (i = 0; i < MAX_POLYGONS; i++)
            polygons[i].bDirty = polygons[i].bThere;
        memset(iconSent, 0, sizeof iconSent);
    }
    bOpenWanted = 1;
    ReadSettings();
    return 0;
}

SKYPLUGIN_EXPORT void SKYPLUGIN_CALL SkyPlugin_Close(void)
{
    bOpenWanted = 0;
    CloseSocket();
#ifdef _WIN32
    WSACleanup();
#endif
    Mps_Close();
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_Setup(void)
{
    static char setup[2048];
    snprintf(setup, sizeof setup,
        "{\"title\": \"MPS UDP\", \"layer\": {\"name\": \"MPS UDP\", \"kind\": \"polyline\", \"color\": \"#ff1744\", \"widthPx\": 3, \"show3D\": true},"
        "\"maxRateHz\": 10, \"settings\": ["
        "{\"key\": \"listenPort\", \"label\": \"Receive on UDP port\", \"type\": \"number\", \"min\": 1, \"max\": 65535, \"step\": 1, \"default\": %d},"
        "{\"key\": \"peerAddress\", \"label\": \"Station's IP address\", \"type\": \"text\", \"default\": \"" DEFAULT_PEER "\", \"help\": \"IPv4, for example 192.168.1.20. The aircraft's position is sent to it\"},"
        "{\"key\": \"peerPort\", \"label\": \"Station's UDP port\", \"type\": \"number\", \"min\": 1, \"max\": 65535, \"step\": 1, \"default\": %d},"
        "{\"key\": \"onlyPeer\", \"label\": \"Take data only from that address\", \"type\": \"bool\", \"default\": true, \"help\": \"Off: any device on the network can send a route or a polygon\"},"
        "{\"key\": \"sendRateHz\", \"label\": \"Send the position\", \"type\": \"number\", \"min\": 0, \"max\": 10, \"step\": 0.1, \"unit\": \"times a second\", \"default\": 1, \"help\": \"0 = never\"},"
        "{\"key\": \"stationId\", \"label\": \"This device's station number\", \"type\": \"number\", \"min\": 0, \"max\": 65534, \"step\": 1, \"default\": 1}"
        "]}", DEFAULT_LISTEN_PORT, DEFAULT_PEER_PORT);
    return setup;
}

/* mps's buttons and the UDP link's; the app's own buttons an MPS station's pilot does not need are hidden */
SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_SetupUI(void)
{
    static char ui[2048];
    const char* mpsButtons = strstr(Mps_SetupUI(), "\"buttons\": [");
    if (mpsButtons == NULL)
        return NULL;
    snprintf(ui, sizeof ui,
        "{\"hideStandardButtons\": %d, \"buttons\": ["
          "{\"name\": \"udp\", \"label\": \"UDP link\", \"title\": \"What the mission planning station sent\", \"buttons\": ["
            "{\"name\": \"udpRoute\", \"label\": \"Received route\", \"title\": \"The received route's nav log\"},"
            "{\"name\": \"udpClear\", \"label\": \"Clear received\", \"title\": \"Remove the received route and polygons\"}"
          "]},%s",
        (int)(SKY_SIDE_BUTTON_HEADING_UP | SKY_SIDE_BUTTON_INSTRUMENTS | SKY_SIDE_BUTTON_TERRAIN | SKY_SIDE_BUTTON_HOLDING |
              SKY_SIDE_BUTTON_STOPWATCH | SKY_SIDE_BUTTON_RECORD),
        mpsButtons + strlen("\"buttons\": ["));
    return ui;
}

SKYPLUGIN_EXPORT const SkyPoint* SKYPLUGIN_CALL SkyPlugin_ExecuteFrame(const SkyFrame* frame, int32_t* count)
{
    lastFrame = *frame;
    lastFrameMs = MonotonicMs();
    return Mps_ExecuteFrame(frame, count);
}

/* 10 times a second: the link, then at most one line or polygon that changed, the symbols that changed and a toast */
SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_Poll(void)
{
    Text t = { pollAnswer, sizeof pollAnswer, 0, 0 };
    int i;
    bPolled = 1;
    ServiceLink();
    Add(&t, "[");
    if (bRouteDirty) {
        bRouteDirty = 0;
        AddRouteDrawing(&t);
        bIconsDirty = 1;
        iconNext = 0;
    }
    else
        for (i = 0; i < MAX_POLYGONS; i++)
            if (polygons[i].bDirty) {
                polygons[i].bDirty = 0;
                AddPolygonDrawing(&t, i);
                bIconsDirty = 1;
                iconNext = 0;
                break;
            }
    if (bIconsDirty)
        AddIconDrawings(&t);
    if (notice[0] != 0) {
        Add(&t, "%s{\"command\":\"toast\",\"type\":\"info\",\"text\":\"%s\"}", (t.n > 1) ? "," : "", notice);
        notice[0] = 0;
    }
    if (t.bFull || (t.n == 1))
        return NULL;
    Add(&t, "]");
    return pollAnswer;
}

SKYPLUGIN_EXPORT void SKYPLUGIN_CALL SkyPlugin_SetSetting(const char* key, const char* value)
{
    (void)key;
    (void)value;
    ReadSettings();             /* the app has saved it: all read again */
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_GetStatus(void)
{
    static char status[320];
    int i, n = 0;
    for (i = 0; i < MAX_POLYGONS; i++)
        n += polygons[i].bThere;
    if (!bPolled)
        return "This SkyTouch does not call SkyPlugin_Poll: the UDP link needs a newer version";
    if (linkError[0] != 0)
        return linkError;
    snprintf(status, sizeof status, "%sUDP port %d: %u received, %u sent, %u refused; route: %d waypoints, polygons: %d",
        bPeerOK ? "" : "The station's IP address is not valid. ", listenPort, received, sent, dropped,
        route.bThere ? (int)route.head.waypointCount : 0, n);
    return status;
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_UIButtonPressed(const char* name, int32_t event, const char* value)
{
    if (event == SKYPLUGIN_EVENT_UP) {
        if (strcmp(name, "udpRoute") == 0)
            return RouteDialog();
        if (strcmp(name, "udpClear") == 0)
            return ClearReceived();
        if (strcmp(name, "udpRouteUse") == 0)
            return UseRoute();
        if (strcmp(name, "udpRouteClose") == 0)
            return "{\"command\":\"closeDialog\",\"id\":\"udpRoute\"}";
    }
    return Mps_UIButtonPressed(name, event, value);
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_PickOnMap(const char* name, double latDeg, double lngDeg, double altFt)
{
    return Mps_PickOnMap(name, latDeg, lngDeg, altFt);
}
