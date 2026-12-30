/*
 * mps_udp_icd.h - the interface control document (ICD) of the MPS UDP link, as C structures. Include it on both sides.
 * The same as tables with byte offsets: ICD.md.
 *
 * A datagram = ONE message:   MpsHeader (32 bytes) | payload (payloadLength bytes) | CRC-32 (4 bytes)
 *
 *   MPS_MSG_ROUTE      MPS -> SkyTouch   MpsRoute + waypointCount x MpsWaypoint (0 .. 50)
 *   MPS_MSG_POLYGON    MPS -> SkyTouch   MpsPolygon + vertexCount x MpsVertex (0, 3 .. 150)
 *   MPS_MSG_AIRCRAFT   SkyTouch -> MPS   MpsAircraft, periodically
 *   MPS_MSG_ACK        SkyTouch -> MPS   MpsAck, the answer to a message that asked for it (MPS_FLAG_ACK_REQUESTED)
 *
 * RULES
 *  - Little-endian, IEEE 754 floats, no padding (every field is on its natural boundary; the structures are packed too).
 *  - Units: degrees WGS84, feet above mean sea level, knots, nautical miles, minutes, degrees Celsius. Times: UTC,
 *    milliseconds since 1970-01-01T00:00:00Z.
 *  - A float / double that is not known is NaN; a time that is not known is 0. Latitude and longitude are required.
 *  - Texts: ASCII, filled with 0 bytes; a text as long as its field has no ending 0.
 *  - Reserved fields: sent as 0, not read.
 *  - The CRC-32 (IEEE 802.3, as zlib: polynomial 0xEDB88320, start and final XOR 0xFFFFFFFF) is over the header and the
 *    payload. A datagram with wrong sync bytes, lengths or CRC is dropped without an answer.
 *  - versionMajor must be equal on both sides; only the header and MPS_MSG_ACK are the same in every version, so read an
 *    ACK whatever its versionMajor is (MPS_ACK_BAD_VERSION). A minor version only adds (new messages; new header fields after these:
 *    the payload starts at headerLength).
 *  - UDP can lose, repeat or reorder: ask for an ACK and send again without one. The same message again changes nothing.
 *  - Symbols: "icon" of a waypoint / vertex = the name of a picture in the plugin package's images folder ("flag" =
 *    flag.svg, or with its ending: "tank.png"); EMPTY = no symbol. A name that is not in the package: a dot is drawn.
 *  - A full route is 8892 bytes, a full polygon 7284: larger than one Ethernet frame, so IP sends them as fragments.
 */
#ifndef MPS_UDP_ICD_H
#define MPS_UDP_ICD_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    MPS_SYNC_0 = 0xEB, MPS_SYNC_1 = 0x90, MPS_SYNC_2 = 0x4D, MPS_SYNC_3 = 0x50,     /* EB 90 'M' 'P' */
    MPS_VERSION_MAJOR = 2,          /* 2: icon and iconSizePx (a waypoint was 152 bytes, a vertex 24) */
    MPS_VERSION_MINOR = 0,
    MPS_MAX_WAYPOINTS = 50,
    MPS_MAX_VERTICES  = 150,
    MPS_ICON_CHARS    = 24,         /* of an icon name */
    MPS_ICON_DEFAULT_PX = 24,
    MPS_ID_ANY        = 0xFFFF      /* destinationId: every station */
};
#define MPS_ALL_POLYGONS 0xFFFFFFFFu    /* polygonId with vertexCount 0: removes every polygon */

typedef enum MpsMessageId {
    MPS_MSG_ROUTE    = 0x0101,
    MPS_MSG_POLYGON  = 0x0102,
    MPS_MSG_AIRCRAFT = 0x0201,
    MPS_MSG_ACK      = 0x0202
} MpsMessageId;

/* MpsHeader.flags */
enum {
    MPS_FLAG_ACK_REQUESTED = 1 << 0     /* answer with MPS_MSG_ACK, to the address and port the message came from */
};

#pragma pack(push, 1)

typedef struct MpsHeader {
    uint8_t  sync[4];           /*  0  MPS_SYNC_0 .. 3 */
    uint8_t  versionMajor;      /*  4  MPS_VERSION_MAJOR */
    uint8_t  versionMinor;      /*  5  MPS_VERSION_MINOR */
    uint16_t headerLength;      /*  6  bytes from sync[0] to the payload: 32 */
    uint16_t messageId;         /*  8  MpsMessageId */
    uint16_t flags;             /* 10  MPS_FLAG_* */
    uint32_t payloadLength;     /* 12  bytes of the payload (without the CRC) */
    uint32_t sequence;          /* 16  the sender's message counter, + 1 a message (a repeated message keeps its number) */
    uint16_t sourceId;          /* 20  the sender's station number */
    uint16_t destinationId;     /* 22  the receiver's, or MPS_ID_ANY; a message for another station is dropped */
    uint64_t timestampUtcMs;    /* 24  when it was sent */
} MpsHeader;                    /* 32 bytes */

