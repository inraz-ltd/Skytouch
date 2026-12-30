/*
 * xplane_procedures - imports X-Plane procedure files (Custom Data/CIFP/<ICAO>.dat: SIDs, STARs, approaches) into SkyTouch.
 *
 * The pilot presses "Import procedures", chooses files (as many as he likes at once), and every airport's file becomes that
 * airport's procedure file of SkyTouch (db/proc/<icao>.dat), in the format SkyTouch has them in now:
 *
 *     [SID/BANR3P/RW24  /BANRO/2]                               kind / name / runway / outer fix / route type
 *     2, BANRO,010,      , 91.000000, 181.000000,    ,CA, ,245,...     one line a leg (WriteLeg)
 *
 * How it works, all of it answers to events (a plugin can not open a file itself, and a WebAssembly one has none):
 *     openFiles       -> FILES   the files chosen
 *     readFile        -> FILE    a piece of one; asked again until its end
 *     findPoints      -> POINTS  where the fixes are that the files did not say (X-Plane's CIFP files have no positions)
 *     saveProcedures  -> SAVED   SkyTouch reads the text with its own loader, then replaces the airport's file
 *
 * Positions come, in this order, from
 *     the airport's own runway lines (thresholds),
 *     earth_fix.dat / earth_nav.dat when the pilot chose them too (the same AIRAC cycle: the best),
 *     SkyTouch's database (findPoints).
 * A procedure with a fix nobody knows is LEFT OUT and named in the report: never a guessed place, never a leg dropped.
 *
 * X-Plane's format: "XP-CIFP1101 / 1102" (developer.x-plane.com), an ARINC 424 record a line, its fields between commas.
 */
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "skytouch_plugin.h"

#ifndef XP_SUFFIX
#define XP_SUFFIX ""
#endif
#define XP_VERSION "1.0.0"

enum {
    MAX_FILES = 20000,
    MAX_AIRPORT_BYTES = 8 * 1024 * 1024,    /* a CIFP file: the largest of X-Plane's 14,000 has 360 KB */
    MAX_PROBLEMS = 12,                      /* named in the report; all are counted */
    MAX_RUNWAYS = 64,
    MAX_ASK = 2000                          /* findPoints: points a command */
};

static const SkyHost* host = NULL;

/* ---- a text that grows ------------------------------------------------------------------------------------------- */

typedef struct Text { char* s; size_t n, size; int bFull; } Text;

static int Room(Text* t, size_t more)
{
    size_t need = t->n + more + 1, size = (t->size > 0) ? t->size : 4096;
    char* s;
    if (need <= t->size)
        return 1;
    while (size < need)
        size *= 2;
    s = (char*)realloc(t->s, size);
    if (s == NULL) {
        t->bFull = 1;
        return 0;
    }
    t->s = s;
    t->size = size;
    return 1;
}

static void Clear(Text* t)
{
    t->n = 0;
    t->bFull = 0;
    if (Room(t, 0))
        t->s[0] = 0;
}

static void AddBytes(Text* t, const char* s, size_t n)
{
    if (!Room(t, n))
        return;
    memcpy(t->s + t->n, s, n);
    t->n += n;
    t->s[t->n] = 0;
}

static void Add(Text* t, const char* s) { AddBytes(t, s, strlen(s)); }

static void AddNumber(Text* t, long v)
{
    char b[24];
    snprintf(b, sizeof(b), "%ld", v);
    Add(t, b);
}

/* s as the inside of a JSON string */
static void AddJson(Text* t, const char* s)
{
    char b[8];
    for (; *s != 0; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') { b[0] = '\\'; b[1] = (char)c; AddBytes(t, b, 2); }
        else if (c == '\n') Add(t, "\\n");
        else if (c < 0x20) { snprintf(b, sizeof(b), "\\u%04x", c); Add(t, b); }
        else AddBytes(t, s, 1);
    }
}

/* a text of outside (a file's name) as HTML */
static void AddHtml(Text* t, const char* s)
{
    for (; *s != 0; s++) {
        if (*s == '&') Add(t, "&amp;");
        else if (*s == '<') Add(t, "&lt;");
        else if (*s == '>') Add(t, "&gt;");
        else if (*s == '"') Add(t, "&quot;");
        else if (*s == '\'') Add(t, "&#39;");
        else AddBytes(t, s, 1);
    }
}

/* ---- the JSON of the events (SkyTouch's own: valid) ---------------------------------------------------------------- */

static const char* SkipString(const char* p)        /* p at the opening quote -> after the closing one */
{
    for (p++; *p != 0 && *p != '"'; p++)
        if (*p == '\\' && p[1] != 0)
            p++;
    return (*p == '"') ? p + 1 : p;
}

static const char* SkipSpace(const char* p)
{
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
        p++;
    return p;
}

static const char* SkipValue(const char* p)
{
    int depth = 0;
    p = SkipSpace(p);
    if (*p == '"')
        return SkipString(p);
    for (; *p != 0; p++) {
        if (*p == '"') { p = SkipString(p) - 1; continue; }
        if (*p == '{' || *p == '[') depth++;
        else if (*p == '}' || *p == ']') { if (depth == 0) return p; if (--depth == 0) return p + 1; }
        else if (*p == ',' && depth == 0) return p;
    }
    return p;
}

/* the value of a key of the object at p; NULL = none */
static const char* Member(const char* p, const char* key)
{
    size_t n = strlen(key);
    if (p == NULL)
        return NULL;
    p = SkipSpace(p);
    if (*p != '{')
        return NULL;
    p = SkipSpace(p + 1);
    while (*p == '"') {
        const char* k = p + 1;
        const char* v = SkipSpace(SkipString(p));
        if (*v != ':')
            return NULL;
        v = SkipSpace(v + 1);
        if (strncmp(k, key, n) == 0 && k[n] == '"')
            return v;
        p = SkipSpace(SkipValue(v));
        if (*p == ',')
            p = SkipSpace(p + 1);
    }
    return NULL;
}

static double NumberOf(const char* v, double fallback) { return (v != NULL && (*v == '-' || isdigit((unsigned char)*v))) ? atof(v) : fallback; }
static int IsTrue(const char* v) { return v != NULL && strncmp(v, "true", 4) == 0; }

static unsigned Hex4(const char* p)
{
    unsigned v = 0;
    int i;
    for (i = 0; i < 4 && isxdigit((unsigned char)p[i]); i++)
        v = v * 16 + (unsigned)(isdigit((unsigned char)p[i]) ? p[i] - '0' : (tolower((unsigned char)p[i]) - 'a' + 10));
    return v;
}

/* the string value v added to t, unescaped */
static void AddString(Text* t, const char* v)
{
    const char* end;
    char* o;
    if (v == NULL || *v != '"')
        return;
    end = SkipString(v);
    if (!Room(t, (size_t)(end - v)))        /* the unescaped text is never longer */
        return;
    o = t->s + t->n;
    for (v++; v < end && *v != '"'; v++) {
        if (*v != '\\') { *o++ = *v; continue; }
        v++;
        switch (*v) {
            case 'n': *o++ = '\n'; break;
            case 'r': *o++ = '\r'; break;
            case 't': *o++ = '\t'; break;
            case 'b': case 'f': *o++ = ' '; break;
            case 'u': {
                unsigned c = Hex4(v + 1);
                v += 4;
                if (c < 0x80) *o++ = (char)c;
                else if (c < 0x800) { *o++ = (char)(0xC0 | (c >> 6)); *o++ = (char)(0x80 | (c & 0x3F)); }
                else { *o++ = (char)(0xE0 | (c >> 12)); *o++ = (char)(0x80 | ((c >> 6) & 0x3F)); *o++ = (char)(0x80 | (c & 0x3F)); }
                break;
            }
            default: *o++ = *v;
        }
    }
    t->n = (size_t)(o - t->s);
    t->s[t->n] = 0;
}

