/*
 * range_rings - a Skytouch sample plugin, written by following the plugin guide for AI agents
 * (https://skytouch.app/assets/skytouch-plugin-ai-agent-guide.md) and nothing else, as a test of it.
 *
 * Rings every <spacingNM> NM (setting, <count> of them) around the aircraft, or around a place the pilot tapped.
 * Side menu: "Pin" (pickOnMap: rings around the tapped place, and a line from the aircraft to it with its distance),
 * "Follow" (rings around the aircraft again), and a group "Rings" with "Spacing..." (a dialog) and "Clear".
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "skytouch_plugin.h"

#define PI 3.14159265358979323846
#ifndef RR_TITLE                        /* the WebAssembly-only twin gives its own */
#define RR_TITLE "Range rings"
#define RR_COLOR "#76ff03"
#endif
#define RING_POINTS 72
#define MAX_RINGS 10

static const SkyHost* host = NULL;
static double spacingNM = 2;            /* setting "spacingNM", default as in Setup */
static int ringCount = 3;               /* setting "count" */
static int pinned = 0;                  /* rings around the pin, not the aircraft */
static double pinLat, pinLng, pinFt;
static int haveAircraft = 0;
static SkyFrame last;

static SkyPoint rings[MAX_RINGS * (RING_POINTS + 2)];
static char command[16384];
static char status[128];

static void Destination(double lat, double lng, double courseDeg, double distNM, double* outLat, double* outLng)
{
    double d = distNM / 3440.065, b = courseDeg * PI / 180, p1 = lat * PI / 180, l1 = lng * PI / 180;
    double p2 = asin(sin(p1) * cos(d) + cos(p1) * sin(d) * cos(b));
    double l2 = l1 + atan2(sin(b) * sin(d) * cos(p1), cos(d) - sin(p1) * sin(p2));
    *outLat = p2 * 180 / PI;
    *outLng = fmod(l2 * 180 / PI + 540, 360) - 180;
}

static double DistanceNM(double lat1, double lng1, double lat2, double lng2)
{
    double p1 = lat1 * PI / 180, p2 = lat2 * PI / 180, dp = p2 - p1, dl = (lng2 - lng1) * PI / 180;
    double a = sin(dp / 2) * sin(dp / 2) + cos(p1) * cos(p2) * sin(dl / 2) * sin(dl / 2);
    return 2 * 3440.065 * atan2(sqrt(a), sqrt(1 - a));
}

static double BearingDeg(double lat1, double lng1, double lat2, double lng2)
{
    double p1 = lat1 * PI / 180, p2 = lat2 * PI / 180, dl = (lng2 - lng1) * PI / 180;
    double b = atan2(sin(dl) * cos(p2), cos(p1) * sin(p2) - sin(p1) * cos(p2) * cos(dl)) * 180 / PI;
    return fmod(b + 360, 360);
}

static void SetSpacing(const char* v)
{
    if (v == NULL) return;
    double x = atof(v);
    if (x >= 0.5 && x <= 50) spacingNM = x;
}

static void SetCount(const char* v)
{
    if (v == NULL) return;
    int n = atoi(v);
    if (n >= 1 && n <= MAX_RINGS) ringCount = n;
}

/* rings around lat / lng into the static array; returns the number of points (each ring ends with a NaN break) */
static int MakeRings(double lat, double lng, double altFt)
{
    int r, i, n = 0;
    for (r = 1; r <= ringCount; r++) {
        for (i = 0; i <= RING_POINTS; i++) {
            Destination(lat, lng, 360.0 * i / RING_POINTS, spacingNM * r, &rings[n].latDeg, &rings[n].lngDeg);
            rings[n].altFt = altFt;
            n++;
        }
        rings[n].latDeg = NAN; rings[n].lngDeg = NAN; rings[n].altFt = NAN;
        n++;
    }
    return n;
}

