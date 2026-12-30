/*
 * add_data - the commands that ADD TO SKYTOUCH'S DATA (plugin API 4): what a plugin adds becomes SkyTouch's own objects -
 *   areas in the airspace layers, the profile, the airspace alerts and the flight plan check; NOTAMs in the NOTAM lists and
 *   layer; obstacles, airports and waypoints on the map, in search, in the information view and in routes; holdings drawn
 *   as the holding advisor's. They stay while the plugin runs (turned off: they go) or until it removes them by name.
 * Its side menu buttons, around Frankfurt (EDDF):
 *   Add data (a GROUP: it opens its buttons beside the menu)
 *     Areas    addArea: a restricted area, a danger area up to FL100, a class D CTR around the airfield of "Points"
 *     NOTAM    addArea "notam": a temporary restricted area NOTAM in Frankfurt, 2 NM (Q-code QRTCA = red, location EDDF, its dates)
 *     Points   addPoint: an obstacle (400 ft crane), an airport XPLG with a runway and a frequency, an IFR and a VFR waypoint
 *     Holding  addHolding: at the IFR waypoint, inbound 250 deg, right turns, 5,000 ft, 160 kt, 1 minute legs
 *   Remove area   remove: the restricted area only (by its name)
 *   Remove all    removeAll: everything this plugin added
 * Each answer ends with a toast. Plain C for every build (Windows, Android, WebAssembly). Commands: readmeSetupJson.txt.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "skytouch_plugin.h"

#define PI 3.14159265358979323846
/* add_data_wasm compiles this file with ADD_DATA_SUFFIX " (wasm)": its own id, the same items under its own names */
#ifndef ADD_DATA_SUFFIX
#define ADD_DATA_SUFFIX ""
#endif

static const SkyHost* host = NULL;
static char answer[16384];

SKYPLUGIN_EXPORT int32_t SKYPLUGIN_CALL SkyPlugin_ApiVersion(void) { return SKYPLUGIN_API_VERSION; }