/* ---- the points of earth_fix.dat and earth_nav.dat ------------------------------------------------------------------- */

typedef struct Point {
    char ident[6], region[3], area[5];      /* area: the airport of a terminal fix, "" = en route */
    char kind;                              /* 'f' fix, 'v' VOR / DME, 'n' NDB */
    char order;                             /* a VOR before the DME of its station */
    double lat, lng;
    int next;
} Point;

static Point* points = NULL;
static int pointCount = 0, pointSize = 0;
static int* heads = NULL;                   /* a chain of points for each hash */
enum { HASH_SIZE = 1 << 18 };
static int fixCount = 0, navCount = 0;
static char cycle[8];                       /* of earth_fix.dat, "" = none chosen */

static unsigned Hash(const char* ident, const char* region, char kind)
{
    unsigned h = 2166136261u;
    for (; *ident != 0; ident++) h = (h ^ (unsigned char)*ident) * 16777619u;
    for (; *region != 0; region++) h = (h ^ (unsigned char)*region) * 16777619u;
    h = (h ^ (unsigned char)kind) * 16777619u;
    return (h ^ (h >> 15)) & (HASH_SIZE - 1);
}

static void Copy(char* out, size_t size, const char* s)
{
    size_t n = strlen(s);
    if (n >= size)
        n = size - 1;
    memcpy(out, s, n);
    out[n] = 0;
}

static int AddPoint(const char* ident, const char* region, const char* area, char kind, char order, double lat, double lng)
{
    Point* p;
    unsigned h;
    if (strlen(ident) >= sizeof(p->ident) || strlen(region) >= sizeof(p->region) || strlen(area) >= sizeof(p->area)
        || !(fabs(lat) <= 90) || !(fabs(lng) <= 180))
        return 0;
    if (heads == NULL) {
        int i;
        heads = (int*)malloc(HASH_SIZE * sizeof(int));
        if (heads == NULL)
            return 0;
        for (i = 0; i < HASH_SIZE; i++)
            heads[i] = -1;
    }
    if (pointCount == pointSize) {
        int size = (pointSize == 0) ? 65536 : pointSize * 2;
        Point* more = (Point*)realloc(points, (size_t)size * sizeof(Point));
        if (more == NULL)
            return 0;
        points = more;
        pointSize = size;
    }
    p = &points[pointCount];
    Copy(p->ident, sizeof(p->ident), ident);
    Copy(p->region, sizeof(p->region), region);
    Copy(p->area, sizeof(p->area), area);
    p->kind = kind;
    p->order = order;
    p->lat = lat;
    p->lng = lng;
    h = Hash(ident, region, kind);
    p->next = heads[h];
    heads[h] = pointCount++;
    return 1;
}

static void ForgetPoints(void)
{
    free(points);
    free(heads);
    points = NULL;
    heads = NULL;
    pointCount = pointSize = fixCount = navCount = 0;
    cycle[0] = 0;
}

static double Radians(double d) { return d * 3.14159265358979323846 / 180; }

static double DistanceNM(double lat1, double lng1, double lat2, double lng2)
{
    double a = sin(Radians(lat2 - lat1) / 2), b = sin(Radians(lng2 - lng1) / 2);
    a = a * a + cos(Radians(lat1)) * cos(Radians(lat2)) * b * b;
    return 2 * 3440.065 * asin(sqrt((a > 1) ? 1 : a));
}

/* one line of earth_fix.dat ("lat lng ident area region ...") or earth_nav.dat ("code lat lng elev freq range x ident area region ...") */
static void PointLine(char* line, int bNav)
{
    char* w[10];
    int n = 0, want = bNav ? 10 : 5;
    char* c = strstr(line, "data cycle ");
    if (c != NULL) {
        if (!bNav && strlen(c) >= 15) {
            memcpy(cycle, c + 11, 4);
            cycle[4] = 0;
        }
        return;
    }
    while (n < want) {
        while (*line == ' ' || *line == '\t') line++;
        if (*line == 0 || *line == '\r') return;
        w[n++] = line;
        while (*line != 0 && *line != ' ' && *line != '\t' && *line != '\r') line++;
        if (*line != 0) *line++ = 0;
    }
    if (!bNav) {
        fixCount += AddPoint(w[2], w[4], strcmp(w[3], "ENRT") == 0 ? "" : w[3], 'f', 0, atof(w[0]), atof(w[1]));
        return;
    }
    n = atoi(w[0]);
    if (n == 2 || n == 3 || n == 12 || n == 13)
        navCount += AddPoint(w[7], w[9], strcmp(w[8], "ENRT") == 0 ? "" : w[8], (n == 2) ? 'n' : 'v', (n == 12 || n == 13) ? 1 : 0, atof(w[1]), atof(w[2]));
}

/* ---- an airport's CIFP file ------------------------------------------------------------------------------------------- */

/* the fields of a SID / STAR / APPCH line used here (the specification's column numbers - 1) */
enum { F_SEQ = 0, F_TYPE = 1, F_NAME = 2, F_TRANS = 3, F_FIX = 4, F_REGION = 5, F_SEC = 6, F_SUB = 7, F_DESC = 8, F_TURN = 9, F_LEG = 11,
       F_NAV = 13, F_ARC = 17, F_THETA = 18, F_RHO = 19, F_COURSE = 20, F_DIST = 21, F_ALTDESC = 22, F_ALT1 = 23, F_ALT2 = 24, F_TA = 25,
       F_SPEED = 27, F_ANGLE = 28, F_COUNT = 38, F_USED = 29 };

typedef struct Leg {
    char* f[F_USED];                /* each trimmed (F_DESC: its 4 columns as they are) */
    double lat, lng;
    char bFix, bPlace;              /* it names a fix; its place is known */
    int next;                       /* the next leg of its part, -1 = none */
} Leg;

/* a part of a procedure: the legs of one route type and transition ("1" of RW24, "2", "3" to CHIKU) */
typedef struct Part { char kind; char type; const char* name; const char* trans; int first, last; int bUsed; } Part;

typedef struct Runway { char ident[8]; double lat, lng; } Runway;

static Text fileText;                       /* the file as read: cut up in place */
static Leg* legs = NULL;
static int legCount = 0, legSize = 0;
static Part* parts = NULL;
static int partCount = 0, partSize = 0;
static Runway runways[MAX_RUNWAYS];
static int runwayCount = 0;
static char airport[8];
static double homeLat, homeLng;             /* the middle of its runways */
static int bHome = 0;

static char* Trim(char* s)
{
    char* e;
    while (*s == ' ') s++;
    e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\r')) *--e = 0;
    return s;
}