/* the value of "key" in a flat {"key": "value", ...} JSON object (a dialog's values); copies it into out */
static int ValueOf(const char* json, const char* key, char* out, size_t outSize)
{
    char pattern[64];
    const char *p, *e;
    if (json == NULL) return 0;
    snprintf(pattern, sizeof(pattern), "\"%s\"", key);
    p = strstr(json, pattern);
    if (p == NULL) return 0;
    p = strchr(p + strlen(pattern), ':');
    if (p == NULL) return 0;
    p++;
    while (*p == ' ') p++;
    if (*p == '"') {
        p++;
        e = strchr(p, '"');
    } else {
        e = p;
        while (*e && *e != ',' && *e != '}') e++;
    }
    if (e == NULL || (size_t)(e - p) >= outSize) return 0;
    memcpy(out, p, e - p);
    out[e - p] = 0;
    return 1;
}

SKYPLUGIN_EXPORT int32_t SKYPLUGIN_CALL SkyPlugin_ApiVersion(void) { return SKYPLUGIN_API_VERSION; }

SKYPLUGIN_EXPORT int32_t SKYPLUGIN_CALL SkyPlugin_Init(const SkyHost* h)
{
    host = h;
    if (host->GetSetting != NULL) {
        SetSpacing(host->GetSetting(host, "spacingNM"));
        SetCount(host->GetSetting(host, "count"));
    }
    if (host->Log != NULL) host->Log(host, SKYPLUGIN_INFO, "range_rings: started");
    return 0;
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_GetVersion(void) { return "1.0.0"; }

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_Setup(void)
{
    return "{"
        "\"title\": \"" RR_TITLE "\","
        "\"layer\": { \"name\": \"" RR_TITLE "\", \"kind\": \"polyline\", \"color\": \"" RR_COLOR "\", \"widthPx\": 2, \"show3D\": true },"
        "\"maxRateHz\": 2,"
        "\"settings\": ["
          "{ \"key\": \"spacingNM\", \"label\": \"Ring spacing\", \"type\": \"number\", \"min\": 0.5, \"max\": 50, \"step\": 0.5,"
          "  \"unit\": \"NM\", \"default\": 2 },"
          "{ \"key\": \"count\", \"label\": \"Rings\", \"type\": \"number\", \"min\": 1, \"max\": 10, \"step\": 1, \"default\": 3 }"
        "]"
        "}";
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_SetupUI(void)
{
    /* the app's own bearing button is hidden while the plugin runs (hideStandardButtons: SkySideButton flags) */
    static char ui[700];
    snprintf(ui, sizeof ui, "{ \"hideStandardButtons\": %d, \"buttons\": ["
        "{ \"name\": \"pin\", \"label\": \"Pin\", \"title\": \"Rings around a place you tap\" },"
        "{ \"name\": \"follow\", \"label\": \"Follow\", \"title\": \"Rings around the aircraft\" },"
        "{ \"name\": \"rings\", \"label\": \"Rings\", \"title\": \"Ring options\", \"buttons\": ["
          "{ \"name\": \"rings.spacing\", \"label\": \"Spacing...\" },"
          "{ \"name\": \"rings.clear\", \"label\": \"Clear line\" }"
        "] }"
        "] }", (int)SKY_SIDE_BUTTON_BEARING);
    return ui;
}

SKYPLUGIN_EXPORT const SkyPoint* SKYPLUGIN_CALL SkyPlugin_ExecuteFrame(const SkyFrame* f, int32_t* count)
{
    *count = 0;
    if (!isnan(f->latDeg) && !isnan(f->lngDeg)) {
        last = *f;
        haveAircraft = 1;
    }
    if (pinned) {
        *count = MakeRings(pinLat, pinLng, pinFt);
        return rings;
    }
    if (!haveAircraft)
        return NULL;
    *count = MakeRings(last.latDeg, last.lngDeg, isnan(last.altFt) ? NAN : last.altFt);
    return rings;
}

/* the line from the aircraft to the pin, with its distance and bearing as the pin's label */
static const char* PinLine(void)
{
    char label[64];
    if (!haveAircraft)
        return "{\"command\":\"draw\",\"drawing\":\"toPin\",\"points\":[]}";
    double d = DistanceNM(last.latDeg, last.lngDeg, pinLat, pinLng);
    double b = BearingDeg(last.latDeg, last.lngDeg, pinLat, pinLng);
    snprintf(label, sizeof(label), "%.1f NM %03.0f T", d, b);
    int n = snprintf(command, sizeof(command),
        "[{\"command\":\"draw\",\"drawing\":\"toPin\",\"color\":\"#ff4081\",\"points\":[[%.6f,%.6f,null],[%.6f,%.6f,null,\"%s\"]]},"
        "{\"command\":\"toast\",\"type\":\"info\",\"text\":\"Pinned: %s from the aircraft\"}]",
        last.latDeg, last.lngDeg, pinLat, pinLng, label, label);
    if (n < 0 || (size_t)n >= sizeof(command))
        return NULL;
    return command;
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_UIButtonPressed(const char* name, int32_t event, const char* value)
{
    if (strcmp(name, "spacingDlg") == 0 && event == SKYPLUGIN_EVENT_CLOSED)
        return NULL;
    if (strcmp(name, "ok") == 0 && event == SKYPLUGIN_EVENT_UP) {
        char v[32];
        if (ValueOf(value, "spacing", v, sizeof(v))) SetSpacing(v);
        if (ValueOf(value, "count", v, sizeof(v))) SetCount(v);
        snprintf(command, sizeof(command),
            "[{\"command\":\"closeDialog\",\"id\":\"spacingDlg\"},"
            "{\"command\":\"toast\",\"type\":\"success\",\"text\":\"%d rings, %.1f NM apart\"}]", ringCount, spacingNM);
        return command;
    }
    if (event != SKYPLUGIN_EVENT_UP)
        return NULL;
    if (strcmp(name, "pin") == 0)
        return "{\"command\":\"pickOnMap\",\"name\":\"pin\",\"text\":\"Tap the rings' centre\"}";
    if (strcmp(name, "follow") == 0) {
        pinned = 0;
        return "{\"command\":\"draw\",\"drawing\":\"toPin\",\"points\":[]}";
    }
    if (strcmp(name, "rings.clear") == 0)
        return "{\"command\":\"draw\",\"drawing\":\"toPin\",\"points\":[]}";
    if (strcmp(name, "rings.spacing") == 0) {
        snprintf(command, sizeof(command),
            "{\"command\":\"dialogBox\",\"id\":\"spacingDlg\",\"caption\":\"Range rings\",\"widthPx\":320,"
            "\"html\":\"<p><label>Spacing NM <input name='spacing' type='number' min='0.5' max='50' step='0.5' value='%.1f'></label></p>"
            "<p><label>Rings <input name='count' type='number' min='1' max='10' value='%d'></label></p>"
            "<p><button name='ok'>OK</button></p>\"}", spacingNM, ringCount);
        return command;
    }
    return NULL;
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_PickOnMap(const char* name, double latDeg, double lngDeg, double altFt)
{
    if (strcmp(name, "pin") != 0 || isnan(latDeg) || isnan(lngDeg))
        return NULL;                    /* cancelled */
    pinned = 1;
    pinLat = latDeg;
    pinLng = lngDeg;
    pinFt = altFt;                      /* NaN without terrain data: on the ground in 3D */
    return PinLine();
}

SKYPLUGIN_EXPORT void SKYPLUGIN_CALL SkyPlugin_SetSetting(const char* key, const char* value)
{
    if (strcmp(key, "spacingNM") == 0) SetSpacing(value);
    else if (strcmp(key, "count") == 0) SetCount(value);
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_GetStatus(void)
{
    snprintf(status, sizeof(status), "%d rings, %.1f NM apart, around %s", ringCount, spacingNM,
        pinned ? "the pin" : "the aircraft");
    return status;
}

SKYPLUGIN_EXPORT void SKYPLUGIN_CALL SkyPlugin_Close(void)
{
    if (host != NULL && host->Log != NULL) host->Log(host, SKYPLUGIN_INFO, "range_rings: closed");
    host = NULL;
}
