/*
 * get_route - the "getRoute" command: SkyTouch gives the current route in detail - the nav log's legs (positions, tracks, altitudes,
 *   speeds, wind, times, fuel, minimum altitudes), the points, the totals, TOC / TOD and the route text - back as
 *   UIButtonPressed(name, SKYPLUGIN_EVENT_ROUTE, the route JSON).
 *   Route  asks for it; the answer is read with a few strstr calls (no JSON library): every leg drawn as a line with the
 *          point it ends at and its ETA, and a message box with the totals
 *   A route without a nav log (no active aircraft, no route): bValid false and an error text: a toast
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
        host->Log(host, SKYPLUGIN_INFO, "get_route: started");
    return 0;
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_GetVersion(void) { return "1.0.0"; }

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_Setup(void)
{
    return "{\"title\": \"Get route command\", \"layer\": {\"name\": \"Get route command\", \"kind\": \"polyline\", \"color\": \"#e040fb\", \"widthPx\": 3, \"show3D\": true}, \"maxRateHz\": 1}";
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_SetupUI(void)
{
    return "{\"buttons\": [{\"name\": \"route\", \"label\": \"Route\", \"title\": \"Read the current route: its legs drawn with their ETAs, and a summary\"}, {\"name\": \"clear\", \"label\": \"Clear\", \"title\": \"Remove the drawing\"}]}";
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
        host->Log(host, SKYPLUGIN_INFO, "get_route: closed");
    host = NULL;
}

static double Num(const char* p, const char* key, double def)
{
    char pattern[48];
    const char* q;
    snprintf(pattern, sizeof(pattern), "\"%s\":", key);
    q = strstr(p, pattern);
    return (q == NULL) ? def : atof(q + strlen(pattern));
}

/* the text of "key":"..." after p (cut to size) into out; NULL when not there */
static const char* Text(const char* p, const char* key, char* out, int size)
{
    char pattern[48];
    const char* q;
    int i = 0;
    snprintf(pattern, sizeof(pattern), "\"%s\":\"", key);
    q = strstr(p, pattern);
    out[0] = 0;
    if (q == NULL)
        return NULL;
    q += strlen(pattern);
    while ((*q != 0) && (*q != '"') && (i < size - 1))
        out[i++] = *q++;
    out[i] = 0;
    return out;
}

static char drawing[200000];

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_UIButtonPressed(const char* name, int32_t event, const char* value)
{
    if ((event == SKYPLUGIN_EVENT_ROUTE) && (strcmp(name, "route") == 0) && (value != NULL)) {
        char dep[64], arr[64], unit[16], err[200], to[64], eta[40], text[600];
        const char* legs = strstr(value, "\"legs\":[");
        const char* p;
        int n, count = 0;
        if (strstr(value, "\"bValid\":true") == NULL) {
            Text(value, "error", err, sizeof(err));
            snprintf(answer, sizeof(answer), "{\"command\":\"toast\",\"type\":\"warning\",\"text\":\"No route: %s\"}", err[0] ? err : "not known");
            return answer;
        }
        /* every leg: a line from its start to its end, labelled with the point it ends at and the ETA (hh:mm of "eta") */
        n = snprintf(drawing, sizeof(drawing), "[{\"command\":\"draw\",\"drawing\":\"route\",\"kind\":\"polyline\",\"color\":\"#e040fb\",\"widthPx\":4,\"points\":[");
        for (p = legs ? strstr(legs, "{\"from\":") : NULL; p != NULL; p = strstr(p + 1, "{\"from\":")) {
            Text(p, "to", to, sizeof(to));
            Text(p, "eta", eta, sizeof(eta));
            if (count == 0)
                n += snprintf(drawing + n, sizeof(drawing) - n, "[%.6f,%.6f,%d]", Num(p, "fromLat", 0), Num(p, "fromLng", 0), (int)Num(p, "altFromFt", 0));
            n += snprintf(drawing + n, sizeof(drawing) - n, ",[%.6f,%.6f,%d,\"%s %.5sZ\"]", Num(p, "toLat", 0), Num(p, "toLng", 0),
                (int)Num(p, "altToFt", 0), to, (strlen(eta) >= 16) ? eta + 11 : "");
            count++;
            if (n > (int)sizeof(drawing) - 400)
                break;
        }
        Text(value, "departure", dep, sizeof(dep));
        Text(value, "arrival", arr, sizeof(arr));
        Text(value, "fuelUnit", unit, sizeof(unit));
        Text(value, "text", text, sizeof(text));
        snprintf(drawing + n, sizeof(drawing) - n, "]},{\"command\":\"messageBox\",\"id\":\"summary\",\"caption\":\"Route %s - %s\","
            "\"text\":\"%d legs, %.1f NM, %.0f min, fuel %.1f %s\nCruise %.0f ft\n%s\"}]",
            dep, arr, count, Num(value, "distanceNM", 0), Num(value, "timeMin", 0), Num(value, "fuel", 0), unit, Num(value, "cruiseAltFt", 0), text);
        return drawing;
    }
    if (event != SKYPLUGIN_EVENT_UP)
        return NULL;
    if (strcmp(name, "route") == 0)
        return "{\"command\":\"getRoute\",\"name\":\"route\"}";
    if (strcmp(name, "clear") == 0)
        return "{\"command\":\"draw\",\"drawing\":\"route\",\"points\":[]}";
    return NULL;
}