/* "N36240103" / "E028040795": degrees, minutes, seconds and hundredths */
static int Position(const char* s, int degreeDigits, double* out)
{
    int i, d = 0, m, sec;
    char c = *s++;
    for (i = 0; i < degreeDigits + 6; i++)
        if (!isdigit((unsigned char)s[i]))
            return 0;
    for (i = 0; i < degreeDigits; i++)
        d = d * 10 + (s[i] - '0');
    s += degreeDigits;
    m = (s[0] - '0') * 10 + (s[1] - '0');
    sec = (s[2] - '0') * 1000 + (s[3] - '0') * 100 + (s[4] - '0') * 10 + (s[5] - '0');
    *out = d + m / 60.0 + sec / 360000.0;
    if (c == 'S' || c == 'W')
        *out = -*out;
    return c == 'N' || c == 'S' || c == 'E' || c == 'W';
}

static int Grow(void** list, int* size, int count, size_t item)
{
    void* more;
    int next;
    if (count < *size)
        return 1;
    next = (*size == 0) ? 1024 : *size * 2;
    more = realloc(*list, (size_t)next * item);
    if (more == NULL)
        return 0;
    *list = more;
    *size = next;
    return 1;
}

static void RunwayLine(char* s)             /* "RW06 ,     ,      ,00019, ,    , ,   ;N36240103,E028040795,0000;" */
{
    char* pos = strchr(s, ';');
    char* comma = strchr(s, ',');
    Runway* r = &runways[runwayCount];
    if (pos == NULL || comma == NULL || comma > pos || runwayCount == MAX_RUNWAYS)
        return;
    *comma = 0;
    Copy(r->ident, sizeof(r->ident), Trim(s));
    if (strlen(pos) < 21 || pos[10] != ',' || !Position(pos + 1, 2, &r->lat) || !Position(pos + 11, 3, &r->lng))
        return;
    runwayCount++;
}

static int LegLine(char kind, char* s)
{
    char* f[F_COUNT];
    int n = 0, i;
    Leg* leg;
    Part* part;
    char* end = strchr(s, ';');
    if (end != NULL)
        *end = 0;
    for (;;) {
        char* comma = strchr(s, ',');
        if (n < F_COUNT)
            f[n] = s;
        n++;
        if (comma == NULL)
            break;
        *comma = 0;
        s = comma + 1;
    }
    if (n < F_USED)
        return 0;
    if (!Grow((void**)&legs, &legSize, legCount, sizeof(Leg)) || !Grow((void**)&parts, &partSize, partCount, sizeof(Part)))
        return 0;
    leg = &legs[legCount];
    memset(leg, 0, sizeof(*leg));
    for (i = 0; i < F_USED; i++)
        leg->f[i] = (i == F_DESC) ? f[i] : Trim(f[i]);
    if (leg->f[F_NAME][0] == 0 || leg->f[F_LEG][0] == 0 || leg->f[F_TYPE][0] == 0)
        return 0;
    leg->bFix = leg->f[F_FIX][0] != 0;
    leg->next = -1;
    /* the lines of a part stand together: the last part, else any earlier one, else a new one */
    for (i = partCount - 1; i >= 0; i--) {
        part = &parts[i];
        if (part->kind == kind && part->type == leg->f[F_TYPE][0] && strcmp(part->name, leg->f[F_NAME]) == 0 && strcmp(part->trans, leg->f[F_TRANS]) == 0)
            break;
    }
    if (i < 0) {
        part = &parts[partCount++];
        memset(part, 0, sizeof(*part));
        part->kind = kind;
        part->type = leg->f[F_TYPE][0];
        part->name = leg->f[F_NAME];
        part->trans = leg->f[F_TRANS];
        part->first = legCount;
    }
    else {
        part = &parts[i];
        legs[part->last].next = legCount;
    }
    part->last = legCount++;
    return 1;
}

/* the whole file: 1 = it has procedures */
static int ParseAirport(void)
{
    char* s = fileText.s;
    int i;
    legCount = partCount = runwayCount = 0;
    while (s != NULL && *s != 0) {
        char* nl = strchr(s, '\n');
        if (nl != NULL)
            *nl = 0;
        if (strncmp(s, "SID:", 4) == 0) LegLine('S', s + 4);
        else if (strncmp(s, "STAR:", 5) == 0) LegLine('T', s + 5);
        else if (strncmp(s, "APPCH:", 6) == 0) LegLine('A', s + 6);
        else if (strncmp(s, "RWY:", 4) == 0) RunwayLine(s + 4);
        s = (nl == NULL) ? NULL : nl + 1;
    }
    bHome = runwayCount > 0;
    homeLat = homeLng = 0;
    for (i = 0; i < runwayCount; i++) {
        homeLat += runways[i].lat / runwayCount;
        homeLng += runways[i].lng / runwayCount;
    }
    return legCount > 0;
}

/* ---- where a leg's fix is ---------------------------------------------------------------------------------------------- */

/* what the fix is, by its ARINC section: 'f' fix, 'v' VOR / DME, 'n' NDB, 'r' runway, 'p' airport */
static char FixKind(const Leg* leg, int* bTerminal)
{
    char sec = leg->f[F_SEC][0], sub = leg->f[F_SUB][0];
    *bTerminal = 0;
    if (sec == 'D')
        return (sub == 'B') ? 'n' : 'v';
    if (sec == 'P' || sec == 'H') {
        if (sub == 'G') return 'r';
        if (sub == 'A') return 'p';
        if (sub == 'N') return 'n';
        *bTerminal = 1;
    }
    return 'f';
}

static int PlaceOf(const Leg* leg, double* lat, double* lng)
{
    int bTerminal, i, best = -1;
    double bestNM = 0;
    char kind = FixKind(leg, &bTerminal);
    const char* ident = leg->f[F_FIX];
    if (kind == 'r') {
        for (i = 0; i < runwayCount; i++)
            if (strcmp(runways[i].ident, ident) == 0) {
                *lat = runways[i].lat;
                *lng = runways[i].lng;
                return 1;
            }
        return 0;
    }
    if (kind == 'p' || heads == NULL)
        return 0;
    for (i = heads[Hash(ident, leg->f[F_REGION], kind)]; i >= 0; i = points[i].next) {
        const Point* p = &points[i];
        double nm;
        if (p->kind != kind || strcmp(p->ident, ident) != 0 || strcmp(p->region, leg->f[F_REGION]) != 0)
            continue;
        if (kind == 'f' && strcmp(p->area, bTerminal ? airport : "") != 0)
            continue;       /* two airports of a region have fixes of one name (FD06Z) */
        nm = (bHome ? DistanceNM(homeLat, homeLng, p->lat, p->lng) : 0) + p->order * 1e5;
        if (best < 0 || nm < bestNM) {
            best = i;
            bestNM = nm;
        }
    }
    if (best < 0)
        return 0;
    *lat = points[best].lat;
    *lng = points[best].lng;
    return 1;
}

/* ---- the procedures as SkyTouch has them ------------------------------------------------------------------------------- */

static Text out;                            /* the airport's file */
static char** keys = NULL;                  /* the procedures written: SkyTouch refuses a file that has one twice */
static int keyCount = 0, keySize = 0;
static int leftOut = 0;                     /* of this airport */
static long totalLeftOut = 0;
static char problems[MAX_PROBLEMS][120];
static int problemCount = 0;

static void Problem(const char* what, const char* why)
{
    int i;
    char text[120];
    snprintf(text, sizeof(text), "%s %s: %s", airport, what, why);
    for (i = 0; i < problemCount; i++)
        if (strcmp(problems[i], text) == 0)
            return;
    if (problemCount < MAX_PROBLEMS)
        Copy(problems[problemCount++], sizeof(problems[0]), text);
}

