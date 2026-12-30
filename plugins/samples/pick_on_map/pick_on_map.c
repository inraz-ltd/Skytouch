/*
 * pick_on_map - the "pickOnMap" command and SkyPlugin_PickOnMap: the pilot taps a place on the map.
 *   Mark   pickOnMap "mark"; PickOnMap answers a symbol (images/flag.svg) labelled with the terrain height there
 *   Line   pickOnMap "from", then (from PickOnMap) pickOnMap "to": the line between the two places, its length (NM)
 *   Cancel (the bar's button, Escape): PickOnMap gets NaN, NaN, NaN
 * Plain C for every build (Windows, Android, WebAssembly). Commands: readmeSetupJson.txt section 4.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "skytouch_plugin.h"

static const SkyHost* host = NULL;
static char answer[8192];

SKYPLUGIN_EXPORT int32_t SKYPLUGIN_CALL SkyPlugin_ApiVersion(void) { return SKYPLUGIN_API_VERSION; }

SKYPLUGIN_EXPORT int32_t SKYPLUGIN_CALL SkyPlugin_Init(const SkyHost* h)
{
    host = h;
    if (host->Log != NULL)
        host->Log(host, SKYPLUGIN_INFO, "pick_on_map: started");
    return 0;
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_GetVersion(void) { return "1.0.0"; }

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_Setup(void)
{
    return "{\"title\": \"Pick on map command\", \"layer\": {\"name\": \"Pick on map command\", \"kind\": \"polyline\", \"color\": \"#00e676\", \"widthPx\": 3, \"show3D\": true}, \"maxRateHz\": 1}";
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_SetupUI(void)
{
    return "{\"buttons\": [{\"name\": \"mark\", \"label\": \"Mark\", \"title\": \"Tap a place: a flag with its terrain height\"}, {\"name\": \"line\", \"label\": \"Line\", \"title\": \"Tap two places: the line between them and its length\"}, {\"name\": \"clear\", \"label\": \"Clear\", \"title\": \"Remove the marks\"}]}";
}

/* nothing is drawn from the aircraft's positions: this sample draws only as answers to its buttons */
SKYPLUGIN_EXPORT const SkyPoint* SKYPLUGIN_CALL SkyPlugin_ExecuteFrame(const SkyFrame* frame, int32_t* count)
{
    (void)frame;
    *count = 0;
    return NULL;
}

SKYPLUGIN_EXPORT void SKYPLUGIN_CALL SkyPlugin_Close(void)
{
    if ((host != NULL) && (host->Log != NULL))
        host->Log(host, SKYPLUGIN_INFO, "pick_on_map: closed");
    host = NULL;
}

#define PI 3.14159265358979323846
static double fromLat, fromLng;

static double DistNM(double la1, double lo1, double la2, double lo2)
{
    double r = PI / 180, a = sin((la2 - la1) * r / 2), b = sin((lo2 - lo1) * r / 2);
    double h = a * a + cos(la1 * r) * cos(la2 * r) * b * b;
    return 2 * 3440.065 * asin(sqrt(h));
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_UIButtonPressed(const char* name, int32_t event, const char* value)
{
    (void)value;
    if (event != SKYPLUGIN_EVENT_UP)
        return NULL;
    if (strcmp(name, "mark") == 0)
        return "{\"command\":\"pickOnMap\",\"name\":\"mark\",\"text\":\"Tap a place for a flag\"}";
    if (strcmp(name, "line") == 0)
        return "{\"command\":\"pickOnMap\",\"name\":\"from\",\"text\":\"Tap where the line starts\"}";
    if (strcmp(name, "clear") == 0)
        return "[{\"command\":\"draw\",\"drawing\":\"flags\",\"points\":[]},{\"command\":\"draw\",\"drawing\":\"line\",\"points\":[]}]";
    return NULL;
}

/* the tap: the place and the terrain there in feet (NaN where SkyTouch has no terrain data); all NaN = cancelled */
SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_PickOnMap(const char* name, double latDeg, double lngDeg, double altFt)
{
    if (isnan(latDeg))
        return "{\"command\":\"toast\",\"text\":\"Pick cancelled\",\"ms\":2000}";
    if (strcmp(name, "mark") == 0) {
        if (isnan(altFt))
            snprintf(answer, sizeof(answer), "{\"command\":\"draw\",\"drawing\":\"flags\",\"kind\":\"symbol\",\"image\":\"flag.svg\",\"sizePx\":36,"
                "\"points\":[[%.6f,%.6f,null,\"no terrain data\"]]}", latDeg, lngDeg);
        else
            snprintf(answer, sizeof(answer), "{\"command\":\"draw\",\"drawing\":\"flags\",\"kind\":\"symbol\",\"image\":\"flag.svg\",\"sizePx\":36,"
                "\"points\":[[%.6f,%.6f,%.0f,\"%.0f ft\"]]}", latDeg, lngDeg, altFt, altFt);
        return answer;
    }
    if (strcmp(name, "from") == 0) {
        fromLat = latDeg;
        fromLng = lngDeg;
        return "{\"command\":\"pickOnMap\",\"name\":\"to\",\"text\":\"Tap where the line ends\"}";
    }
    if (strcmp(name, "to") == 0) {
        snprintf(answer, sizeof(answer), "{\"command\":\"draw\",\"drawing\":\"line\",\"kind\":\"polyline\",\"color\":\"#00e676\",\"widthPx\":4,"
            "\"points\":[[%.6f,%.6f,null],[%.6f,%.6f,null,\"%.1f NM\"]]}", fromLat, fromLng, latDeg, lngDeg, DistNM(fromLat, fromLng, latDeg, lngDeg));
        return answer;
    }
    return NULL;
}