/* ---- MPS_MSG_ROUTE ---- */

typedef enum MpsFuelUnit { MPS_FUEL_GAL = 0, MPS_FUEL_KG = 1, MPS_FUEL_LB = 2, MPS_FUEL_L = 3 } MpsFuelUnit;

typedef struct MpsRoute {
    uint64_t departureUtcMs;    /*  0  planned departure; 0 = not known */
    uint32_t routeId;           /*  8  the sender's number of the route; one route is kept, a new one replaces it */
    float    cruiseAltFt;       /* 12 */
    uint16_t waypointCount;     /* 16  0 = remove the route, else 2 .. MPS_MAX_WAYPOINTS */
    uint8_t  fuelUnit;          /* 18  MpsFuelUnit: of every fuel value of the route */
    uint8_t  reserved0;         /* 19 */
    uint32_t reserved1;         /* 20 */
    char     name[32];          /* 24 */
} MpsRoute;                     /* 56 bytes, then the waypoints */

typedef enum MpsWaypointType {
    MPS_WP_USER = 0,            /* a place of the sender's own: known by its position only */
    MPS_WP_AIRPORT = 1,         /* 1 .. 4: "name" is the published ident */
    MPS_WP_VOR = 2,
    MPS_WP_NDB = 3,
    MPS_WP_FIX = 4,
    MPS_WP_TOC = 5,             /* top of climb / descent: a nav log row, not a point of the route text */
    MPS_WP_TOD = 6
} MpsWaypointType;

/* MpsWaypoint.flags */
enum {
    MPS_WP_FLAG_FLY_OVER = 1 << 0,
    MPS_WP_FLAG_VFR      = 1 << 1   /* the leg to it is flown VFR */
};

/* A waypoint = a row of the nav log: the leg that ENDS at it. The departure (the first one) has no leg: NaN there. */
typedef struct MpsWaypoint {
    double   latDeg;            /*   0  required */
    double   lngDeg;            /*   8  required */
    uint64_t etaUtcMs;          /*  16  over it; 0 = not known */
    char     name[16];          /*  24 */
    char     airway[16];        /*  40  the airway or procedure of the leg; empty = direct */
    float    altFt;             /*  56  planned altitude over it */
    float    iasKt;             /*  60 */
    float    tasKt;             /*  64 */
    float    gsKt;              /*  68 */
    float    climbFpm;          /*  72  climb +, descent - */
    float    trueTrackDeg;      /*  76 */
    float    magTrackDeg;       /*  80 */
    float    magVarDeg;         /*  84  east + */
    float    magHeadingDeg;     /*  88 */
    float    windDirMagDeg;     /*  92  the wind blows FROM, magnetic */
    float    windKt;            /*  96 */
    float    oatC;              /* 100 */
    float    distNM;            /* 104  of the leg */
    float    accDistNM;         /* 108  from the departure */
    float    legMin;            /* 112 */
    float    accMin;            /* 116  from the departure */
    float    fuel;              /* 120  burnt on the leg, MpsRoute.fuelUnit */
    float    accFuel;           /* 124  burnt from the departure */
    float    fuelFlow;          /* 128  per hour */
    float    moraFt;            /* 132  minimum off-route altitude of the leg */
    float    msaFt;             /* 136  minimum sector altitude */
    float    speedLimitKt;      /* 140 */
    uint8_t  type;              /* 144  MpsWaypointType */
    uint8_t  flags;             /* 145  MPS_WP_FLAG_* */
    uint8_t  iconSizePx;        /* 146  the symbol's size on the screen, 8 .. 128; 0 = MPS_ICON_DEFAULT_PX */
    uint8_t  reserved[5];       /* 147 */
    char     icon[MPS_ICON_CHARS];  /* 152  the symbol's picture; empty = no symbol */
} MpsWaypoint;                  /* 176 bytes */

/* ---- MPS_MSG_POLYGON ---- */

/* MpsPolygon.flags */
enum {
    MPS_POLYGON_FILLED = 1 << 0     /* not set: the outline only */
};

typedef struct MpsPolygon {
    uint32_t polygonId;         /*  0  the same number again replaces that polygon */
    uint8_t  red;               /*  4  0 .. 255, outline and fill */
    uint8_t  green;             /*  5 */
    uint8_t  blue;              /*  6 */
    uint8_t  fillAlpha;         /*  7  the fill's opacity 1 .. 255; 0 = SkyTouch's default (35 %) */
    uint16_t vertexCount;       /*  8  0 = remove this polygon (MPS_ALL_POLYGONS: all), else 3 .. MPS_MAX_VERTICES */
    uint8_t  flags;             /* 10  MPS_POLYGON_* */
    uint8_t  lineWidthPx;       /* 11  1 .. 20; 0 = 3 */
    uint32_t reserved;          /* 12 */
    char     name[32];          /* 16  written at the first vertex; empty = no label */
} MpsPolygon;                   /* 48 bytes, then the vertices */