static void LeftOut(const char* name, const char* why)
{
    leftOut++;
    Problem(name, why);
}

static int NewKey(const char* key)
{
    int i;
    size_t n = strlen(key) + 1;
    for (i = 0; i < keyCount; i++)
        if (strcmp(keys[i], key) == 0)
            return 0;
    if (!Grow((void**)&keys, &keySize, keyCount, sizeof(char*)))
        return 0;
    keys[keyCount] = (char*)malloc(n);
    if (keys[keyCount] == NULL)
        return 0;
    memcpy(keys[keyCount++], key, n);
    return 1;
}

static void ForgetKeys(void)
{
    while (keyCount > 0)
        free(keys[--keyCount]);
}

static int Digits(const char* s, int max)       /* its leading digits, 0 = none */
{
    int v = 0, i;
    for (i = 0; i < max && isdigit((unsigned char)s[i]); i++)
        v = v * 10 + (s[i] - '0');
    return v;
}

/* "2450" = 245.0 magnetic, "347T" = 347 true (the far north: its radials are true there too, so SkyTouch finds no variation) */
static int CourseDeg(const char* s) { return (strchr(s, 'T') != NULL) ? Digits(s, 3) : Digits(s, 4) / 10; }

static int AltitudeFt(const char* s) { return (strncmp(s, "FL", 2) == 0) ? Digits(s + 2, 3) * 100 : Digits(s, 5); }

/* a leg as SkyTouch's loader reads it: 23 fields (Cfmc737ProcLoader). A leg without a fix: 91 / 181 */
static void WriteLeg(const Leg* leg, const char* trans, int bMissedStart)
{
    char line[260];
    const char* dist = leg->f[F_DIST];
    char distKind = (dist[0] == 0) ? ' ' : (dist[0] == 'T') ? 'T' : 'D';
    const char* desc = leg->f[F_DESC];
    int bFlyOver = strlen(desc) > 1 && (desc[1] == 'Y' || desc[1] == 'B');
    double angle = Digits(leg->f[F_ANGLE] + (leg->f[F_ANGLE][0] == '-' ? 1 : 0), 4) / 100.0;
    if (leg->f[F_ANGLE][0] == '-')
        angle = -angle;
    snprintf(line, sizeof(line), "%c,%6.6s,%3.3s,%6.6s,%10.6f,%11.6f,%-4.4s,%2.2s,%c,%03d,%07.3f,%05.1f,%05.1f,%9.6f,%05.1f,%03d,%c,%05d,%05d,%05d,%c,%d,%d\n",
        leg->f[F_TYPE][0], trans, leg->f[F_SEQ], leg->f[F_FIX], leg->bFix ? leg->lat : 91.0, leg->bFix ? leg->lng : 181.0,
        leg->f[F_NAV], leg->f[F_LEG], (leg->f[F_TURN][0] == 'L' || leg->f[F_TURN][0] == 'R') ? leg->f[F_TURN][0] : ' ',
        CourseDeg(leg->f[F_COURSE]), Digits(leg->f[F_ARC], 6) / 1000.0, Digits(leg->f[F_RHO], 4) / 10.0, Digits(leg->f[F_THETA], 4) / 10.0,
        angle, Digits(dist + (distKind == 'T' ? 1 : 0), 4) / 10.0, Digits(leg->f[F_SPEED], 3),
        (leg->f[F_ALTDESC][0] == 0) ? ' ' : leg->f[F_ALTDESC][0], AltitudeFt(leg->f[F_ALT1]), AltitudeFt(leg->f[F_ALT2]), AltitudeFt(leg->f[F_TA]),
        distKind, bMissedStart, bFlyOver);
    Add(&out, line);
}

/* every fix of the parts has a place; else the first one that has none */
static const Leg* Unplaced(Part* const* chain, int count)
{
    int c, i;
    for (c = 0; c < count; c++)
        for (i = chain[c]->first; i >= 0; i = legs[i].next)
            if (legs[i].bFix && !legs[i].bPlace)
                return &legs[i];
    return NULL;
}

static const char* FirstFix(const Part* p)
{
    int i;
    for (i = p->first; i >= 0; i = legs[i].next)
        if (legs[i].bFix)
            return legs[i].f[F_FIX];
    return "";
}

static const char* LastFix(const Part* p)
{
    int i;
    const char* fix = "";
    for (i = p->first; i >= 0; i = legs[i].next)
        if (legs[i].bFix)
            fix = legs[i].f[F_FIX];
    return fix;
}

/* route types of the parts: a SID flies runway, common, en route; a STAR en route, common, runway */
enum { P_RUNWAY, P_COMMON, P_ENROUTE };
static int PartOf(char kind, char type)
{
    if (kind == 'S')
        return strchr("14FT", type) != NULL ? P_RUNWAY : strchr("36SV", type) != NULL ? P_ENROUTE : P_COMMON;
    return strchr("369S", type) != NULL ? P_RUNWAY : strchr("147F", type) != NULL ? P_ENROUTE : P_COMMON;
}

/* how well a part's transition is for the runway: 3 its own, 2 "RW04B" = both parallels, 1 every runway, 0 not */
static int ForRunway(const char* trans, const char* runway)
{
    size_t n = strlen(trans);
    if (n == 0 || strcmp(trans, "ALL") == 0)
        return 1;
    if (strcmp(trans, runway) == 0)
        return 3;
    return n == 5 && trans[4] == 'B' && strncmp(trans, runway, 4) == 0 && strlen(runway) == 5;
}

/* the runways a transition is for ("RW04B": RW04L and RW04R), added to a list */
static void RunwaysOf(const char* trans, char list[][8], int* count)
{
    int i, j, bFound = 0;
    size_t n = strlen(trans);
    for (i = 0; i < runwayCount && n == 5 && trans[4] == 'B'; i++)
        if (strncmp(runways[i].ident, trans, 4) == 0 && strlen(runways[i].ident) == 5) {
            bFound = 1;
            for (j = 0; j < *count && strcmp(list[j], runways[i].ident) != 0; j++) { }
            if (j == *count && *count < MAX_RUNWAYS)
                Copy(list[(*count)++], 8, runways[i].ident);
        }
    if (bFound)
        return;
    if (n == 0)
        trans = "ALL";
    for (j = 0; j < *count && strcmp(list[j], trans) != 0; j++) { }
    if (j == *count && *count < MAX_RUNWAYS)
        Copy(list[(*count)++], 8, trans);
}

