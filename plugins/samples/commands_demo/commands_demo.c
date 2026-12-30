/*
 * commands_demo - a sample of the plugin commands (plugin API 4, readmeSetupJson.txt "Commands"): a side menu button for
 * each command. Nothing is drawn from the aircraft's frames (ExecuteFrame answers no points).
 *   "Symbols"  draw: three towers (images/tower.svg of the package) with labels near LLHA
 *   "Message"  messageBox Yes / No; the answer comes back as a button event -> a toast
 *   "Dialog"   dialogBox: a radius and a "dashed" choice; leaving the radius box (BLUR) -> a toast; OK -> a draw
 *              command (a circle of that radius around LLHA) + closeDialog; Cancel -> closeDialog
 *   "Pick"     pickOnMap; SkyPlugin_PickOnMap answers a draw command (a mark at the place, its terrain as the label)
 *   "Info"     showInfo LLHA
 *   "Toast"    toast
 *   "Route"    setRoute LLHA GALIM LLBG (the pilot is asked first when there is a route)
 *   "Clear"    draw commands without points: every drawing of the demo removed
 * Commands act on the button's release (SKYPLUGIN_EVENT_UP); its press (DOWN) answers nothing.
 * Plain C for every build (Windows, Android, WebAssembly): no files, no threads.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "skytouch_plugin.h"

#define PI        3.14159265358979323846
#define LLHA_LAT  32.8094
#define LLHA_LNG  35.0431
#define CIRCLE_POINTS 72

static const SkyHost* host = NULL;
static char answer[CIRCLE_POINTS * 48 + 1024];
static double radiusNM = 3;

static void Log(const char* text)
{
    if ((host != NULL) && (host->Log != NULL))
        host->Log(host, SKYPLUGIN_INFO, text);
}

/* the number after "key": in the dialog's values JSON ({"r":"3.5","dashed":"true"}); def when it is not there */
static double JsonNumber(const char* json, const char* key, double def)
{
    char pattern[64];
    const char* p;
    if (json == NULL)
        return def;
    snprintf(pattern, sizeof(pattern), "\"%s\":\"", key);
    p = strstr(json, pattern);
    if (p == NULL)
        return def;
    return atof(p + strlen(pattern));
}

SKYPLUGIN_EXPORT int32_t SKYPLUGIN_CALL SkyPlugin_ApiVersion(void) { return SKYPLUGIN_API_VERSION; }