SKYPLUGIN_EXPORT int32_t SKYPLUGIN_CALL SkyPlugin_Init(const SkyHost* h)
{
    host = h;
    if (host->Log != NULL)
        host->Log(host, SKYPLUGIN_INFO, "add_data: started");
    return 0;
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_GetVersion(void) { return "1.0.0"; }

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_Setup(void)
{
    return "{\"title\": \"Add data commands" ADD_DATA_SUFFIX "\", \"layer\": {\"name\": \"Add data commands" ADD_DATA_SUFFIX "\", \"kind\": \"polyline\", \"color\": \"#00bcd4\", \"widthPx\": 2}, \"maxRateHz\": 1}";
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_SetupUI(void)
{
    return
        "{\"buttons\": ["
          "{\"name\": \"add\", \"label\": \"Add data" ADD_DATA_SUFFIX "\", \"title\": \"Add areas, a NOTAM, points or a holding around Frankfurt\", \"buttons\": ["
            "{\"name\": \"areas\", \"label\": \"Areas\", \"title\": \"A restricted area, a danger area and a class D CTR\"},"
            "{\"name\": \"notam\", \"label\": \"NOTAM\", \"title\": \"A temporary restricted area NOTAM in Frankfurt\"},"
            "{\"name\": \"points\", \"label\": \"Points\", \"title\": \"An obstacle, an airport and two waypoints\"},"
            "{\"name\": \"holding\", \"label\": \"Holding\", \"title\": \"A holding at the IFR waypoint PLGA\"}"
          "]},"
          "{\"name\": \"removeArea\", \"label\": \"Remove area" ADD_DATA_SUFFIX "\", \"title\": \"Remove the restricted area (by its name)\"},"
          "{\"name\": \"removeAll\", \"label\": \"Remove all" ADD_DATA_SUFFIX "\", \"title\": \"Remove everything this plugin added\"}"
        "]}";
}

/* nothing is drawn from the aircraft's positions */
SKYPLUGIN_EXPORT const SkyPoint* SKYPLUGIN_CALL SkyPlugin_ExecuteFrame(const SkyFrame* frame, int32_t* count)
{
    (void)frame;
    *count = 0;
    return NULL;
}

SKYPLUGIN_EXPORT void SKYPLUGIN_CALL SkyPlugin_Close(void)
{
    if ((host != NULL) && (host->Log != NULL))
        host->Log(host, SKYPLUGIN_INFO, "add_data: closed");
    host = NULL;
}

/* a circle of radiusNM around lat / lng as "[[lat,lng],...]" (n points) appended at answer + at */
static int Circle(int at, double lat, double lng, double radiusNM, int n)
{
    int i;
    at += snprintf(answer + at, sizeof(answer) - at, "[");
    for (i = 0; i < n; i++)
    {
        double a = 2 * PI * i / n;
        at += snprintf(answer + at, sizeof(answer) - at, "%s[%.5f,%.5f]", (i > 0) ? "," : "",
            lat + radiusNM * cos(a) / 60.0, lng + radiusNM * sin(a) / (60.0 * cos(lat * PI / 180)));
    }
    return at + snprintf(answer + at, sizeof(answer) - at, "]");
}

static const char* Areas(void)
{
    int n = snprintf(answer, sizeof(answer), "["
        "{\"command\": \"addArea\", \"name\": \"restricted\", \"kind\": \"restricted\", \"title\": \"ED-R PLG1 Plugin test\","
        " \"points\": [[49.99,8.46],[49.99,8.54],[49.95,8.54],[49.95,8.46]],"
        " \"minAltFt\": 0, \"maxAltFt\": 4500, \"maxRef\": \"MSL\","
        " \"from\": \"2026-12-01T06:00:00Z\", \"to\": \"2027-12-31T18:00:00Z\","
        " \"text\": \"Test firing area of the add_data sample. Active daily 0600-1800Z.\"},"
        "{\"command\": \"addArea\", \"name\": \"danger\", \"kind\": \"danger\", \"title\": \"ED-D PLG2 Plugin test\", \"points\": ");
    n = Circle(n, 50.20, 8.40, 4, 24);
    n += snprintf(answer + n, sizeof(answer) - n, ","
        " \"minAltFt\": 2000, \"maxAltFt\": 10000, \"maxRef\": \"STD\", \"text\": \"Parachute dropping zone (sample).\"},"
        "{\"command\": \"addArea\", \"name\": \"ctr\", \"kind\": \"ctr\", \"class\": \"D\", \"title\": \"XPLG CTR\", \"points\": ");
    n = Circle(n, 49.90, 8.75, 3, 24);
    n += snprintf(answer + n, sizeof(answer) - n, ","
        " \"minAltFt\": 0, \"maxAltFt\": 2500, \"text\": \"Control zone of the sample airfield XPLG (add Points).\"},"
        "{\"command\": \"toast\", \"text\": \"Added ED-R PLG1, ED-D PLG2 and the XPLG CTR\", \"type\": \"success\"}]");
    return answer;
}

static const char* Notam(void)
{
    int n = snprintf(answer, sizeof(answer), "["
        "{\"command\": \"addArea\", \"name\": \"restrictedNotam\", \"kind\": \"notam\", \"title\": \"Temporary restricted area Frankfurt city\","
        " \"number\": \"P0001/26\", \"location\": \"EDDF\", \"qcode\": \"QRTCA\", \"points\": ");
    n = Circle(n, 50.112, 8.682, 2, 32);
    snprintf(answer + n, sizeof(answer) - n, ","
        " \"minAltFt\": 0, \"maxAltFt\": 3000, \"from\": \"2026-12-01T00:00:00Z\", \"to\": \"2027-12-31T23:59:00Z\","
        " \"text\": \"TEMPORARY RESTRICTED AREA 2NM AROUND PSN 500643N0084055E SFC-3000FT AMSL. FLIGHTS PROHIBITED EXC POLICE AND RESCUE.\"},"
        "{\"command\": \"toast\", \"text\": \"Added the restricted area NOTAM P0001/26 (EDDF)\", \"type\": \"success\"}]");
    return answer;
}

static const char* Points(void)
{
    return "["
        "{\"command\": \"addPoint\", \"name\": \"crane\", \"kind\": \"obstacle\", \"lat\": 50.112, \"lng\": 8.682, \"type\": \"CRANE\","
        " \"title\": \"Crane Frankfurt city\", \"heightFt\": 400, \"groundFt\": 330, \"lighted\": true, \"text\": \"Tower crane (sample).\"},"
        "{\"command\": \"addPoint\", \"name\": \"airfield\", \"kind\": \"airport\", \"lat\": 49.90, \"lng\": 8.75, \"ident\": \"XPLG\","
        " \"title\": \"Plugin airfield\", \"elevationFt\": 420, \"text\": \"PPR. Daylight only (sample).\","
        " \"runways\": [{\"designator\": \"07\", \"lengthFt\": 2600, \"widthFt\": 60, \"headingDeg\": 70, \"surface\": \"ASPH\"}],"
        " \"frequencies\": [{\"name\": \"XPLG Info\", \"mhz\": 122.805}]},"
        "{\"command\": \"addPoint\", \"name\": \"ifrPoint\", \"kind\": \"waypoint\", \"lat\": 50.05, \"lng\": 8.85, \"ident\": \"PLGA\","
        " \"title\": \"Plugin IFR point\"},"
        "{\"command\": \"addPoint\", \"name\": \"vfrPoint\", \"kind\": \"waypoint\", \"lat\": 49.93, \"lng\": 8.62, \"ident\": \"PLGV\","
        " \"title\": \"Plugin VFR point\", \"vfr\": true, \"compulsory\": true},"
        "{\"command\": \"toast\", \"text\": \"Added a crane, the airport XPLG and the waypoints PLGA (IFR) and PLGV (VFR)\", \"type\": \"success\"}]";
}

static const char* Holding(void)
{
    return "["
        "{\"command\": \"addHolding\", \"name\": \"hold\", \"lat\": 50.05, \"lng\": 8.85, \"fix\": \"PLGA\","
        " \"inboundCourse\": 250, \"turn\": \"R\", \"altFt\": 5000, \"speedK\": 160, \"legMin\": 1},"
        "{\"command\": \"toast\", \"text\": \"Added a holding at PLGA: inbound 250, right turns, 5,000 ft\", \"type\": \"success\"}]";
}

/* plugin API 4: a button's release (UP) answers the commands */
SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_UIButtonPressed(const char* name, int32_t event, const char* value)
{
    (void)value;
    if (event != SKYPLUGIN_EVENT_UP)
        return NULL;
    if (strcmp(name, "areas") == 0)
        return Areas();
    if (strcmp(name, "notam") == 0)
        return Notam();
    if (strcmp(name, "points") == 0)
        return Points();
    if (strcmp(name, "holding") == 0)
        return Holding();
    if (strcmp(name, "removeArea") == 0)
        return "[{\"command\": \"remove\", \"name\": \"restricted\"},"
               " {\"command\": \"toast\", \"text\": \"Removed ED-R PLG1\", \"type\": \"info\"}]";
    if (strcmp(name, "removeAll") == 0)
        return "[{\"command\": \"removeAll\"}, {\"command\": \"toast\", \"text\": \"Removed everything the sample added\", \"type\": \"info\"}]";
    return NULL;
}