static void WriteRoute(char kind, const char* name, const char* runway, Part** chain, int count)
{
    char head[80], key[60];
    const char* outer = "";
    const Leg* unknown = Unplaced(chain, count);
    int c, i;
    if (unknown != NULL) {
        char why[60];
        snprintf(why, sizeof(why), "no position for %.6s", unknown->f[F_FIX]);
        LeftOut(name, why);
        return;
    }
    /* the outer end names it: a SID's last fix, a STAR's first */
    for (c = 0; c < count; c++) {
        const char* fix = (kind == 'S') ? LastFix(chain[count - 1 - c]) : FirstFix(chain[c]);
        if (fix[0] != 0) {
            outer = fix;
            break;
        }
    }
    if (outer[0] == 0)
        outer = runway;             /* only headings: vectors from the runway */
    for (i = 0; ; i++) {
        snprintf(key, sizeof(key), "%c/%s/%s/%s", kind, name, runway, outer);
        if (NewKey(key))
            break;
        /* two transitions with one end: the second by its own name */
        c = (kind == 'S') ? count - 1 : 0;
        if (i > 0 || PartOf(kind, chain[c]->type) != P_ENROUTE || strcmp(chain[c]->trans, outer) == 0) {
            LeftOut(name, "twice in the file");
            return;
        }
        outer = chain[c]->trans;
    }
    snprintf(head, sizeof(head), "[%s/%-6.6s/%-6.6s/%s/%c]\n", (kind == 'S') ? "SID" : "STAR", name, runway, outer, chain[0]->type);
    Add(&out, head);
    for (c = 0; c < count; c++)
        for (i = chain[c]->first; i >= 0; i = legs[i].next)
            WriteLeg(&legs[i], outer, 0);
    Add(&out, "\n");
}

/* one SID or STAR: every runway x every transition */
static void WriteSidStar(int first)
{
    char kind = parts[first].kind;
    const char* name = parts[first].name;
    char list[MAX_RUNWAYS][8];
    int listCount = 0, i, r, pass;
    for (pass = P_RUNWAY; pass <= P_COMMON; pass++)
        for (i = first; i < partCount; i++) {
            Part* p = &parts[i];
            if (p->kind != kind || strcmp(p->name, name) != 0)
                continue;
            p->bUsed = 1;
            /* a common part of every runway adds none when the runways have their own parts */
            if (PartOf(kind, p->type) == pass && (pass == P_RUNWAY || listCount == 0 || strncmp(p->trans, "RW", 2) == 0))
                RunwaysOf(p->trans, list, &listCount);
        }
    if (listCount == 0)
        RunwaysOf("", list, &listCount);        /* only en route transitions */
    for (r = 0; r < listCount; r++) {
        Part* rw = NULL;
        Part* common = NULL;
        int rwFit = 0, commonFit = 0, routes = 0;
        for (i = first; i < partCount; i++) {
            Part* p = &parts[i];
            int fit = (p->kind == kind && strcmp(p->name, name) == 0) ? ForRunway(p->trans, list[r]) : 0;
            if (PartOf(kind, p->type) == P_RUNWAY && fit > rwFit) { rw = p; rwFit = fit; }
            if (PartOf(kind, p->type) == P_COMMON && fit > commonFit) { common = p; commonFit = fit; }
        }
        for (i = first; i <= partCount; i++) {
            Part* p = (i < partCount) ? &parts[i] : NULL;       /* the last round: without an en route transition, when none fits */
            Part* chain[3];
            int n = 0;
            if (p != NULL && (p->kind != kind || strcmp(p->name, name) != 0 || PartOf(kind, p->type) != P_ENROUTE))
                continue;
            if (p == NULL && routes > 0)
                break;
            if (p != NULL) {
                /* it goes on where the inner part ends (or joins it after vectors) */
                const Part* inner = (common != NULL) ? common : rw;
                const char* a = (inner == NULL) ? "" : (kind == 'S') ? LastFix(inner) : FirstFix(inner);
                const char* b = (kind == 'S') ? FirstFix(p) : LastFix(p);
                if (a[0] != 0 && b[0] != 0 && strcmp(a, b) != 0)
                    continue;
            }
            if (kind == 'S') {
                if (rw != NULL) chain[n++] = rw;
                if (common != NULL) chain[n++] = common;
                if (p != NULL) chain[n++] = p;
            }
            else {
                if (p != NULL) chain[n++] = p;
                if (common != NULL) chain[n++] = common;
                if (rw != NULL) chain[n++] = rw;
            }
            if (n > 0)
                WriteRoute(kind, name, list[r], chain, n);
            routes++;
        }
    }
}

/* an approach's runway by its name ("I24-Z", "R07LY"): "" = to no runway (circling, "VOR-A") */
static void ApproachRunway(const char* name, char* runway)
{
    char base[8];
    int i;
    runway[0] = 0;
    if (strlen(name) < 3 || !isdigit((unsigned char)name[1]) || !isdigit((unsigned char)name[2]))
        return;
    snprintf(base, sizeof(base), "RW%c%c", name[1], name[2]);
    if (name[3] != 0 && strchr("LRCBT", name[3]) != NULL) {
        snprintf(runway, 8, "%s%c", base, name[3]);
        for (i = 0; i < runwayCount; i++)
            if (strcmp(runways[i].ident, runway) == 0)
                return;
        /* the airport has no such runway: the letter is the approach's ("I16B") */
        for (i = 0; i < runwayCount; i++)
            if (strcmp(runways[i].ident, base) == 0) {
                Copy(runway, 8, base);
                return;
            }
        return;
    }
    Copy(runway, 8, base);
}

/* what SkyTouch calls it: by the name's first letter, as its loader does to find the approach a transition belongs to */
static void ApproachTitle(const char* name, char* title, size_t size)
{
    static const char* const types[] = { "BLOC\\BC ", "VVOR ", "IILS ", "JGLS ", "MMLS ", "NNDB ", "PGPS ", "QNDB DME ", "WMLS-A", "XLDA ", "ZMissed ",
        "YMSL-B\\C ", "USDF ", "TTACAN ", "LLOC ", "HRNAV ", "RRNAV ", "GIGS ", "FFMS ", "DVORDME ", "SVORDME " };
    size_t i;
    if (isdigit((unsigned char)name[1]) && isdigit((unsigned char)name[2]))
        for (i = 0; i < sizeof(types) / sizeof(types[0]); i++)
            if (types[i][0] == name[0]) {
                snprintf(title, size, "%s%s", types[i] + 1, name + 1);
                return;
            }
    Copy(title, size, name);
}

