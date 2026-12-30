/*
 * show_info - the "showInfo" command: the information page of a waypoint, airport or navaid by its name. With lat / lng the one
 *   of that name nearest to them; without, the one nearest the map's centre. A name not found: SkyTouch shows a toast.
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
        host->Log(host, SKYPLUGIN_INFO, "show_info: started");
    return 0;
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_GetVersion(void) { return "1.0.0"; }

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_Setup(void)
{
    return "{\"title\": \"Show info command\", \"layer\": {\"name\": \"Show info command\", \"kind\": \"polyline\", \"color\": \"#18ffff\", \"widthPx\": 3, \"show3D\": true}, \"maxRateHz\": 1}";
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_SetupUI(void)
{
    return "{\"buttons\": [{\"name\": \"eddf\", \"label\": \"EDDF\", \"title\": \"Frankfurt airport\"}, {\"name\": \"ffm\", \"label\": \"FFM\", \"title\": \"A navaid (Frankfurt VOR)\"}, {\"name\": \"aneki\", \"label\": \"ANEKI\", \"title\": \"A waypoint\"}, {\"name\": \"eddm\", \"label\": \"EDDM\", \"title\": \"Munich airport, farther away\"}, {\"name\": \"none\", \"label\": \"Unknown\", \"title\": \"A name that is not in the database\"}]}";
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
        host->Log(host, SKYPLUGIN_INFO, "show_info: closed");
    host = NULL;
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_UIButtonPressed(const char* name, int32_t event, const char* value)
{
    (void)value;
    if (event != SKYPLUGIN_EVENT_UP)
        return NULL;
    if (strcmp(name, "eddf") == 0)
        return "{\"command\":\"showInfo\",\"name\":\"EDDF\",\"lat\":50.0333,\"lng\":8.5706}";
    if (strcmp(name, "ffm") == 0)
        return "{\"command\":\"showInfo\",\"name\":\"FFM\",\"lat\":50.05,\"lng\":8.64}";
    if (strcmp(name, "aneki") == 0)
        return "{\"command\":\"showInfo\",\"name\":\"ANEKI\"}";
    if (strcmp(name, "eddm") == 0)
        return "{\"command\":\"showInfo\",\"name\":\"EDDM\",\"lat\":48.354,\"lng\":11.786}";
    if (strcmp(name, "none") == 0)
        return "{\"command\":\"showInfo\",\"name\":\"ZZQQX\"}";
    return NULL;
}