/* The polygon is closed by the receiver: the first vertex is not repeated */
typedef struct MpsVertex {
    double   latDeg;            /*  0  required */
    double   lngDeg;            /*  8  required */
    float    altFt;             /* 16  NaN = on the ground (one NaN: the fill lies on the ground) */
    uint8_t  iconSizePx;        /* 20  as MpsWaypoint.iconSizePx */
    uint8_t  reserved[3];       /* 21 */
    char     icon[MPS_ICON_CHARS];  /* 24  the symbol at this vertex; empty = no symbol */
} MpsVertex;                    /* 48 bytes */

/* ---- MPS_MSG_AIRCRAFT ---- */

/* MpsAircraft.valid: which values are good (the others are NaN) */
enum {
    MPS_AC_POSITION = 1 << 0,   /* latDeg, lngDeg. Not set: no GPS position yet, or the last one is too old */
    MPS_AC_ALTITUDE = 1 << 1,
    MPS_AC_HEADING  = 1 << 2,
    MPS_AC_ATTITUDE = 1 << 3,   /* pitchDeg, rollDeg */
    MPS_AC_SPEED    = 1 << 4,
    MPS_AC_COURSE   = 1 << 5
};

typedef struct MpsAircraft {
    uint32_t valid;             /*  0  MPS_AC_*; 0 = SkyTouch runs but has no position */
    uint32_t ageMs;             /*  4  since SkyTouch gave the plugin this position; 0xFFFFFFFF = there was none */
    double   latDeg;            /*  8 */
    double   lngDeg;            /* 16 */
    float    altFt;             /* 24  GPS altitude */
    float    trueHeadingDeg;    /* 28  0 .. 360 */
    float    pitchDeg;          /* 32  nose up + */
    float    rollDeg;           /* 36  right wing down + */
    float    groundSpeedKt;     /* 40 */
    float    trueCourseDeg;     /* 44  track over the ground 0 .. 360 */
} MpsAircraft;                  /* 48 bytes */

/* ---- MPS_MSG_ACK ---- */

typedef enum MpsAckResult {
    MPS_ACK_OK = 0,
    MPS_ACK_BAD_VERSION = 1,        /* another versionMajor */
    MPS_ACK_UNKNOWN_MESSAGE = 2,
    MPS_ACK_BAD_LENGTH = 3,         /* payloadLength does not fit the count */
    MPS_ACK_BAD_COUNT = 4,          /* waypointCount / vertexCount not allowed */
    MPS_ACK_BAD_POSITION = 5,       /* a latitude / longitude missing or out of range: detail = its index (from 0) */
    MPS_ACK_NO_ROOM = 6,            /* too many polygons: detail = the most SkyTouch keeps */
    MPS_ACK_BAD_ICON = 7            /* an icon name with other characters than A-Z a-z 0-9 _ . - or another ending than
                                       svg, png, jpg, jpeg: detail = its index (from 0) */
} MpsAckResult;

typedef struct MpsAck {
    uint32_t ackedSequence;     /*  0  the sequence of the message answered */
    uint16_t ackedMessageId;    /*  4 */
    uint8_t  result;            /*  6  MpsAckResult */
    uint8_t  reserved;          /*  7 */
    int32_t  detail;            /*  8  -1 = none */
} MpsAck;                       /* 12 bytes */

#pragma pack(pop)

enum {
    MPS_CRC_BYTES = 4,
    MPS_MAX_PAYLOAD = 56 + MPS_MAX_WAYPOINTS * 176      /* a full route is the largest message */
};

/* the layout is the interface: a compiler that lays it out otherwise does not compile this */
#define MPS_CHECK_SIZE(type, bytes) typedef char type##_has_##bytes##_bytes[(sizeof(type) == (bytes)) ? 1 : -1]
MPS_CHECK_SIZE(MpsHeader, 32);
MPS_CHECK_SIZE(MpsRoute, 56);
MPS_CHECK_SIZE(MpsWaypoint, 176);
MPS_CHECK_SIZE(MpsPolygon, 48);
MPS_CHECK_SIZE(MpsVertex, 48);
MPS_CHECK_SIZE(MpsAircraft, 48);
MPS_CHECK_SIZE(MpsAck, 12);

/* CRC-32 as zlib's; crc = 0 to start, or the CRC so far to go on */
static uint32_t MpsCrc32(uint32_t crc, const void* data, size_t length)
{
    const uint8_t* p = (const uint8_t*)data;
    int bit;
    crc = ~crc;
    while (length-- > 0) {
        crc ^= *p++;
        for (bit = 0; bit < 8; bit++)
            crc = (crc >> 1) ^ ((crc & 1) ? 0xEDB88320u : 0);
    }
    return ~crc;
}

#ifdef __cplusplus
}
#endif

#endif /* MPS_UDP_ICD_H */
