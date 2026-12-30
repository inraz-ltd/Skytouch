/*
 * sample_ahead - a Skytouch sample plugin.
 *
 * Draws a line from the aircraft to "Range" NM ahead on its heading, and a ring of "Ring radius" NM around it.
 * Without a heading (no attitude source: yawDeg is NaN) the line follows the GPS course, else the track made by the
 * last positions.
 * Settings: rangeNM (number), ring (bool), ringNM (number).
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "skytouch_plugin.h"

#define PI           3.14159265358979323846
#define EARTH_NM     3440.065                       /* mean earth radius in NM */
#define RING_POINTS  72
#define LINE_STEPS   20                             /* the line follows the great circle */

static const SkyHost* host = NULL;
static double rangeNM = 5;
static int    bRing = 1;
static double ringNM = 1;

static SkyPoint points[LINE_STEPS + 1 + 1 + RING_POINTS + 1];
static char status[128];
static long frames = 0;
static double lastLat = NAN, lastLng = NAN, trackDeg = NAN;

static void ReadSetting(const char* key, const char* value)
{
    if ((key == NULL) || (value == NULL))
        return;
    if (strcmp(key, "rangeNM") == 0) {
        double v = atof(value);
        if ((v > 0) && (v <= 100))
            rangeNM = v;
    }
    else if (strcmp(key, "ringNM") == 0) {
        double v = atof(value);
        if ((v > 0) && (v <= 50))
            ringNM = v;
    }
    else if (strcmp(key, "ring") == 0)
        bRing = (strcmp(value, "true") == 0) || (strcmp(value, "1") == 0);
}

/* the point at distNM on bearingDeg from (lat, lng), great circle */
static void Destination(double lat, double lng, double bearingDeg, double distNM, double* outLat, double* outLng)
{
    double d = distNM / EARTH_NM, b = bearingDeg * PI / 180, la = lat * PI / 180, lo = lng * PI / 180;
    double la2 = asin(sin(la) * cos(d) + cos(la) * sin(d) * cos(b));
    double lo2 = lo + atan2(sin(b) * sin(d) * cos(la), cos(d) - sin(la) * sin(la2));
    *outLat = la2 * 180 / PI;
    *outLng = fmod(lo2 * 180 / PI + 540, 360) - 180;
}

static double BearingDeg(double lat1, double lng1, double lat2, double lng2)
{
    double la1 = lat1 * PI / 180, la2 = lat2 * PI / 180, dlo = (lng2 - lng1) * PI / 180;
    double b = atan2(sin(dlo) * cos(la2), cos(la1) * sin(la2) - sin(la1) * cos(la2) * cos(dlo));
    return fmod(b * 180 / PI + 360, 360);
}

static double DistanceNM(double lat1, double lng1, double lat2, double lng2)
{
    double la1 = lat1 * PI / 180, la2 = lat2 * PI / 180, dla = la2 - la1, dlo = (lng2 - lng1) * PI / 180;
    double a = sin(dla / 2) * sin(dla / 2) + cos(la1) * cos(la2) * sin(dlo / 2) * sin(dlo / 2);
    return 2 * EARTH_NM * asin(sqrt(a));
}

SKYPLUGIN_EXPORT int32_t SKYPLUGIN_CALL SkyPlugin_ApiVersion(void) { return SKYPLUGIN_API_VERSION; }

SKYPLUGIN_EXPORT int32_t SKYPLUGIN_CALL SkyPlugin_Init(const SkyHost* h)
{
    host = h;
    if (host->GetSetting != NULL) {
        ReadSetting("rangeNM", host->GetSetting(host, "rangeNM"));
        ReadSetting("ring", host->GetSetting(host, "ring"));
        ReadSetting("ringNM", host->GetSetting(host, "ringNM"));
    }
    if (host->Log != NULL)
        host->Log(host, SKYPLUGIN_INFO, "sample_ahead: started");
    return 0;
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_GetVersion(void) { return "1.0.0"; }

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_Setup(void)
{
    return
        "{"
        "\"title\": \"Line ahead\","
        "\"layer\": { \"name\": \"Line ahead\", \"kind\": \"polyline\", \"color\": \"#00e5ff\", \"widthPx\": 3 },"
        "\"maxRateHz\": 10,"
        "\"settings\": ["
          "{ \"key\": \"rangeNM\", \"label\": \"Line length\", \"type\": \"number\", \"min\": 1, \"max\": 50, \"step\": 1, \"unit\": \"NM\", \"default\": 5 },"
          "{ \"key\": \"ring\", \"label\": \"Ring around the aircraft\", \"type\": \"bool\", \"default\": true },"
          "{ \"key\": \"ringNM\", \"label\": \"Ring radius\", \"type\": \"number\", \"min\": 0.5, \"max\": 10, \"step\": 0.5, \"unit\": \"NM\", \"default\": 1,"
            " \"help\": \"The ring around the aircraft.\" }"
        "]"
        "}";
}

SKYPLUGIN_EXPORT const SkyPoint* SKYPLUGIN_CALL SkyPlugin_ExecuteFrame(const SkyFrame* f, int32_t* count)
{
    int n = 0, i;
    double lat = f->latDeg, lng = f->lngDeg;
    double heading = f->yawDeg;
    double drawAlt = f->altFt;                                     /* SkyPoint altitudes are feet too (NaN = not known) */
    frames++;

    /* no heading (no attitude source): the GPS course, else the track of the last positions (moved at least 0.01 NM) */
    if (!isnan(lastLat) && (DistanceNM(lastLat, lastLng, lat, lng) > 0.01)) {
        trackDeg = BearingDeg(lastLat, lastLng, lat, lng);
        lastLat = lat; lastLng = lng;
    }
    else if (isnan(lastLat)) {
        lastLat = lat; lastLng = lng;
    }
    if (isnan(heading))
        heading = f->courseDeg;
    if (isnan(heading))
        heading = trackDeg;

    if (!isnan(heading)) {
        for (i = 0; i <= LINE_STEPS; i++) {
            Destination(lat, lng, heading, rangeNM * i / LINE_STEPS, &points[n].latDeg, &points[n].lngDeg);
            points[n++].altFt = drawAlt;
        }
    }
    if (bRing) {
        if (n > 0) {
            points[n].latDeg = NAN; points[n].lngDeg = NAN; points[n].altFt = NAN;      /* the line ends, the ring starts */
            n++;
        }
        for (i = 0; i <= RING_POINTS; i++) {
            Destination(lat, lng, 360.0 * i / RING_POINTS, ringNM, &points[n].latDeg, &points[n].lngDeg);
            points[n++].altFt = drawAlt;
        }
    }
    *count = n;
    return (n > 0) ? points : NULL;
}

SKYPLUGIN_EXPORT void SKYPLUGIN_CALL SkyPlugin_SetSetting(const char* key, const char* value) { ReadSetting(key, value); }

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_GetStatus(void)
{
    snprintf(status, sizeof(status), "%ld frames, line %.1f NM%s", frames, rangeNM, isnan(trackDeg) ? "" : "");
    return status;
}

SKYPLUGIN_EXPORT void SKYPLUGIN_CALL SkyPlugin_Close(void)
{
    if ((host != NULL) && (host->Log != NULL))
        host->Log(host, SKYPLUGIN_INFO, "sample_ahead: closed");
    host = NULL;
}