static void WriteApproach(int first)
{
    const char* name = parts[first].name;
    Part* final = NULL;
    char runway[8], id[8], title[24], head[80], key[60];
    const Leg* unknown;
    int i, l, mapt = -1, before = -1;
    for (i = first; i < partCount; i++) {
        Part* p = &parts[i];
        if (p->kind != 'A' || strcmp(p->name, name) != 0)
            continue;
        p->bUsed = 1;
        if (p->type != 'A' && final == NULL)
            final = p;
    }
    if (final == NULL || strlen(name) < 3) {
        LeftOut(name, "only its transitions are in the file");
        return;
    }
    if ((unknown = Unplaced(&final, 1)) != NULL) {
        char why[60];
        snprintf(why, sizeof(why), "no position for %.6s", unknown->f[F_FIX]);
        LeftOut(name, why);
        return;
    }
    ApproachRunway(name, runway);
    Copy(id, sizeof(id), name);
    ApproachTitle(id, title, sizeof(title));
    snprintf(key, sizeof(key), "A/%s/%s", runway, title);
    if (!NewKey(key) && name[0] == 'S') {
        /* D10 and S10 are both "VORDME 10" to SkyTouch: S, a VOR approach that uses the DME, is then its "VOR 10" */
        id[0] = 'V';
        ApproachTitle(id, title, sizeof(title));
        snprintf(key, sizeof(key), "A/%s/%s", runway, title);
        for (i = 0; i < partCount; i++)
            if (parts[i].kind == 'A' && strcmp(parts[i].name, id) == 0)
                break;
        if (i < partCount || !NewKey(key))
            id[0] = 0;
    }
    else if (strcmp(keys[keyCount - 1], key) != 0)
        id[0] = 0;
    if (id[0] == 0) {
        LeftOut(name, "another approach has its name");
        return;
    }
    for (i = first; i < partCount; i++) {
        Part* p = &parts[i];
        if (p->kind != 'A' || p->type != 'A' || strcmp(p->name, name) != 0)
            continue;
        if ((unknown = Unplaced(&p, 1)) != NULL) {
            char why[60], which[20];
            snprintf(why, sizeof(why), "no position for %.6s", unknown->f[F_FIX]);
            snprintf(which, sizeof(which), "%.8s %.6s", name, p->trans);
            LeftOut(which, why);
            continue;
        }
        snprintf(head, sizeof(head), "[IAP/%-6.6s/%-6.6s/%s/A/]\n", id, runway, p->trans);
        Add(&out, head);
        for (l = p->first; l >= 0; l = legs[l].next)
            WriteLeg(&legs[l], p->trans, 0);
        Add(&out, "\n");
    }
    /* the missed approach point: 'M' in the 4th column; else the leg before the first missed approach leg ('M' in the 3rd) */
    for (l = final->first; l >= 0; before = l, l = legs[l].next) {
        const char* desc = legs[l].f[F_DESC];
        if (strlen(desc) > 3 && desc[3] == 'M') { mapt = l; break; }
        if (strlen(desc) > 2 && desc[2] == 'M' && before >= 0) { mapt = before; break; }
    }
    snprintf(head, sizeof(head), "[IAP/%-6.6s/%-6.6s/%s/%c/%s]\n", id, runway, airport, final->type, title);
    Add(&out, head);
    for (l = final->first; l >= 0; l = legs[l].next)
        WriteLeg(&legs[l], airport, l == mapt);
    Add(&out, "\n");
}

static void WriteAirport(const char* fileName)
{
    int i;
    ForgetKeys();
    leftOut = 0;
    Clear(&out);
    Add(&out, ";SkyTouch terminal procedures\n;Exported via X-Plane procedure import plugin " XP_VERSION);
    if (cycle[0] != 0) {
        Add(&out, " (positions AIRAC ");
        Add(&out, cycle);
        Add(&out, ")");
    }
    Add(&out, "\n;Source: ");
    Add(&out, fileName);
    Add(&out, " of X-Plane's CIFP folder. The data stays its publisher's\n;Check it against the current charts\n;\n");
    for (i = 0; i < partCount; i++)
        if (!parts[i].bUsed && parts[i].kind != 'A')
            WriteSidStar(i);
    for (i = 0; i < partCount; i++)
        if (!parts[i].bUsed)
            WriteApproach(i);
}

/* ---- the import: from file to file --------------------------------------------------------------------------------------- */

typedef struct File { int index; char kind; char name[40]; } File;   /* kind: 'f' earth_fix, 'v' earth_nav, 'a' an airport's */

static File* files = NULL;
static int fileCount = 0, fileNow = 0;
static int otherFiles = 0;                  /* chosen, but not X-Plane's */
static int bRunning = 0, bStop = 0, bDialog = 0;
static int saved = 0, failed = 0;
static long sids = 0, stars = 0, approaches = 0;
static int bRefused = 0;
static Text answer, html, carry;
static int* asked = NULL;                   /* the legs findPoints was asked for, one for each point */
static int askedCount = 0;
static int lastPercent = -1;

static void Command(const char* json)       /* one more command of the answer */
{
    Add(&answer, (answer.n > 1) ? "," : "");
    Add(&answer, json);
}

static void ReadCommand(double offset)
{
    char b[120];
    snprintf(b, sizeof(b), "{\"command\":\"readFile\",\"name\":\"files\",\"index\":%d,\"offset\":%.0f}", files[fileNow].index, offset);
    Command(b);
}

static void Page(void)                      /* the dialog, as things are now */
{
    char b[300];
    int i;
    Clear(&html);
    Add(&html, "<div style='line-height:1.45'>");
    if (bRunning) {
        int done = fileNow, percent = (fileCount > 0) ? done * 100 / fileCount : 0;
        snprintf(b, sizeof(b), "<p style='margin:0 0 6px'><b>%d of %d files</b></p><progress max='100' value='%d' style='width:100%%;height:14px'></progress><p style='margin:6px 0'>", done, fileCount, percent);
        Add(&html, b);
        if (fileNow < fileCount)
            AddHtml(&html, files[fileNow].name);
        Add(&html, "</p><p style='margin:10px 0 0'><button name='stop'>Stop</button></p>");
    }
    else {
        Add(&html, "<p style='margin:0 0 8px'>Choose airport files of X-Plane's <b>CIFP</b> folder (LGRP.dat, KJFK.dat ...), as many as you like. "
            "Each replaces that airport's SIDs, STARs and approaches in SkyTouch.</p>"
            "<p style='margin:0 0 8px'>Best with <b>earth_fix.dat</b> and <b>earth_nav.dat</b> of the same AIRAC cycle (the folder above CIFP): "
            "choose them first. Without them the positions come from SkyTouch's own database, and procedures with newer fixes are left out.</p>");
        if (fixCount + navCount > 0) {
            snprintf(b, sizeof(b), "<p style='margin:0 0 8px'>&#10003; Positions read: %d fixes, %d navigation aids%s%s</p>", fixCount, navCount, cycle[0] ? ", AIRAC " : "", cycle);
            Add(&html, b);
            if (fixCount == 0 || navCount == 0) {
                Add(&html, "<p style='margin:0 0 8px'>");
                Add(&html, (fixCount == 0) ? "earth_fix.dat" : "earth_nav.dat");
                Add(&html, " is still missing: choose it too.</p>");
            }
        }
        Add(&html, "<p style='margin:0'><button name='choose'>Choose files</button></p>");
        if (bRefused && saved == 0)
            Add(&html, "<hr style='margin:12px 0'><p style='margin:0'>Cancelled: nothing was changed.</p>");
        else if (saved + failed + otherFiles > 0 || bStop) {
            snprintf(b, sizeof(b), "<hr style='margin:12px 0'><p style='margin:0 0 6px'><b>%d airport%s imported</b>: %ld SIDs, %ld STARs, %ld approaches</p>", saved, (saved == 1) ? "" : "s", sids, stars, approaches);
            Add(&html, b);
            if (bRefused) Add(&html, "<p style='margin:0 0 6px'>Cancelled: nothing more was changed.</p>");
            else if (bStop) Add(&html, "<p style='margin:0 0 6px'>Stopped.</p>");
            if (failed > 0 && !bRefused) { snprintf(b, sizeof(b), "<p style='margin:0 0 6px'>%d not imported</p>", failed); Add(&html, b); }
            if (otherFiles > 0) { snprintf(b, sizeof(b), "<p style='margin:0 0 6px'>%d other file%s left alone</p>", otherFiles, (otherFiles == 1) ? "" : "s"); Add(&html, b); }
            if (totalLeftOut > 0) { snprintf(b, sizeof(b), "<p style='margin:0 0 6px'>%ld procedure%s left out</p>", totalLeftOut, (totalLeftOut == 1) ? "" : "s"); Add(&html, b); }
            if (problemCount > 0) {
                Add(&html, "<ul style='margin:0 0 6px;padding-left:18px;font-size:0.9em'>");
                for (i = 0; i < problemCount; i++) { Add(&html, "<li>"); AddHtml(&html, problems[i]); Add(&html, "</li>"); }
                Add(&html, (totalLeftOut + failed > problemCount) ? "<li>...</li></ul>" : "</ul>");
            }
            if (saved > 0) Add(&html, "<p style='margin:0'>Check imported procedures against the current charts before you fly them.</p>");
        }
    }
    Add(&html, "</div>");
    Add(&answer, (answer.n > 1) ? "," : "");
    Add(&answer, "{\"command\":\"dialogBox\",\"id\":\"xplane\",\"caption\":\"X-Plane procedures" XP_SUFFIX "\",\"widthPx\":420,\"html\":\"");
    AddJson(&answer, html.s);
    Add(&answer, "\"}");
    bDialog = 1;
}

