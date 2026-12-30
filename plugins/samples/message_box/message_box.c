/*
 * message_box - the "messageBox" command: SkyTouch's own message box, its buttons are the plugin's.
 *   Ask     caption, a two line text and three buttons (a string, and {name, label}); a button comes back as
 *           UIButtonPressed(its name, SKYPLUGIN_EVENT_UP, NULL); the answer is a toast
 *   Notice  no buttons given: SkyTouch shows one OK
 *   Closing a box by its X calls UIButtonPressed(the box's id, SKYPLUGIN_EVENT_CLOSED, NULL).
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
        host->Log(host, SKYPLUGIN_INFO, "message_box: started");
    return 0;
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_GetVersion(void) { return "1.0.0"; }

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_Setup(void)
{
    return "{\"title\": \"Message box command\", \"layer\": {\"name\": \"Message box command\", \"kind\": \"polyline\", \"color\": \"#b388ff\", \"widthPx\": 3, \"show3D\": true}, \"maxRateHz\": 1}";
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_SetupUI(void)
{
    return "{\"buttons\": [{\"name\": \"ask\", \"label\": \"Ask\", \"title\": \"A message box with three buttons\"}, {\"name\": \"info\", \"label\": \"Notice\", \"title\": \"A message box with one OK button\"}]}";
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
        host->Log(host, SKYPLUGIN_INFO, "message_box: closed");
    host = NULL;
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_UIButtonPressed(const char* name, int32_t event, const char* value)
{
    (void)value;
    if (event == SKYPLUGIN_EVENT_CLOSED) {
        snprintf(answer, sizeof(answer), "{\"command\":\"toast\",\"type\":\"warning\",\"text\":\"Box %s closed without an answer\"}", name);
        return answer;
    }
    if (event != SKYPLUGIN_EVENT_UP)
        return NULL;
    if (strcmp(name, "ask") == 0)
        return "{\"command\":\"messageBox\",\"id\":\"divert\",\"caption\":\"Weather ahead\","
               "\"text\":\"Thunderstorms reported on the route.\\nDivert to the alternate?\","
               "\"buttons\":[\"Divert\",{\"name\":\"continue\",\"label\":\"Continue\"},{\"name\":\"later\",\"label\":\"Ask again later\"}]}";
    if (strcmp(name, "info") == 0)
        return "{\"command\":\"messageBox\",\"id\":\"notice\",\"caption\":\"Notice\",\"text\":\"A box with one OK button.\"}";
    if (strcmp(name, "Divert") == 0)
        return "{\"command\":\"toast\",\"type\":\"success\",\"text\":\"Answer: Divert\"}";
    if (strcmp(name, "continue") == 0)
        return "{\"command\":\"toast\",\"type\":\"info\",\"text\":\"Answer: Continue\"}";
    if (strcmp(name, "later") == 0)
        return "{\"command\":\"toast\",\"type\":\"info\",\"text\":\"Answer: later\"}";
    if (strcmp(name, "OK") == 0)
        return "{\"command\":\"toast\",\"type\":\"info\",\"text\":\"Answer: OK\"}";
    return NULL;
}
