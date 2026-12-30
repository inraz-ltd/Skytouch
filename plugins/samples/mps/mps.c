/*
 * mps - a small mission planning sample (plugin API 4): it adds obstacles, zones and points (waypoints, airports) to SkyTouch's data, and
 *   draws where a target will be.
 * Its side menu buttons:
 *   Edit (a GROUP: it opens its buttons beside the menu)
 *     Add obstacle        pickOnMap -> a dialog (name, type, height ft, lighted; the place's lat / lng can be edited)
 *                         -> addPoint "obstacle" (the ground = the terrain where it was tapped)
 *     Add danger zone     pickOnMap again and again: each tap is a corner (drawn as it grows), the bar's Undo takes the last
 *     Add prohibited zone   one back, its OK (from 3 corners; Cancel before) ends it -> a dialog (name, floor ft, ceiling ft, remarks) -> addArea danger /
 *                         prohibited: SkyTouch's own airspace (map, profile, alerts, the flight plan check)
 *     Add point           pickOnMap -> a dialog (ident, name, type: IFR waypoint, VFR reporting point, VFR mandatory
 *                         reporting point, airport, heliport) -> addPoint "waypoint" / "airport" (usable in a route; an
 *                         airport at the ground's elevation where it was tapped)
 *     Remove all          removeAll + the drawings cleared
 *   Add target            a dialog: "Select point" (the dialog closes, the map is tapped, the dialog opens again with
 *                         its place), latitude / longitude / altitude (ft), heading (degrees true), speed
 *                         (Mach), waypoint type (IFR, VFR, VFR mandatory). Calc: the target's place added to SkyTouch as
 *                         the waypoint TARGET of that type (addPoint; the next Calc replaces it), the true airspeed from the Mach number at that altitude (ISA speed of sound),
 *                         the target's track ahead drawn on the map for 10 minutes with its places after 1, 2, 5 and
 *                         10 minutes, and those shown in the dialog. Clear removes the track and the waypoint.
 * The places in the dialogs are SkyTouch's own latitude / longitude / altitude widget ("data-sky-position").
 * While it runs, SkyTouch's own Sketch, Holding, Stopwatch and Record buttons are hidden (SetupUI "hideStandardButtons",
 * the header's SkySideButton flags); they come back when it is turned off.
 * Everything it added goes when the plugin is turned off. Plain C for every build (Windows, Android, WebAssembly);
 * mps_wasm builds this file as a WebAssembly-only plugin. Commands: readmeSetupJson.txt.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "skytouch_plugin.h"

#define PI 3.14159265358979323846
#define EARTH_RADIUS_M 6371008.8
#define MAX_CORNERS 100
/* mps_wasm compiles this file with MPS_SUFFIX " (wasm)" */
#ifndef MPS_SUFFIX
#define MPS_SUFFIX ""
#endif

static const SkyHost* host = NULL;
static char answer[32768];
static char dialog[12288];                                          /* a dialogBox command, put into answer */

/* what the dialogs and taps have given so far */
static double pickLat = NAN, pickLng = NAN, pickGroundFt = NAN;     /* the last place tapped for an obstacle / point */
static const char* zoneKind = "danger";                              /* "danger" or "prohibited" */
static double cornerLat[MAX_CORNERS], cornerLng[MAX_CORNERS];
static int corners = 0;
static int obstacleCount = 0, zoneCount = 0, pointCount = 0;
static int dangerCount = 0, prohibitedCount = 0;                     /* each kind numbered on its own in the default names */
static double tgtLat = NAN, tgtLng = NAN, tgtAltFt = 10000, tgtHeading = 90, tgtMach = 0.8;
/* the target's place as a waypoint: the types addPoint knows, the first one the default */
#define TARGET_IDENT "TARGET"
static const struct { const char* value; const char* label; const char* keys; } targetTypes[] = {
    { "ifr", "IFR waypoint", "\"vfr\":false" },
    { "vfr", "VFR reporting point", "\"vfr\":true" },
    { "vfrMandatory", "VFR mandatory reporting point", "\"vfr\":true,\"compulsory\":true" }
};
#define TARGET_TYPES ((int)(sizeof(targetTypes) / sizeof(targetTypes[0])))
/* Add point's types: the points addPoint can add (kind + its keys), the first one the default */
static const struct { const char* value; const char* label; const char* keys; } pointTypes[] = {
    { "ifr", "IFR waypoint", "\"kind\":\"waypoint\",\"vfr\":false" },
    { "vfr", "VFR reporting point", "\"kind\":\"waypoint\",\"vfr\":true" },
    { "vfrMandatory", "VFR mandatory reporting point", "\"kind\":\"waypoint\",\"vfr\":true,\"compulsory\":true" },
    { "airport", "Airport", "\"kind\":\"airport\"" },
    { "heliport", "Heliport", "\"kind\":\"airport\",\"heliport\":true" }
};
#define POINT_TYPES ((int)(sizeof(pointTypes) / sizeof(pointTypes[0])))
static int pointType = 0;                                            /* the type chosen last: the next dialog's default */
static int tgtType = 0;
static int bTrack = 0;                                               /* the target's track is drawn */