static void Progress(void)                  /* the dialog again, once a percent */
{
    int percent = (fileCount > 0) ? fileNow * 100 / fileCount : 0;
    if (bDialog && percent != lastPercent) {
        lastPercent = percent;
        Page();
    }
}

static void Finish(void)
{
    char b[200];
    bRunning = 0;
    Clear(&fileText);
    if (bDialog)
        Page();
    if (saved > 0) {
        snprintf(b, sizeof(b), "{\"command\":\"toast\",\"type\":\"success\",\"text\":\"Procedures of %d airport%s imported\"}", saved, (saved == 1) ? "" : "s");
        Command(b);
    }
}

static void NextFile(void)                  /* fileNow is done */
{
    fileNow++;
    Clear(&fileText);
    Clear(&carry);
    if (bStop || fileNow >= fileCount) {
        Finish();
        return;
    }
    Progress();
    ReadCommand(0);
}

static void Failed(const char* why)
{
    failed++;
    Problem("", why);
    NextFile();
}

static void SaveAirport(void)
{
    WriteAirport(files[fileNow].name);
    totalLeftOut += leftOut;
    if (keyCount == 0) {
        Failed("no procedure could be read");
        return;
    }
    if (out.bFull) {
        Failed("not enough memory");
        return;
    }
    Add(&answer, (answer.n > 1) ? "," : "");
    Add(&answer, "{\"command\":\"saveProcedures\",\"name\":\"save\",\"airport\":\"");
    Add(&answer, airport);
    Add(&answer, "\",\"text\":\"");
    AddJson(&answer, out.s);
    Add(&answer, "\"}");
}

/* the places the files gave; then findPoints for the others, or on to the saving */
static void PlaceLegs(void)
{
    static const char* const kindNames[] = { "fix", "vor", "ndb", "airport" };
    int i, j;
    askedCount = 0;
    if (asked == NULL)
        asked = (int*)malloc(MAX_ASK * sizeof(int));
    for (i = 0; i < legCount; i++) {
        Leg* leg = &legs[i];
        leg->bPlace = (char)(leg->bFix && PlaceOf(leg, &leg->lat, &leg->lng));
        if (!leg->bFix || leg->bPlace || leg->f[F_SUB][0] == 'G' || asked == NULL || askedCount == MAX_ASK)
            continue;
        for (j = 0; j < askedCount; j++) {
            const Leg* a = &legs[asked[j]];
            if (strcmp(a->f[F_FIX], leg->f[F_FIX]) == 0 && strcmp(a->f[F_REGION], leg->f[F_REGION]) == 0 && strcmp(a->f[F_SEC], leg->f[F_SEC]) == 0 && strcmp(a->f[F_SUB], leg->f[F_SUB]) == 0)
                break;
        }
        if (j == askedCount)
            asked[askedCount++] = i;
    }
    /* the files' own cycle knows its fixes: SkyTouch's database is another cycle and is not asked then (but for an airport) */
    if (fixCount > 0 && navCount > 0) {
        for (i = j = 0; i < askedCount; i++)
            if (legs[asked[i]].f[F_SUB][0] == 'A' && legs[asked[i]].f[F_SEC][0] == 'P')
                asked[j++] = asked[i];
        askedCount = j;
    }
    if (askedCount == 0) {
        SaveAirport();
        return;
    }
    Add(&answer, (answer.n > 1) ? "," : "");
    Add(&answer, "{\"command\":\"findPoints\",\"name\":\"points\",\"airport\":\"");
    Add(&answer, airport);
    Add(&answer, "\",\"points\":[");
    for (i = 0; i < askedCount; i++) {
        int bTerminal;
        char kind = FixKind(&legs[asked[i]], &bTerminal);
        Add(&answer, (i > 0) ? ",{\"ident\":\"" : "{\"ident\":\"");
        AddJson(&answer, legs[asked[i]].f[F_FIX]);
        Add(&answer, "\",\"region\":\"");
        AddJson(&answer, legs[asked[i]].f[F_REGION]);
        Add(&answer, "\",\"kind\":\"");
        Add(&answer, kindNames[(kind == 'v') ? 1 : (kind == 'n') ? 2 : (kind == 'p') ? 3 : 0]);
        Add(&answer, bTerminal ? "\",\"terminal\":true}" : "\"}");
    }
    Add(&answer, "]}");
}

static void OnPoints(const char* value)
{
    const char* p = Member(value, "points");
    int i, j;
    p = (p != NULL && *p == '[') ? SkipSpace(p + 1) : "";
    for (i = 0; i < askedCount && *p != 0 && *p != ']'; i++) {
        if (*p == '[') {
            double lat = NumberOf(SkipSpace(p + 1), 1000), lng;
            const char* c = strchr(p, ',');
            lng = (c == NULL) ? 1000 : NumberOf(SkipSpace(c + 1), 1000);
            if (fabs(lat) <= 90 && fabs(lng) <= 180) {
                const Leg* a = &legs[asked[i]];
                for (j = asked[i]; j < legCount; j++) {
                    Leg* leg = &legs[j];
                    if (leg->bFix && !leg->bPlace && strcmp(a->f[F_FIX], leg->f[F_FIX]) == 0 && strcmp(a->f[F_REGION], leg->f[F_REGION]) == 0
                        && strcmp(a->f[F_SEC], leg->f[F_SEC]) == 0 && strcmp(a->f[F_SUB], leg->f[F_SUB]) == 0) {
                        leg->lat = lat;
                        leg->lng = lng;
                        leg->bPlace = 1;
                    }
                }
            }
        }
        p = SkipSpace(SkipValue(p));
        if (*p == ',')
            p = SkipSpace(p + 1);
    }
    SaveAirport();
}

static char KindOfFile(const char* name)
{
    char low[40];
    size_t i, n = strlen(name);
    for (i = 0; i < n && i < sizeof(low) - 1; i++)
        low[i] = (char)tolower((unsigned char)name[i]);
    low[i] = 0;
    if (strcmp(low, "earth_fix.dat") == 0) return 'f';
    if (strcmp(low, "earth_nav.dat") == 0) return 'v';
    if (i != n || n < 7 || n > 8 || strcmp(low + n - 4, ".dat") != 0) return 0;
    for (i = 0; i < n - 4; i++)
        if (!isalnum((unsigned char)low[i])) return 0;
    return 'a';
}

