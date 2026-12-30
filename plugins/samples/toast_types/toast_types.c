/*
 * toast_types - the "toast" command: type info, warning, error or success, shown for ms 1000 .. 30000 (default 4000). SkyTouch shows
 *   at most 3 in 3 s of a plugin.
 *   Hold  answers BOTH button events: SKYPLUGIN_EVENT_DOWN when pressed, SKYPLUGIN_EVENT_UP when released.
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
        host->Log(host, SKYPLUGIN_INFO, "toast_types: started");
    return 0;
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_GetVersion(void) { return "1.0.0"; }

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_Setup(void)
{
    return "{\"title\": \"Toast command\", \"layer\": {\"name\": \"Toast command\", \"kind\": \"polyline\", \"color\": \"#ffd740\", \"widthPx\": 3, \"show3D\": true}, \"maxRateHz\": 1}";
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_SetupUI(void)
{
    return "{\"buttons\": [{\"name\": \"info\", \"label\": \"Info\", \"title\": \"An information toast\"}, {\"name\": \"warning\", \"label\": \"Warning\", \"title\": \"A warning toast\"}, {\"name\": \"error\", \"label\": \"Error\", \"title\": \"An error toast\"}, {\"name\": \"success\", \"label\": \"Success\", \"title\": \"A success toast\"}, {\"name\": \"hold\", \"label\": \"Hold\", \"title\": \"A toast on the press (DOWN) and one on the release (UP)\"}]}";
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
        host->Log(host, SKYPLUGIN_INFO, "toast_types: closed");
    host = NULL;
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_UIButtonPressed(const char* name, int32_t event, const char* value)
{
    (void)value;
    if (strcmp(name, "hold") == 0) {
        if (event == SKYPLUGIN_EVENT_DOWN)
            return "{\"command\":\"toast\",\"type\":\"info\",\"text\":\"Hold: pressed (DOWN)\",\"ms\":2000}";
        if (event == SKYPLUGIN_EVENT_UP)
            return "{\"command\":\"toast\",\"type\":\"success\",\"text\":\"Hold: released (UP)\",\"ms\":2000}";
        return NULL;
    }
    if (event != SKYPLUGIN_EVENT_UP)
        return NULL;
    if (strcmp(name, "info") == 0)
        return "{\"command\":\"toast\",\"type\":\"info\",\"text\":\"An information toast, 4 s\"}";
    if (strcmp(name, "warning") == 0)
        return "{\"command\":\"toast\",\"type\":\"warning\",\"text\":\"A warning toast, 6 s\",\"ms\":6000}";
    if (strcmp(name, "error") == 0)
        return "{\"command\":\"toast\",\"type\":\"error\",\"text\":\"An error toast, 8 s\",\"ms\":8000}";
    if (strcmp(name, "success") == 0)
        return "{\"command\":\"toast\",\"type\":\"success\",\"text\":\"A success toast, 3 s\",\"ms\":3000}";
    return NULL;
}
