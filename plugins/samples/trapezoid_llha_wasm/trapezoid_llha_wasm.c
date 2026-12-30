/*
 * trapezoid_llha_wasm - a Skytouch sample plugin, built ONLY as WebAssembly (build-wasm.cmd; its package holds no native
 * library, so it runs the same on Windows, Android and iOS, in a Web Worker of the app's web view).
 *
 * It does what trapezoid_llha does, under its own id (com.skytouch.sample.trapezoid.wasm) and in green, so the two can
 * run side by side and be told apart:
 *   ExecuteFrame returns a trapezoid in a FIXED place around LLHA (Haifa): 6 NM wide at its south side, 3 NM at its north
 *   side, 4 NM from south to north, centred on the airport reference point, at 1,500 ft MSL; in the 3D view it hangs over
 *   the ground on a see-through curtain (layer.curtain3D) and is on there by default (layer.show3D).
 *   SetupUI adds two buttons and a GROUP of buttons to the map's side menu:
 *     "Circle" - UIButtonPressed answers a draw command: a 3 NM circle around LLHA, at the airport's elevation;
 *     "Clear"  - UIButtonPressed answers a draw command without points: the circle is removed;
 *     "Size"   - a group: one side menu button that opens "1 NM", "3 NM", "5 NM" beside the menu; each draws the
 *                circle with that radius (the group's own button gives the plugin nothing).
 *
 * The source is plain C against skytouch_plugin.h, as a native plugin: src/skytouch_wasm.c (compiled in by build-wasm.cmd)
 * joins it to the app's WebAssembly host. What differs in a WebAssembly plugin:
 *   - the SkyPoint arrays are in the module's memory; the app copies them at once (keep them valid until the next call);
 *   - no files, network or threads (WASI gives none here): everything the plugin needs comes from SkyHost and SkyFrame;
 *   - a call that runs over 5 s stops the module (the app ends its Web Worker).
 */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "skytouch_plugin.h"

#define PI        3.14159265358979323846
#define LLHA_LAT  32.8094
#define LLHA_LNG  35.0431
#define LLHA_FT   28.0                  /* the airport's elevation, feet: the circle */
#define TRAPEZOID_FT 1500.0             /* the trapezoid's altitude, feet MSL */
#define CIRCLE_POINTS 72

static const SkyHost* host = NULL;
static SkyPoint trapezoid[5];
static SkyPoint circle[CIRCLE_POINTS + 1];

/* NM north / east of LLHA -> degrees (flat: fine for a few NM), at altFt */
static void Offset(double northNM, double eastNM, double altFt, SkyPoint* p)
{
    p->latDeg = LLHA_LAT + northNM / 60.0;
    p->lngDeg = LLHA_LNG + eastNM / (60.0 * cos(LLHA_LAT * PI / 180.0));
    p->altFt = altFt;
}

SKYPLUGIN_EXPORT int32_t SKYPLUGIN_CALL SkyPlugin_ApiVersion(void) { return SKYPLUGIN_API_VERSION; }

SKYPLUGIN_EXPORT int32_t SKYPLUGIN_CALL SkyPlugin_Init(const SkyHost* h)
{
    host = h;
    Offset(-2, -3, TRAPEZOID_FT, &trapezoid[0]);      /* south-west */
    Offset(-2, 3, TRAPEZOID_FT, &trapezoid[1]);       /* south-east */
    Offset(2, 1.5, TRAPEZOID_FT, &trapezoid[2]);      /* north-east */
    Offset(2, -1.5, TRAPEZOID_FT, &trapezoid[3]);     /* north-west */
    trapezoid[4] = trapezoid[0];        /* closed (the layer is a polygon too) */
    if (host->Log != NULL)
        host->Log(host, SKYPLUGIN_INFO, "trapezoid_llha_wasm: started (WebAssembly)");
    return 0;
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_GetVersion(void) { return "1.0.0"; }

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_Setup(void)
{
    return
        "{"
        "\"title\": \"Trapezoid at LLHA (WebAssembly)\","
        "\"layer\": { \"name\": \"Trapezoid at LLHA (WebAssembly)\", \"kind\": \"polygon\", \"color\": \"#69f0ae\","
        " \"widthPx\": 3, \"show3D\": true, \"curtain3D\": true },"
        "\"maxRateHz\": 1"
        "}";
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_SetupUI(void)
{
    return
        "{"
        "\"buttons\": ["
          "{ \"name\": \"circle\", \"label\": \"Circle (wasm)\", \"title\": \"A 3 NM circle around LLHA\" },"
          "{ \"name\": \"clear\", \"label\": \"Clear (wasm)\", \"title\": \"Remove the circle\" },"
          "{ \"name\": \"size\", \"label\": \"Size (wasm)\", \"title\": \"A circle of another size\", \"buttons\": ["
            "{ \"name\": \"circle.1\", \"label\": \"1 NM\", \"title\": \"A 1 NM circle around LLHA\" },"
            "{ \"name\": \"circle.3\", \"label\": \"3 NM\", \"title\": \"A 3 NM circle around LLHA\" },"
            "{ \"name\": \"circle.5\", \"label\": \"5 NM\", \"title\": \"A 5 NM circle around LLHA\" }"
          "] }"
        "]"
        "}";
}

SKYPLUGIN_EXPORT const SkyPoint* SKYPLUGIN_CALL SkyPlugin_ExecuteFrame(const SkyFrame* frame, int32_t* count)
{
    (void)frame;                        /* a fixed place: the aircraft does not matter */
    *count = 5;
    return trapezoid;
}

/* the circle as a "draw" command (readmeSetupJson.txt "Commands"): the drawing "circle", the layer's style */
static char command[(CIRCLE_POINTS + 1) * 48 + 128];

/* plugin API 4: a button's release (UP) answers a command; its press (DOWN) nothing */
SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_UIButtonPressed(const char* name, int32_t event, const char* value)
{
    int i, n;
    (void)value;
    if (event != SKYPLUGIN_EVENT_UP)
        return NULL;
    double radiusNM = 0;
    if ((strcmp(name, "circle") == 0) || (strcmp(name, "circle.3") == 0))
        radiusNM = 3;
    else if (strcmp(name, "circle.1") == 0)
        radiusNM = 1;
    else if (strcmp(name, "circle.5") == 0)
        radiusNM = 5;
    if (radiusNM > 0) {
        for (i = 0; i <= CIRCLE_POINTS; i++) {
            double a = 2 * PI * i / CIRCLE_POINTS;
            Offset(radiusNM * cos(a), radiusNM * sin(a), LLHA_FT, &circle[i]);
        }
        n = snprintf(command, sizeof(command), "{\"command\":\"draw\",\"drawing\":\"circle\",\"points\":[");
        for (i = 0; i <= CIRCLE_POINTS; i++)
            n += snprintf(command + n, sizeof(command) - n, "%s[%.6f,%.6f,%.0f]", (i > 0) ? "," : "",
                circle[i].latDeg, circle[i].lngDeg, circle[i].altFt);
        snprintf(command + n, sizeof(command) - n, "]}");
        return command;
    }
    if (strcmp(name, "clear") == 0)
        return "{\"command\":\"draw\",\"drawing\":\"circle\",\"points\":[]}";
    return NULL;
}

SKYPLUGIN_EXPORT void SKYPLUGIN_CALL SkyPlugin_Close(void)
{
    if ((host != NULL) && (host->Log != NULL))
        host->Log(host, SKYPLUGIN_INFO, "trapezoid_llha_wasm: closed");
    host = NULL;
}