SKYPLUGIN_EXPORT int32_t SKYPLUGIN_CALL SkyPlugin_ApiVersion(void) { return SKYPLUGIN_API_VERSION; }

SKYPLUGIN_EXPORT int32_t SKYPLUGIN_CALL SkyPlugin_Init(const SkyHost* h)
{
    host = h;
    if (host->Log != NULL)
        host->Log(host, SKYPLUGIN_INFO, "mps: started");
    return 0;
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_GetVersion(void) { return "1.3.0"; }

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_Setup(void)
{
    return "{\"title\": \"MPS" MPS_SUFFIX "\", \"layer\": {\"name\": \"MPS" MPS_SUFFIX "\", \"kind\": \"polyline\", \"color\": \"#ff1744\", \"widthPx\": 3, \"show3D\": true}, \"maxRateHz\": 1}";
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_SetupUI(void)
{
    /* the app's own side menu buttons MPS does not use are hidden while it runs (SkySideButton flags) */
    static char ui[1500];
    snprintf(ui, sizeof ui,
        "{\"hideStandardButtons\": %d, \"buttons\": ["
          "{\"name\": \"edit\", \"label\": \"Edit" MPS_SUFFIX "\", \"title\": \"Add obstacles, zones and points\", \"buttons\": ["
            "{\"name\": \"addObstacle\", \"label\": \"Add obstacle\", \"title\": \"Tap the obstacle's place, then give its height\"},"
            "{\"name\": \"addDanger\", \"label\": \"Add danger zone\", \"title\": \"Tap the zone's corners, OK when done\"},"
            "{\"name\": \"addProhibited\", \"label\": \"Add prohibited zone\", \"title\": \"Tap the zone's corners, OK when done\"},"
            "{\"name\": \"addPoint\", \"label\": \"Add point\", \"title\": \"Tap the point's place, then give its ident and type (waypoint, VFR point, airport ...)\"},"
            "{\"name\": \"removeAll\", \"label\": \"Remove all\", \"title\": \"Remove everything MPS added\"}"
          "]},"
          "{\"name\": \"target\", \"label\": \"Add target" MPS_SUFFIX "\", \"title\": \"A target's place, altitude, heading and Mach: its track ahead\"}"
        "]}",
        (int)(SKY_SIDE_BUTTON_SKETCH | SKY_SIDE_BUTTON_HOLDING | SKY_SIDE_BUTTON_STOPWATCH | SKY_SIDE_BUTTON_RECORD));
    return ui;
}

/* nothing is drawn from the aircraft's positions */
SKYPLUGIN_EXPORT const SkyPoint* SKYPLUGIN_CALL SkyPlugin_ExecuteFrame(const SkyFrame* frame, int32_t* count)
{
    (void)frame;
    *count = 0;
    return NULL;
}

SKYPLUGIN_EXPORT void SKYPLUGIN_CALL SkyPlugin_Close(void)
{
    if ((host != NULL) && (host->Log != NULL))
        host->Log(host, SKYPLUGIN_INFO, "mps: closed");
    host = NULL;
}

/* ---- helpers ---- */

/* the text of "key" in a dialog's values JSON ({"name":"Mast","h":"300","lit":"true"}); NULL when it is not there */
static const char* JsonText(const char* json, const char* key, char* out, int size)
{
    char pattern[64];
    const char* p;
    int i = 0;
    out[0] = 0;
    if (json == NULL)
        return NULL;
    snprintf(pattern, sizeof(pattern), "\"%s\":\"", key);
    p = strstr(json, pattern);
    if (p == NULL)
        return NULL;
    p += strlen(pattern);
    while ((*p != 0) && (*p != '"') && (i < size - 1)) {
        if ((*p == '\\') && (p[1] != 0))
            p++;
        out[i++] = *p++;
    }
    out[i] = 0;
    return out;
}

/* a number from the values JSON; NAN when it is missing or not a number */
static double JsonNumber(const char* json, const char* key)
{
    char text[64], *end;
    double v;
    if ((JsonText(json, key, text, sizeof(text)) == NULL) || (text[0] == 0))
        return NAN;
    v = strtod(text, &end);
    while (*end == ' ')
        end++;
    return (*end == 0) ? v : NAN;
}

/* a text the pilot typed, safe for JSON and HTML: letters, digits, space and - . / ( ) , only; at most size - 1 */
static void CleanText(const char* in, char* out, int size, int bUpper)
{
    int i = 0;
    for (; (in != NULL) && (*in != 0) && (i < size - 1); in++) {
        char c = *in;
        if (((c >= 'a') && (c <= 'z')) || ((c >= 'A') && (c <= 'Z')) || ((c >= '0') && (c <= '9')) || (strchr(" -./(),", c) != NULL))
            out[i++] = (bUpper && (c >= 'a') && (c <= 'z')) ? (char)(c - 32) : c;
    }
    out[i] = 0;
    while ((i > 0) && (out[i - 1] == ' '))
        out[--i] = 0;
}

/* an ident: A-Z 0-9 only, upper case, at most 10 */
static void CleanIdent(const char* in, char* out)
{
    int i = 0;
    for (; (in != NULL) && (*in != 0) && (i < 10); in++) {
        char c = *in;
        if ((c >= 'a') && (c <= 'z'))
            c = (char)(c - 32);
        if (((c >= 'A') && (c <= 'Z')) || ((c >= '0') && (c <= '9')))
            out[i++] = c;
    }
    out[i] = 0;
}

static int ValidPlace(double lat, double lng) { return !isnan(lat) && !isnan(lng) && (fabs(lat) <= 90) && (fabs(lng) <= 180); }

/* the place distanceM away on trueDeg from lat / lng (great circle) */
static void Destination(double lat, double lng, double trueDeg, double distanceM, double* outLat, double* outLng)
{
    double d = distanceM / EARTH_RADIUS_M, b = trueDeg * PI / 180, la = lat * PI / 180, lo = lng * PI / 180;
    double la2 = asin(sin(la) * cos(d) + cos(la) * sin(d) * cos(b));
    double lo2 = lo + atan2(sin(b) * sin(d) * cos(la), cos(d) - sin(la) * sin(la2));
    *outLat = la2 * 180 / PI;
    *outLng = fmod(lo2 * 180 / PI + 540, 360) - 180;
}

/* the speed of sound (m/s) at altitudeM in the ISA: 15 C at sea level, -6.5 C / km to 11 km, -56.5 C to 20 km, then +1 C / km */
static double SpeedOfSound(double altitudeM)
{
    double t;
    if (altitudeM < 11000)
        t = 288.15 - 0.0065 * altitudeM;
    else if (altitudeM < 20000)
        t = 216.65;
    else
        t = 216.65 + 0.001 * (altitudeM - 20000);
    return sqrt(1.4 * 287.05287 * t);
}

static const char* Toast(const char* type, const char* text)
{
    snprintf(answer, sizeof(answer), "{\"command\":\"toast\",\"type\":\"%s\",\"text\":\"%s\"}", type, text);
    return answer;
}

/* ---- obstacle and point: a tap, then a dialog ---- */

static const char* ObstacleDialog(void)
{
    snprintf(answer, sizeof(answer), "{\"command\":\"dialogBox\",\"id\":\"obstacle\",\"caption\":\"Add obstacle\",\"widthPx\":340,\"html\":\""
        "<p><label>Name <input name='name' type='text' value='Obstacle %d' style='width:150px'></label></p>"
        "<div data-sky-position='2D' data-lat='%.7f' data-lng='%.7f' style='margin-bottom:1rem'></div>"
        "<p><label>Type <select name='type'><option>TOWER</option><option>CRANE</option><option>ANTENNA</option>"
        "<option>WINDMILL</option><option>BUILDING</option><option>STACK</option></select></label></p>"
        "<p><label>Height above the ground (ft) <input name='height' type='number' min='1' max='3000' value='300' style='width:80px'></label></p>"
        "<p><label><input name='lit' type='checkbox' checked> Lighted</label></p>"
        "<p style='display:flex;gap:8px;justify-content:flex-end'><button name='obstacleCancel'>Cancel</button><button name='obstacleOK'>Add</button></p>\"}",
        obstacleCount + 1, pickLat, pickLng);
    return answer;
}

static const char* AddObstacle(const char* v)
{
    char name[48], type[16], lit[8];
    double lat = JsonNumber(v, "lat"), lng = JsonNumber(v, "lng"), height = JsonNumber(v, "height");
    int n;
    if (!ValidPlace(lat, lng))
        return Toast("warning", "The latitude must be -90 .. 90 and the longitude -180 .. 180 degrees");
    if (isnan(height) || (height <= 0) || (height > 3000))
        return Toast("warning", "The height must be 1 .. 3000 ft");
    JsonText(v, "name", name, sizeof(name));
    CleanText(name, name, 41, 0);
    JsonText(v, "type", type, sizeof(type));
    CleanIdent(type, type);
    JsonText(v, "lit", lit, sizeof(lit));
    obstacleCount++;
    n = snprintf(answer, sizeof(answer), "[{\"command\":\"addPoint\",\"name\":\"obstacle%d\",\"kind\":\"obstacle\",\"lat\":%.6f,\"lng\":%.6f,"
        "\"type\":\"%s\",\"title\":\"%s\",\"heightFt\":%.0f,\"lighted\":%s",
        obstacleCount, lat, lng, (type[0] != 0) ? type : "TOWER", (name[0] != 0) ? name : "Obstacle", height,
        (strcmp(lit, "true") == 0) ? "true" : "false");
    /* the ground where it was tapped, when the place was not moved by hand */
    if (!isnan(pickGroundFt) && (fabs(lat - pickLat) < 1e-5) && (fabs(lng - pickLng) < 1e-5))
        n += snprintf(answer + n, sizeof(answer) - n, ",\"groundFt\":%.0f", pickGroundFt);
    snprintf(answer + n, sizeof(answer) - n, ",\"text\":\"Added by MPS.\"},"
        "{\"command\":\"closeDialog\",\"id\":\"obstacle\"},"
        "{\"command\":\"toast\",\"type\":\"success\",\"text\":\"Obstacle %s added: %.0f ft\"}]",
        (name[0] != 0) ? name : "Obstacle", height);
    return answer;
}

static const char* PointDialog(void)
{
    char types[700];
    int i, n = 0;
    for (i = 0; i < POINT_TYPES; i++)
        n += snprintf(types + n, sizeof(types) - n, "<option value='%s'%s>%s</option>", pointTypes[i].value, (i == pointType) ? " selected" : "", pointTypes[i].label);
    snprintf(answer, sizeof(answer), "{\"command\":\"dialogBox\",\"id\":\"point\",\"caption\":\"Add point\",\"widthPx\":340,\"html\":\""
        "<p><label>Type <select name='pointType'>%s</select></label></p>"
        "<p><label>Ident <input name='ident' type='text' value='MPS%d' maxlength='10' style='width:110px;text-transform:uppercase'></label></p>"
        "<p><label>Name <input name='title' type='text' value='' style='width:150px'></label></p>"
        "<div data-sky-position='2D' data-lat='%.7f' data-lng='%.7f' style='margin-bottom:1rem'></div>"
        "<p style='display:flex;gap:8px;justify-content:flex-end'><button name='pointCancel'>Cancel</button><button name='pointOK'>Add</button></p>\"}",
        types, pointCount + 1, pickLat, pickLng);
    return answer;
}

static const char* AddPoint(const char* v)
{
    char ident[16], title[48], type[20];
    double lat = JsonNumber(v, "lat"), lng = JsonNumber(v, "lng");
    int i, t = -1, n;
    if (!ValidPlace(lat, lng))
        return Toast("warning", "The latitude must be -90 .. 90 and the longitude -180 .. 180 degrees");
    JsonText(v, "pointType", type, sizeof(type));
    for (i = 0; i < POINT_TYPES; i++)
        if (strcmp(type, pointTypes[i].value) == 0)
            t = i;
    if (t < 0)
        return Toast("warning", "Choose the point's type");
    pointType = t;
    JsonText(v, "ident", ident, sizeof(ident));
    CleanIdent(ident, ident);
    if (ident[0] == 0)
        return Toast("warning", "The ident: 1 .. 10 letters or digits");
    JsonText(v, "title", title, sizeof(title));
    CleanText(title, title, 41, 0);
    pointCount++;
    n = snprintf(answer, sizeof(answer), "[{\"command\":\"addPoint\",\"name\":\"point%d\",%s,\"lat\":%.6f,\"lng\":%.6f,"
        "\"ident\":\"%s\",\"title\":\"%s\"",
        pointCount, pointTypes[t].keys, lat, lng, ident, (title[0] != 0) ? title : ident);
    /* an airport's elevation: the ground where it was tapped, when the place was not moved by hand */
    if ((strncmp(pointTypes[t].keys, "\"kind\":\"airport\"", 18) == 0) && !isnan(pickGroundFt) && (fabs(lat - pickLat) < 1e-5) && (fabs(lng - pickLng) < 1e-5))
        n += snprintf(answer + n, sizeof(answer) - n, ",\"elevationFt\":%.0f", pickGroundFt);
    snprintf(answer + n, sizeof(answer) - n, ",\"text\":\"Added by MPS.\"},"
        "{\"command\":\"closeDialog\",\"id\":\"point\"},"
        "{\"command\":\"toast\",\"type\":\"success\",\"text\":\"%s %s added: it can be used in a route\"}]",
        pointTypes[t].label, ident);
    return answer;
}

/* ---- zones: corners by taps ---- */

static const char* ZoneName(void) { return (strcmp(zoneKind, "danger") == 0) ? "Danger zone" : "Prohibited zone"; }
static const char* ZoneColor(void) { return (strcmp(zoneKind, "danger") == 0) ? "#ff9100" : "#ff1744"; }

/* the corners so far as a draft line (closed once it has 3), appended at answer + n */
static int DraftDrawing(int n)
{
    int i;
    n += snprintf(answer + n, sizeof(answer) - n, "{\"command\":\"draw\",\"drawing\":\"zoneDraft\",\"kind\":\"polyline\",\"color\":\"%s\",\"widthPx\":2,\"points\":[", ZoneColor());
    for (i = 0; i < corners; i++)
        n += snprintf(answer + n, sizeof(answer) - n, "%s[%.6f,%.6f,null,\"%d\"]", (i > 0) ? "," : "", cornerLat[i], cornerLng[i], i + 1);
    if (corners >= 3)
        n += snprintf(answer + n, sizeof(answer) - n, ",[%.6f,%.6f,null]", cornerLat[0], cornerLng[0]);
    return n + snprintf(answer + n, sizeof(answer) - n, "]}");
}

/* the next tap; the bar's Undo from the first corner on, and OK in the place of Cancel once the zone can be made */
static int PickCorner(int n)
{
    n += snprintf(answer + n, sizeof(answer) - n, "{\"command\":\"pickOnMap\",\"name\":\"corner\",");
    if (corners > 0)
        n += snprintf(answer + n, sizeof(answer) - n, "\"buttons\":[{\"name\":\"cornerUndo\",\"label\":\"Undo\"}],");
    if (corners < 3)
        return n + snprintf(answer + n, sizeof(answer) - n, "\"text\":\"%s: tap corner %d of at least 3\"}", ZoneName(), corners + 1);
    return n + snprintf(answer + n, sizeof(answer) - n, "\"endText\":\"OK\",\"text\":\"%s: tap corner %d, or OK to finish (%d corners)\"}", ZoneName(), corners + 1, corners);
}

/* the draft as it is now and the next tap */
static const char* NextCorner(void)
{
    int n = snprintf(answer, sizeof(answer), "[");
    n = DraftDrawing(n);
    n += snprintf(answer + n, sizeof(answer) - n, ",");
    n = PickCorner(n);
    snprintf(answer + n, sizeof(answer) - n, "]");
    return answer;
}

static const char* StartZone(const char* kind)
{
    int n;
    zoneKind = kind;
    corners = 0;
    n = snprintf(answer, sizeof(answer), "[{\"command\":\"closeDialog\",\"id\":\"zone\"},");
    n = DraftDrawing(n);
    n += snprintf(answer + n, sizeof(answer) - n, ",");
    n = PickCorner(n);
    snprintf(answer + n, sizeof(answer) - n, "]");
    return answer;
}

static const char* ZoneDialog(void)
{
    snprintf(dialog, sizeof(dialog), "{\"command\":\"dialogBox\",\"id\":\"zone\",\"caption\":\"Add %s\",\"widthPx\":340,\"html\":\""
        "<p>%d corners.</p>"
        "<p><label>Name <input name='name' type='text' value='MPS %s %d' style='width:170px'></label></p>"
        "<p><label>Floor (ft above sea level) <input name='floor' type='number' min='0' max='60000' value='0' style='width:90px'></label></p>"
        "<p><label>Ceiling (ft above sea level) <input name='ceiling' type='number' min='100' max='60000' value='5000' style='width:90px'></label></p>"
        "<p><label>Remarks <input name='remarks' type='text' value='' style='width:190px'></label></p>"
        "<p style='display:flex;gap:8px;justify-content:flex-end'><button name='zoneCancel'>Cancel</button><button name='zoneOK'>Add</button></p>\"}",
        (strcmp(zoneKind, "danger") == 0) ? "danger zone" : "prohibited zone", corners,
        (strcmp(zoneKind, "danger") == 0) ? "Danger" : "Prohibited", ((strcmp(zoneKind, "danger") == 0) ? dangerCount : prohibitedCount) + 1);
    return dialog;
}

static const char* AddZone(const char* v)
{
    char name[48], remarks[128];
    double floorFt = JsonNumber(v, "floor"), ceilingFt = JsonNumber(v, "ceiling");
    int i, n;
    if (corners < 3)
        return Toast("warning", "A zone needs 3 corners at least: start again");
    if (isnan(floorFt) || (floorFt < 0) || (floorFt > 60000))
        return Toast("warning", "The floor must be 0 .. 60000 ft");
    if (isnan(ceilingFt) || (ceilingFt <= floorFt) || (ceilingFt > 60000))
        return Toast("warning", "The ceiling must be above the floor, at most 60000 ft");
    JsonText(v, "name", name, sizeof(name));
    CleanText(name, name, 41, 0);
    JsonText(v, "remarks", remarks, sizeof(remarks));
    CleanText(remarks, remarks, 121, 0);
    zoneCount++;
    if (strcmp(zoneKind, "danger") == 0)
        dangerCount++;
    else
        prohibitedCount++;
    n = snprintf(answer, sizeof(answer), "[{\"command\":\"addArea\",\"name\":\"zone%d\",\"kind\":\"%s\",\"title\":\"%s\",\"points\":[",
        zoneCount, zoneKind, (name[0] != 0) ? name : ZoneName());
    for (i = 0; i < corners; i++)
        n += snprintf(answer + n, sizeof(answer) - n, "%s[%.6f,%.6f]", (i > 0) ? "," : "", cornerLat[i], cornerLng[i]);
    n += snprintf(answer + n, sizeof(answer) - n, "],\"minAltFt\":%.0f,\"maxAltFt\":%.0f,\"text\":\"%s%sAdded by MPS.\"},",
        floorFt, ceilingFt, remarks, (remarks[0] != 0) ? ". " : "");
    corners = 0;
    n = DraftDrawing(n);
    snprintf(answer + n, sizeof(answer) - n, ",{\"command\":\"closeDialog\",\"id\":\"zone\"},"
        "{\"command\":\"toast\",\"type\":\"success\",\"text\":\"%s added: %.0f - %.0f ft\"}]",
        (name[0] != 0) ? name : ZoneName(), floorFt, ceilingFt);
    return answer;
}

static const char* CancelZone(void)
{
    int n;
    corners = 0;
    n = snprintf(answer, sizeof(answer), "[");
    n = DraftDrawing(n);
    snprintf(answer + n, sizeof(answer) - n, ",{\"command\":\"closeDialog\",\"id\":\"zone\"}]");
    return answer;
}

/* ---- target ---- */

/* the target dialog; result = HTML after the inputs (the last Calc), or "" */
static const char* TargetDialog(const char* result)
{
    char lat[24] = "", lng[24] = "", alt[24] = "";      /* "" = not known: the widget shows it as empty */
    char types[400];
    int i, n = 0;
    for (i = 0; i < TARGET_TYPES; i++)
        n += snprintf(types + n, sizeof(types) - n, "<option value='%s'%s>%s</option>", targetTypes[i].value, (i == tgtType) ? " selected" : "", targetTypes[i].label);
    if (!isnan(tgtLat))
        snprintf(lat, sizeof(lat), "%.7f", tgtLat);
    if (!isnan(tgtLng))
        snprintf(lng, sizeof(lng), "%.7f", tgtLng);
    if (!isnan(tgtAltFt))
        snprintf(alt, sizeof(alt), "%.0f", tgtAltFt);
    snprintf(dialog, sizeof(dialog), "{\"command\":\"dialogBox\",\"id\":\"target\",\"caption\":\"Add target\",\"widthPx\":360,\"html\":\""
        "<p><button name='targetPick'>Select point for target</button></p>"
        "<div data-sky-position='3D' data-lat='%s' data-lng='%s' data-alt='%s' style='margin-bottom:1rem'></div>"
        "<p><label>Heading (deg, true) <input name='heading' type='number' min='0' max='360' step='1' value='%.0f' style='width:80px'></label></p>"
        "<p><label>Speed (Mach) <input name='mach' type='number' min='0.05' max='5' step='0.05' value='%.2f' style='width:80px'></label></p>"
        "<p><label>Waypoint type <select name='waypointType'>%s</select></label></p>"
        "<p style='display:flex;gap:8px;justify-content:flex-end'><button name='targetClear'>Clear</button><button name='targetCalc'>Calc</button></p>"
        "%s\"}",
        lat, lng, alt, tgtHeading, tgtMach, types, result);
    return dialog;
}

/* keeps the dialog's values (also when they are not all valid yet): the dialog opens again with them */
static void KeepTargetValues(const char* v)
{
    char type[16];
    double x;
    int i;
    JsonText(v, "waypointType", type, sizeof(type));
    for (i = 0; i < TARGET_TYPES; i++)
        if (strcmp(type, targetTypes[i].value) == 0)
            tgtType = i;
    tgtLat = JsonNumber(v, "lat");
    tgtLng = JsonNumber(v, "lng");
    tgtAltFt = JsonNumber(v, "altFt");
    if (!isnan(x = JsonNumber(v, "heading")))
        tgtHeading = x;
    if (!isnan(x = JsonNumber(v, "mach")))
        tgtMach = x;
}

static const char* CalcTarget(const char* v)
{
    static const int marks[] = { 1, 2, 5, 10 };
    char result[2048];
    double a, tasMs, lat, lng, altM;
    int i, n, r, s;
    KeepTargetValues(v);
    if (!ValidPlace(tgtLat, tgtLng))
        return Toast("warning", "Select the target's point (or type its latitude and longitude)");
    if (isnan(tgtAltFt) || (tgtAltFt < -2000) || (tgtAltFt > 60000))
        return Toast("warning", "Type the target's altitude: -2000 .. 60000 ft");
    if ((tgtHeading < 0) || (tgtHeading > 360))
        return Toast("warning", "The heading must be 0 .. 360 degrees");
    if ((tgtMach < 0.05) || (tgtMach > 5))
        return Toast("warning", "The speed must be Mach 0.05 .. 5");
    altM = tgtAltFt * 0.3048;
    a = SpeedOfSound(altM);
    tasMs = tgtMach * a;
    r = snprintf(result, sizeof(result),
        "<hr><p><b>True airspeed %.0f kt</b> (%.0f km/h, %.0f m/s); speed of sound at %.0f ft: %.0f m/s (ISA).</p>"
        "<table style='width:100%%;border-collapse:collapse;font-size:0.85em'><tr><th style='text-align:left'>After</th><th style='text-align:right'>Dist</th>"
        "<th style='text-align:right'>Lat</th><th style='text-align:right'>Lng</th></tr>",
        tasMs / 0.514444, tasMs * 3.6, tasMs, tgtAltFt, a);
    for (i = 0; i < 4; i++) {
        Destination(tgtLat, tgtLng, tgtHeading, tasMs * 60 * marks[i], &lat, &lng);
        r += snprintf(result + r, sizeof(result) - r, "<tr><td style='white-space:nowrap'>%d min</td><td style='text-align:right;white-space:nowrap'>%.1f NM</td>"
            "<td style='text-align:right'>%.4f</td><td style='text-align:right'>%.4f</td></tr>",
            marks[i], tasMs * 60 * marks[i] / 1852, lat, lng);
    }
    snprintf(result + r, sizeof(result) - r, "</table><p>Added as the %s <b>" TARGET_IDENT "</b>: it can be used in a route.</p>", targetTypes[tgtType].label);
    /* the track: every 15 s for 10 minutes, labelled at the start and at 1, 2, 5, 10 minutes */
    n = snprintf(answer, sizeof(answer), "[{\"command\":\"draw\",\"drawing\":\"targetTrack\",\"kind\":\"polyline\",\"color\":\"#ff1744\",\"widthPx\":3,\"points\":[");
    for (s = 0; s <= 600; s += 15) {
        Destination(tgtLat, tgtLng, tgtHeading, tasMs * s, &lat, &lng);
        n += snprintf(answer + n, sizeof(answer) - n, "%s[%.6f,%.6f,%.0f", (s > 0) ? "," : "", lat, lng, tgtAltFt);
        if (s == 0)
            n += snprintf(answer + n, sizeof(answer) - n, ",\"Target M%.2f %.0f ft\"]", tgtMach, tgtAltFt);
        else if ((s == 60) || (s == 120) || (s == 300) || (s == 600))
            n += snprintf(answer + n, sizeof(answer) - n, ",\"+%d min\"]", s / 60);
        else
            n += snprintf(answer + n, sizeof(answer) - n, "]");
    }
    n += snprintf(answer + n, sizeof(answer) - n, "]},");
    /* its place: SkyTouch's own waypoint; the same name again replaces it */
    n += snprintf(answer + n, sizeof(answer) - n, "{\"command\":\"addPoint\",\"name\":\"target\",\"kind\":\"waypoint\",\"lat\":%.6f,\"lng\":%.6f,"
        "\"ident\":\"" TARGET_IDENT "\",\"title\":\"Target\",%s,\"text\":\"Target at %.0f ft, heading %.0f deg true, Mach %.2f (%.0f kt).\"},",
        tgtLat, tgtLng, targetTypes[tgtType].keys, tgtAltFt, tgtHeading, tgtMach, tasMs / 0.514444);
    bTrack = 1;
    /* the dialog again, with the result under its inputs */
    snprintf(answer + n, sizeof(answer) - n, "%s]", TargetDialog(result));
    return answer;
}

/* ---- the calls ---- */

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_UIButtonPressed(const char* name, int32_t event, const char* value)
{
    if (event == SKYPLUGIN_EVENT_CLOSED) {
        if (strcmp(name, "zone") == 0)
            return CancelZone();        /* the zone's dialog closed by its X: the draft goes */
        return NULL;
    }
    if (event != SKYPLUGIN_EVENT_UP)
        return NULL;
    /* the side menu */
    if (strcmp(name, "addObstacle") == 0)
        return "[{\"command\":\"closeDialog\",\"id\":\"obstacle\"},{\"command\":\"pickOnMap\",\"name\":\"obstacle\",\"text\":\"Tap the obstacle's place\"}]";
    if (strcmp(name, "addPoint") == 0)
        return "[{\"command\":\"closeDialog\",\"id\":\"point\"},{\"command\":\"pickOnMap\",\"name\":\"point\",\"text\":\"Tap the point's place\"}]";
    if (strcmp(name, "addDanger") == 0)
        return StartZone("danger");
    if (strcmp(name, "addProhibited") == 0)
        return StartZone("prohibited");
    if (strcmp(name, "removeAll") == 0) {
        corners = 0;
        bTrack = 0;
        return "[{\"command\":\"removeAll\"},{\"command\":\"draw\",\"drawing\":\"zoneDraft\",\"points\":[]},"
               "{\"command\":\"draw\",\"drawing\":\"targetTrack\",\"points\":[]},"
               "{\"command\":\"toast\",\"type\":\"info\",\"text\":\"Removed everything MPS added\"}]";
    }
    if (strcmp(name, "target") == 0)
        return TargetDialog("");
    /* the dialogs' buttons */
    if (strcmp(name, "obstacleOK") == 0)
        return AddObstacle(value);
    if (strcmp(name, "obstacleCancel") == 0)
        return "{\"command\":\"closeDialog\",\"id\":\"obstacle\"}";
    if (strcmp(name, "pointOK") == 0)
        return AddPoint(value);
    if (strcmp(name, "pointCancel") == 0)
        return "{\"command\":\"closeDialog\",\"id\":\"point\"}";
    if (strcmp(name, "cornerUndo") == 0) {      /* the bar's Undo: the last corner goes */
        if (corners > 0)
            corners--;
        return NextCorner();
    }
    if (strcmp(name, "zoneOK") == 0)
        return AddZone(value);
    if (strcmp(name, "zoneCancel") == 0)
        return CancelZone();
    if (strcmp(name, "targetPick") == 0) {
        /* the dialog would cover the map (a phone): closed while the point is tapped, opened again after it */
        KeepTargetValues(value);
        return "[{\"command\":\"closeDialog\",\"id\":\"target\"},{\"command\":\"pickOnMap\",\"name\":\"targetPoint\",\"text\":\"Tap the target's place\"}]";
    }
    if (strcmp(name, "targetCalc") == 0)
        return CalcTarget(value);
    if (strcmp(name, "targetClear") == 0) {
        KeepTargetValues(value);
        bTrack = 0;
        return "[{\"command\":\"draw\",\"drawing\":\"targetTrack\",\"points\":[]},{\"command\":\"remove\",\"name\":\"target\"}]";
    }
    return NULL;
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_PickOnMap(const char* name, double latDeg, double lngDeg, double altFt)
{
    int bCancel = isnan(latDeg);
    if (strcmp(name, "targetPoint") == 0) {
        if (!bCancel) {
            tgtLat = latDeg;
            tgtLng = lngDeg;
        }
        return TargetDialog("");        /* cancelled: the dialog again as it was */
    }
    if (strcmp(name, "obstacle") == 0) {
        if (bCancel)
            return NULL;
        pickLat = latDeg;
        pickLng = lngDeg;
        pickGroundFt = altFt;
        return ObstacleDialog();
    }
    if (strcmp(name, "point") == 0) {
        if (bCancel)
            return NULL;
        pickLat = latDeg;
        pickLng = lngDeg;
        pickGroundFt = altFt;
        return PointDialog();
    }
    if (strcmp(name, "corner") == 0) {
        int n;
        if (bCancel) {
            if (corners >= 3)
                return ZoneDialog();
            CancelZone();
            n = (int)strlen(answer) - 1;    /* the array without its "]": a toast added */
            snprintf(answer + n, sizeof(answer) - n, ",{\"command\":\"toast\",\"type\":\"warning\",\"text\":\"A zone needs 3 corners at least: nothing added\"}]");
            return answer;
        }
        if (corners < MAX_CORNERS) {
            cornerLat[corners] = latDeg;
            cornerLng[corners] = lngDeg;
            corners++;
        }
        if (corners < MAX_CORNERS)
            return NextCorner();
        /* no more corners: the dialog */
        n = snprintf(answer, sizeof(answer), "[");
        n = DraftDrawing(n);
        snprintf(answer + n, sizeof(answer) - n, ",%s]", ZoneDialog());
        return answer;
    }
    return NULL;
}
