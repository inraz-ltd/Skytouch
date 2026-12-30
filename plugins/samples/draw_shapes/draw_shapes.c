/*
 * draw_shapes - the "draw" command: each button replaces a NAMED drawing of the plugin (several stay on the map at once).
 *   Towers  kind "symbol": images/tower.svg of the package, 32 px, a label under each
 *   Area    kind "polygon", its own color and width (over the Setup layer's)
 *   Track   kind "polyline" with altitudes (feet): in the 3D view it climbs; a null point breaks the line
 *   Dots    kind "points" with labels
 *   Clear   an ARRAY of draw commands without points: every drawing removed
 * A button acts on its release (SKYPLUGIN_EVENT_UP); its press (DOWN) answers nothing (NULL).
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
        host->Log(host, SKYPLUGIN_INFO, "draw_shapes: started");
    return 0;
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_GetVersion(void) { return "1.0.0"; }

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_Setup(void)
{
    return "{\"title\": \"Draw command\", \"layer\": {\"name\": \"Draw command\", \"kind\": \"polyline\", \"color\": \"#00e5ff\", \"widthPx\": 3, \"show3D\": true}, \"maxRateHz\": 1}";
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_SetupUI(void)
{
    return "{\"buttons\": [{\"name\": \"towers\", \"label\": \"Towers\", \"title\": \"Symbols with a picture of the package and labels\"}, {\"name\": \"area\", \"label\": \"Area\", \"title\": \"A polygon over Frankfurt\"}, {\"name\": \"track\", \"label\": \"Track\", \"title\": \"A line climbing from EDDF\"}, {\"name\": \"dots\", \"label\": \"Dots\", \"title\": \"Points with labels\"}, {\"name\": \"clear\", \"label\": \"Clear\", \"title\": \"Remove every drawing of this sample\"}]}";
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
        host->Log(host, SKYPLUGIN_INFO, "draw_shapes: closed");
    host = NULL;
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_UIButtonPressed(const char* name, int32_t event, const char* value)
{
    (void)value;
    if (event != SKYPLUGIN_EVENT_UP)
        return NULL;
    if (strcmp(name, "towers") == 0)
        return "{\"command\":\"draw\",\"drawing\":\"towers\",\"kind\":\"symbol\",\"image\":\"tower.svg\",\"sizePx\":32,"
               "\"points\":[[50.06,8.53,900,\"Tower A\"],[50.02,8.62,800,\"Tower B\"],[49.99,8.52,750,\"Tower C\"]]}";
    if (strcmp(name, "area") == 0)
        return "{\"command\":\"draw\",\"drawing\":\"area\",\"kind\":\"polygon\",\"color\":\"#ff4081\",\"widthPx\":4,"
               "\"points\":[[50.14,8.58,2000],[50.14,8.75,2000],[50.08,8.80,2000],[50.04,8.65,2000]]}";
    if (strcmp(name, "track") == 0) {
        int i, n = snprintf(answer, sizeof(answer), "{\"command\":\"draw\",\"drawing\":\"track\",\"kind\":\"polyline\",\"color\":\"#ffea00\",\"points\":[");
        for (i = 0; i <= 20; i++)           /* 20 legs south-east of EDDF, from 364 ft up to 4,364 ft */
            n += snprintf(answer + n, sizeof(answer) - n, "%s[%.5f,%.5f,%d]", (i > 0) ? "," : "", 50.0333 - i * 0.008, 8.5706 + i * 0.014, 364 + i * 200);
        n += snprintf(answer + n, sizeof(answer) - n, ",null,[49.82,8.98,null],[49.78,9.06,null]]}");   /* a second line, altitude not known */
        return answer;
    }
    if (strcmp(name, "dots") == 0)
        return "{\"command\":\"draw\",\"drawing\":\"dots\",\"kind\":\"points\",\"color\":\"#76ff03\",\"widthPx\":5,"
               "\"points\":[[50.12,8.45,null,\"North\"],[49.94,8.45,null,\"South\"]]}";
    if (strcmp(name, "clear") == 0)
        return "[{\"command\":\"draw\",\"drawing\":\"towers\",\"points\":[]},{\"command\":\"draw\",\"drawing\":\"area\",\"points\":[]},"
               "{\"command\":\"draw\",\"drawing\":\"track\",\"points\":[]},{\"command\":\"draw\",\"drawing\":\"dots\",\"points\":[]}]";
    return NULL;
}