SKYPLUGIN_EXPORT int32_t SKYPLUGIN_CALL SkyPlugin_Init(const SkyHost* h)
{
    host = h;
    Log("commands_demo: started");
    return 0;
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_GetVersion(void) { return "1.0.0"; }

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_Setup(void)
{
    return "{"
        "\"title\": \"Commands demo\","
        "\"layer\": { \"name\": \"Commands demo\", \"kind\": \"polyline\", \"color\": \"#ff9100\", \"widthPx\": 3, \"show3D\": true },"
        "\"maxRateHz\": 1"
        "}";
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_SetupUI(void)
{
    return "{ \"buttons\": ["
        "{ \"name\": \"symbols\", \"label\": \"Symbols\", \"title\": \"Draw three towers near LLHA\" },"
        "{ \"name\": \"message\", \"label\": \"Message\", \"title\": \"A message box\" },"
        "{ \"name\": \"dialog\",  \"label\": \"Dialog\",  \"title\": \"A dialog box: a circle around LLHA\" },"
        "{ \"name\": \"pick\",    \"label\": \"Pick\",    \"title\": \"Pick a place on the map\" },"
        "{ \"name\": \"info\",    \"label\": \"Info\",    \"title\": \"Show LLHA's information\" },"
        "{ \"name\": \"toast\",   \"label\": \"Toast\",   \"title\": \"A toast\" },"
        "{ \"name\": \"route\",   \"label\": \"Route\",   \"title\": \"Set the route LLHA GALIM LLBG\" },"
        "{ \"name\": \"clear\",   \"label\": \"Clear\",   \"title\": \"Remove the demo's drawings\" }"
        "] }";
}

SKYPLUGIN_EXPORT const SkyPoint* SKYPLUGIN_CALL SkyPlugin_ExecuteFrame(const SkyFrame* frame, int32_t* count)
{
    (void)frame;
    *count = 0;
    return NULL;
}

/* a circle of r NM around LLHA at 2,000 ft as a draw command (the drawing "circle") */
static const char* CircleCommand(double r, int bWithClose)
{
    int i, n;
    double cosLat = cos(LLHA_LAT * PI / 180.0);
    n = snprintf(answer, sizeof(answer), "%s{\"command\":\"draw\",\"drawing\":\"circle\",\"kind\":\"polygon\",\"color\":\"#ff9100\",\"points\":[",
        bWithClose ? "[" : "");
    for (i = 0; i < CIRCLE_POINTS; i++) {
        double a = 2 * PI * i / CIRCLE_POINTS;
        n += snprintf(answer + n, sizeof(answer) - n, "%s[%.6f,%.6f,2000]", (i > 0) ? "," : "",
            LLHA_LAT + r * cos(a) / 60.0, LLHA_LNG + r * sin(a) / (60.0 * cosLat));
    }
    n += snprintf(answer + n, sizeof(answer) - n, "]}");
    if (bWithClose)
        snprintf(answer + n, sizeof(answer) - n, ",{\"command\":\"closeDialog\",\"id\":\"ring\"},"
            "{\"command\":\"toast\",\"type\":\"success\",\"text\":\"A %.1f NM circle around LLHA\",\"ms\":3000}]", r);
    return answer;
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_UIButtonPressed(const char* name, int32_t event, const char* value)
{
    /* a dialog's input left: the radius typed */
    if ((event == SKYPLUGIN_EVENT_BLUR) && (strcmp(name, "r") == 0)) {
        double r = (value != NULL) ? atof(value) : 0;
        if ((r <= 0) || (r > 50))
            return "{\"command\":\"toast\",\"type\":\"warning\",\"text\":\"The radius must be 0.1 .. 50 NM\"}";
        radiusNM = r;
        snprintf(answer, sizeof(answer), "{\"command\":\"toast\",\"text\":\"Radius %.1f NM\",\"ms\":2000}", r);
        return answer;
    }
    if (event == SKYPLUGIN_EVENT_CLOSED) {
        snprintf(answer, sizeof(answer), "{\"command\":\"toast\",\"text\":\"%s closed without an answer\",\"ms\":2000}",
            (strcmp(name, "ring") == 0) ? "The dialog" : "The message box");
        return answer;
    }
    if (event != SKYPLUGIN_EVENT_UP)
        return NULL;

    if (strcmp(name, "symbols") == 0)
        return "{\"command\":\"draw\",\"drawing\":\"towers\",\"kind\":\"symbol\",\"image\":\"tower.svg\",\"sizePx\":32,"
            "\"points\":[[32.83,35.02,600,\"Tower A\"],[32.79,35.07,450,\"Tower B\"],[32.77,35.01,300,\"Tower C\"]]}";
    if (strcmp(name, "message") == 0)
        return "{\"command\":\"messageBox\",\"id\":\"question\",\"caption\":\"Commands demo\","
            "\"text\":\"Is this a message box from a plugin?\\nThe answer comes back as a button event.\",\"buttons\":["
            "{\"name\":\"yes\",\"label\":\"Yes\"},{\"name\":\"no\",\"label\":\"No\"}]}";
    if (strcmp(name, "yes") == 0)
        return "{\"command\":\"toast\",\"type\":\"success\",\"text\":\"You answered Yes\",\"ms\":3000}";
    if (strcmp(name, "no") == 0)
        return "{\"command\":\"toast\",\"type\":\"warning\",\"text\":\"You answered No\",\"ms\":3000}";
    if (strcmp(name, "dialog") == 0) {
        snprintf(answer, sizeof(answer), "{\"command\":\"dialogBox\",\"id\":\"ring\",\"caption\":\"A circle around LLHA\",\"widthPx\":340,"
            "\"html\":\"<p>The circle is drawn at 2,000 ft.</p>"
            "<p><label>Radius (NM) <input name='r' type='number' min='0.1' max='50' step='0.5' value='%.1f' style='width:90px'></label></p>"
            "<p style='display:flex;gap:8px;justify-content:flex-end'><button name='cancel'>Cancel</button><button name='ok'>OK</button></p>\"}",
            radiusNM);
        return answer;
    }
    if (strcmp(name, "ok") == 0) {
        double r = JsonNumber(value, "r", radiusNM);
        if ((r <= 0) || (r > 50))
            return "{\"command\":\"toast\",\"type\":\"warning\",\"text\":\"The radius must be 0.1 .. 50 NM\"}";
        radiusNM = r;
        return CircleCommand(r, 1);
    }
    if (strcmp(name, "cancel") == 0)
        return "{\"command\":\"closeDialog\",\"id\":\"ring\"}";
    if (strcmp(name, "pick") == 0)
        return "{\"command\":\"pickOnMap\",\"name\":\"mark\",\"text\":\"Commands demo: tap a place for a mark\"}";
    if (strcmp(name, "info") == 0)
        return "{\"command\":\"showInfo\",\"name\":\"LLHA\",\"lat\":32.8094,\"lng\":35.0431}";
    if (strcmp(name, "toast") == 0)
        return "{\"command\":\"toast\",\"type\":\"info\",\"text\":\"A toast from the commands demo\",\"ms\":4000}";
    if (strcmp(name, "route") == 0)
        return "{\"command\":\"setRoute\",\"route\":\"LLHA GALIM LLBG\"}";
    if (strcmp(name, "clear") == 0)
        return "["
            "{\"command\":\"draw\",\"drawing\":\"towers\",\"points\":[]},"
            "{\"command\":\"draw\",\"drawing\":\"circle\",\"points\":[]},"
            "{\"command\":\"draw\",\"drawing\":\"mark\",\"points\":[]}]";
    return NULL;
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_PickOnMap(const char* name, double latDeg, double lngDeg, double altFt)
{
    (void)name;
    if (isnan(latDeg))
        return "{\"command\":\"toast\",\"text\":\"The pick was cancelled\",\"ms\":2000}";
    if (isnan(altFt))
        snprintf(answer, sizeof(answer), "{\"command\":\"draw\",\"drawing\":\"mark\",\"kind\":\"points\",\"color\":\"#76ff03\",\"widthPx\":5,"
            "\"points\":[[%.6f,%.6f,null,\"no terrain data\"]]}", latDeg, lngDeg);
    else
        snprintf(answer, sizeof(answer), "{\"command\":\"draw\",\"drawing\":\"mark\",\"kind\":\"points\",\"color\":\"#76ff03\",\"widthPx\":5,"
            "\"points\":[[%.6f,%.6f,%.0f,\"terrain %.0f ft\"]]}", latDeg, lngDeg, altFt, altFt);
    return answer;
}

SKYPLUGIN_EXPORT void SKYPLUGIN_CALL SkyPlugin_Close(void)
{
    Log("commands_demo: closed");
    host = NULL;
}
