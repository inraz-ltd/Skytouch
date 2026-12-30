/*
 * set_route - the "setRoute" command: the route replaced by a route text (as the route editor reads it: points, airways,
 *   procedures). An empty route is replaced at once; when there is a route, SkyTouch asks the pilot first.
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
        host->Log(host, SKYPLUGIN_INFO, "set_route: started");
    return 0;
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_GetVersion(void) { return "1.0.0"; }

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_Setup(void)
{
    return "{\"title\": \"Set route command\", \"layer\": {\"name\": \"Set route command\", \"kind\": \"polyline\", \"color\": \"#ea80fc\", \"widthPx\": 3, \"show3D\": true}, \"maxRateHz\": 1}";
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_SetupUI(void)
{
    return "{\"buttons\": [{\"name\": \"south\", \"label\": \"EDDF-EDDM\", \"title\": \"Frankfurt - Munich\"}, {\"name\": \"north\", \"label\": \"EDDM-EDDF\", \"title\": \"Munich - Frankfurt\"}, {\"name\": \"bad\", \"label\": \"Bad route\", \"title\": \"A route text with an unknown point\"}]}";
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
        host->Log(host, SKYPLUGIN_INFO, "set_route: closed");
    host = NULL;
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_UIButtonPressed(const char* name, int32_t event, const char* value)
{
    (void)value;
    if (event != SKYPLUGIN_EVENT_UP)
        return NULL;
    if (strcmp(name, "south") == 0)
        return "{\"command\":\"setRoute\",\"route\":\"EDDF RID DKB EDDM\"}";
    if (strcmp(name, "north") == 0)
        return "{\"command\":\"setRoute\",\"route\":\"EDDM ERNAS DKB CHA EDDF\"}";
    if (strcmp(name, "bad") == 0)
        return "{\"command\":\"setRoute\",\"route\":\"EDDF QQZZX EDDM\"}";
    return NULL;
}