static void OnFiles(const char* value)
{
    static const char order[] = "fva";      /* the positions before the airports */
    const char* list = Member(value, "files");
    const char* p;
    int pass, index;
    if (bRunning || IsTrue(Member(value, "bCancelled")) || list == NULL || *list != '[')
        return;
    if (files == NULL)
        files = (File*)malloc(MAX_FILES * sizeof(File));
    if (files == NULL)
        return;
    fileCount = otherFiles = saved = failed = problemCount = 0;
    sids = stars = approaches = totalLeftOut = 0;
    bRefused = bStop = 0;
    for (pass = 0; pass < 3; pass++) {
        otherFiles = 0;
        for (p = SkipSpace(list + 1), index = 0; *p == '{'; index++) {
            char kind;
            Clear(&carry);
            AddString(&carry, Member(p, "file"));
            kind = KindOfFile(carry.s);
            if (kind == 0)
                otherFiles++;
            else if (kind == order[pass] && fileCount < MAX_FILES) {
                files[fileCount].index = index;
                files[fileCount].kind = kind;
                Copy(files[fileCount++].name, sizeof(files[0].name), carry.s);
            }
            p = SkipSpace(SkipValue(p));
            if (*p == ',')
                p = SkipSpace(p + 1);
        }
    }
    if (fileCount == 0) {
        Page();
        return;
    }
    bRunning = 1;
    fileNow = -1;
    lastPercent = -1;
    if (files[0].kind != 'a' && files[0].kind == 'f')
        ForgetPoints();                     /* a new cycle, not both */
    NextFile();
}

static void OnFile(const char* value)
{
    File* f = &files[fileNow];
    int bEnd = IsTrue(Member(value, "bEnd"));
    const char* text = Member(value, "text");
    if ((int)NumberOf(Member(value, "index"), -1) != f->index)
        return;                             /* an answer to an import of before */
    if (text == NULL) {
        Copy(airport, sizeof(airport), "");
        Problem(f->name, "can not be read");
        failed++;
        NextFile();
        return;
    }
    if (f->kind == 'a') {
        AddString(&fileText, text);
        if (!bEnd && fileText.n < MAX_AIRPORT_BYTES && !bStop) {
            ReadCommand(NumberOf(Member(value, "next"), 0));
            return;
        }
        {
            size_t i;
            Copy(airport, sizeof(airport), f->name);
            airport[strlen(f->name) - 4] = 0;
            for (i = 0; airport[i] != 0; i++)
                airport[i] = (char)toupper((unsigned char)airport[i]);
        }
        if (bStop) { NextFile(); return; }
        if (!bEnd || fileText.bFull) { Failed("the file is too large"); return; }
        if (!ParseAirport()) { Failed("not a CIFP file, or without procedures"); return; }
        PlaceLegs();
        return;
    }
    /* earth_fix.dat / earth_nav.dat: line by line, the last piece of one kept for the next answer */
    {
        char* s;
        AddString(&carry, text);
        s = carry.s;
        for (;;) {
            char* nl = strchr(s, '\n');
            if (nl == NULL)
                break;
            *nl = 0;
            PointLine(s, f->kind == 'v');
            s = nl + 1;
        }
        if (bEnd || bStop) {
            PointLine(s, f->kind == 'v');
            NextFile();
            return;
        }
        carry.n = strlen(s);
        memmove(carry.s, s, carry.n + 1);
        ReadCommand(NumberOf(Member(value, "next"), 0));
    }
}

static void OnSaved(const char* value)
{
    const char* error = Member(value, "error");
    if (error != NULL && *error == '"') {
        if (IsTrue(Member(value, "bRefused"))) {
            bRefused = bStop = 1;
            NextFile();
            return;
        }
        Clear(&carry);
        AddString(&carry, error);
        Failed(carry.s);
        return;
    }
    saved++;
    sids += (long)NumberOf(Member(value, "sids"), 0);
    stars += (long)NumberOf(Member(value, "stars"), 0);
    approaches += (long)NumberOf(Member(value, "approaches"), 0);
    NextFile();
}

/* ---- the plugin's functions ------------------------------------------------------------------------------------------------ */

SKYPLUGIN_EXPORT int32_t SKYPLUGIN_CALL SkyPlugin_ApiVersion(void) { return SKYPLUGIN_API_VERSION; }

SKYPLUGIN_EXPORT int32_t SKYPLUGIN_CALL SkyPlugin_Init(const SkyHost* h)
{
    host = h;
    return 0;
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_GetVersion(void) { return XP_VERSION; }

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_Setup(void)
{
    return "{\"title\": \"X-Plane procedures" XP_SUFFIX "\", \"maxRateHz\": 0.2}";
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_SetupUI(void)
{
    return "{\"buttons\": [{\"name\": \"import\", \"label\": \"Import procedures" XP_SUFFIX "\", \"title\": \"SIDs, STARs and approaches from X-Plane CIFP files\"}]}";
}

SKYPLUGIN_EXPORT const SkyPoint* SKYPLUGIN_CALL SkyPlugin_ExecuteFrame(const SkyFrame* frame, int32_t* count)
{
    (void)frame;
    *count = 0;                             /* it draws nothing */
    return NULL;
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_UIButtonPressed(const char* name, int32_t event, const char* value)
{
    Clear(&answer);
    Add(&answer, "[");
    if (value == NULL)
        value = "";
    if (event == SKYPLUGIN_EVENT_UP) {
        if (strcmp(name, "import") == 0)
            Page();
        else if (strcmp(name, "choose") == 0 && !bRunning)
            Command("{\"command\":\"openFiles\",\"name\":\"files\",\"text\":\"Choose X-Plane CIFP airport files\",\"accept\":[\".dat\"],\"multiple\":true}");
        else if (strcmp(name, "stop") == 0)
            bStop = 1;                      /* after the file it is at */
    }
    else if (event == SKYPLUGIN_EVENT_CLOSED && strcmp(name, "xplane") == 0)
        bDialog = 0;                        /* the import goes on; the side button shows it again */
    else if (event == SKYPLUGIN_EVENT_FILES)
        OnFiles(value);
    else if (bRunning && event == SKYPLUGIN_EVENT_FILE)
        OnFile(value);
    else if (bRunning && event == SKYPLUGIN_EVENT_POINTS)
        OnPoints(value);
    else if (bRunning && event == SKYPLUGIN_EVENT_SAVED)
        OnSaved(value);
    if (answer.n <= 1 || answer.bFull)
        return NULL;
    Add(&answer, "]");
    return answer.s;
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_GetStatus(void)
{
    static char status[80];
    if (bRunning)
        snprintf(status, sizeof(status), "Importing: %d of %d files", fileNow, fileCount);
    else
        snprintf(status, sizeof(status), "%d airports imported since SkyTouch started", saved);
    return status;
}

SKYPLUGIN_EXPORT void SKYPLUGIN_CALL SkyPlugin_Close(void)
{
    Text* texts[] = { &fileText, &out, &answer, &html, &carry };
    size_t i;
    ForgetPoints();
    ForgetKeys();
    for (i = 0; i < sizeof(texts) / sizeof(texts[0]); i++) {
        free(texts[i]->s);
        memset(texts[i], 0, sizeof(Text));
    }
    free(legs); free(parts); free(keys); free(files); free(asked);
    legs = NULL; parts = NULL; keys = NULL; files = NULL; asked = NULL;
    legCount = legSize = partCount = partSize = keySize = fileCount = askedCount = 0;
    bRunning = bDialog = bStop = 0;
    saved = failed = otherFiles = problemCount = 0;
    host = NULL;
}
