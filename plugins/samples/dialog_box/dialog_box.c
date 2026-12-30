/*
 * dialog_box - the "dialogBox" and "closeDialog" commands: a dialog with the plugin's own HTML.
 *   Dialog  a dialog with a text box (the circle: around Frankfurt, EDDF), a number box, a select and a checkbox
 *           leaving the number box  -> UIButtonPressed("r", SKYPLUGIN_EVENT_BLUR, its text): a toast
 *           the select / checkbox   -> BLUR when they change
 *           OK      -> UIButtonPressed("ok", SKYPLUGIN_EVENT_UP, the JSON of every named input): the circle drawn, the
 *                      dialog closed (closeDialog), a toast - three commands in one array
 *           Cancel  -> closeDialog;   its X -> UIButtonPressed("ring", SKYPLUGIN_EVENT_CLOSED, NULL)
 *   Clear   the circle removed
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
        host->Log(host, SKYPLUGIN_INFO, "dialog_box: started");
    return 0;
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_GetVersion(void) { return "1.0.0"; }

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_Setup(void)
{
    return "{\"title\": \"Dialog box command\", \"layer\": {\"name\": \"Dialog box command\", \"kind\": \"polyline\", \"color\": \"#ff9100\", \"widthPx\": 3, \"show3D\": true}, \"maxRateHz\": 1}";
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_SetupUI(void)
{
    return "{\"buttons\": [{\"name\": \"open\", \"label\": \"Dialog\", \"title\": \"A dialog that draws a circle around EDDF\"}, {\"name\": \"clear\", \"label\": \"Clear\", \"title\": \"Remove the circle\"}]}";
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
        host->Log(host, SKYPLUGIN_INFO, "dialog_box: closed");
    host = NULL;
}

#define PI 3.14159265358979323846
static double radiusNM = 3;
static char color[16] = "#ff9100";
static int dashed = 0;

/* the text after "key":" in the dialog's values JSON ({"r":"3.5","color":"#ff9100","dashed":"true"}) */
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
    while ((*p != 0) && (*p != '"') && (i < size - 1))
        out[i++] = *p++;
    out[i] = 0;
    return out;
}

/* a circle around EDDF at 3,000 ft (dashed: every other piece left out = line breaks) */
static int Circle(int n)
{
    int i;
    double cosLat = cos(50.0333 * PI / 180.0);
    n += snprintf(answer + n, sizeof(answer) - n, "{\"command\":\"draw\",\"drawing\":\"circle\",\"kind\":\"polyline\",\"color\":\"%s\",\"points\":[", color);
    for (i = 0; i <= 72; i++) {
        double a = 2 * PI * i / 72;
        if (dashed && (i % 4 == 2) && (i > 0))
            n += snprintf(answer + n, sizeof(answer) - n, ",null");
        n += snprintf(answer + n, sizeof(answer) - n, "%s[%.6f,%.6f,3000]", (i > 0) ? "," : "",
            50.0333 + radiusNM * cos(a) / 60.0, 8.5706 + radiusNM * sin(a) / (60.0 * cosLat));
    }
    return n + snprintf(answer + n, sizeof(answer) - n, "]}");
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_UIButtonPressed(const char* name, int32_t event, const char* value)
{
    char text[64];
    int n;
    if (event == SKYPLUGIN_EVENT_CLOSED)
        return "{\"command\":\"toast\",\"type\":\"warning\",\"text\":\"The dialog was closed: nothing drawn\"}";
    if (event == SKYPLUGIN_EVENT_BLUR) {
        if (strcmp(name, "r") == 0) {
            double r = (value != NULL) ? atof(value) : 0;
            if ((r < 0.1) || (r > 50))
                return "{\"command\":\"toast\",\"type\":\"warning\",\"text\":\"The radius must be 0.1 .. 50 NM\"}";
            snprintf(answer, sizeof(answer), "{\"command\":\"toast\",\"text\":\"Radius %.1f NM\",\"ms\":2000}", r);
            return answer;
        }
        if (strcmp(name, "dashed") == 0) {
            snprintf(answer, sizeof(answer), "{\"command\":\"toast\",\"text\":\"Dashed: %s\",\"ms\":2000}", value ? value : "");
            return answer;
        }
        return NULL;
    }
    if (event != SKYPLUGIN_EVENT_UP)
        return NULL;
    if (strcmp(name, "open") == 0) {
        snprintf(answer, sizeof(answer), "{\"command\":\"dialogBox\",\"id\":\"ring\",\"caption\":\"A circle around EDDF\",\"widthPx\":360,"
            "\"html\":\"<p>Draws a circle at 3,000 ft around Frankfurt airport.</p>"
            "<p><label>Name <input name='label' type='text' value='Ring' style='width:140px'></label></p>"
            "<p><label>Radius (NM) <input name='r' type='number' min='0.1' max='50' step='0.5' value='%.1f' style='width:90px'></label></p>"
            "<p><label>Color <select name='color'><option value='#ff9100'>Orange</option><option value='#00e5ff'>Cyan</option>"
            "<option value='#ff1744'>Red</option></select></label></p>"
            "<p><label><input name='dashed' type='checkbox'%s> Dashed</label></p>"
            "<p style='display:flex;gap:8px;justify-content:flex-end'><button name='cancel'>Cancel</button><button name='ok'>OK</button></p>\"}",
            radiusNM, dashed ? " checked" : "");
        return answer;
    }
    if (strcmp(name, "ok") == 0) {
        double r = JsonText(value, "r", text, sizeof(text)) ? atof(text) : radiusNM;
        if ((r < 0.1) || (r > 50))
            return "{\"command\":\"toast\",\"type\":\"warning\",\"text\":\"The radius must be 0.1 .. 50 NM\"}";
        radiusNM = r;
        if (JsonText(value, "color", text, sizeof(text)) && (text[0] == '#') && (strlen(text) == 7))
            strcpy(color, text);
        dashed = JsonText(value, "dashed", text, sizeof(text)) && (strcmp(text, "true") == 0);
        n = snprintf(answer, sizeof(answer), "[");
        n = Circle(n);
        JsonText(value, "label", text, sizeof(text));
        snprintf(answer + n, sizeof(answer) - n, ",{\"command\":\"closeDialog\",\"id\":\"ring\"},"
            "{\"command\":\"toast\",\"type\":\"success\",\"text\":\"%.1f NM circle drawn (%s)\",\"ms\":3000}]", r, text);
        return answer;
    }
    if (strcmp(name, "cancel") == 0)
        return "{\"command\":\"closeDialog\",\"id\":\"ring\"}";
    if (strcmp(name, "clear") == 0)
        return "{\"command\":\"draw\",\"drawing\":\"circle\",\"points\":[]}";
    return NULL;
}
