/*
 * skytouch_plugin.h - the Skytouch plugin interface (plugin API version 4): native libraries (Windows .dll, Android .so)
 * and WebAssembly modules (built with src/skytouch_wasm.c).
 *
 * A plugin exports the functions below with C names. The app calls them in this order:
 *
 *     SkyPlugin_ApiVersion()        the header version the plugin was built with; another one = not loaded
 *     SkyPlugin_Init(host)          once; 0 = ok, else the plugin is not used (the number is shown to the user)
 *     SkyPlugin_GetVersion()        the plugin's own version, "1.2.0"
 *     SkyPlugin_Setup()             what the app shows for the plugin: JSON (readmeSetupJson.txt)
 *     SkyPlugin_SetupUI()           (optional) buttons and groups of buttons the plugin adds to the map's side menu:
 *                                   JSON (readmeSetupJson.txt)
 *     SkyPlugin_ExecuteFrame(f, &n) for the aircraft's positions (SkyFrame), at most Setup's maxRateHz a second
 *     SkyPlugin_UIButtonPressed(name, event, value)  (optional) a UI event: a side menu button pressed down / up, a
 *                                   button of its message box or dialog, an input of its dialog left, a box closed,
 *                                   the route asked for with getRoute (SKYPLUGIN_EVENT_ROUTE), the answers to openFiles,
 *                                   readFile, findPoints, saveProcedures (SKYPLUGIN_EVENT_FILES .. SAVED):
 *                                   returns a COMMAND (JSON, readmeSetupJson.txt "Commands") or NULL
 *     SkyPlugin_PickOnMap(name, lat, lng, altFt)  (optional) the place the pilot picked for its pickOnMap command:
 *                                   returns a command or NULL
 *     SkyPlugin_Poll()              (optional, native libraries only) 10 times a second, also without positions: what the
 *                                   plugin has to show by itself (data it received): "draw" and "toast" commands or NULL
 *     SkyPlugin_SetSetting(k, v)    (optional) a setting the user changed
 *     SkyPlugin_GetStatus()         (optional) one line the app shows under the plugin's name
 *     SkyPlugin_Close()             once, before the library is freed (plugin turned off, removed, app closing)
 *
 * RULES
 *  - Units, everywhere: degrees WGS84, altitude FEET above mean sea level. The aircraft (SkyFrame): yaw = TRUE heading
 *    0..360, pitch (nose up +) and roll (right wing down +) in degrees, ground speed KNOTS, course = TRUE track over the
 *    ground 0..360. A value the app does not have (no attitude source, no altitude, standing still) is NaN: check with
 *    isnan(). The plugin's points (SkyPoint): latDeg, lngDeg, altFt (NaN altitude = not known: on the ground in the 3D view; the 2D map draws everything at 0).
 *  - Threads: all the plugin's functions are called from ONE thread of the app, never two at once (a button press comes
 *    between two frames). The SkyHost functions may be called from any thread.
 *  - Memory: every pointer the plugin returns (strings, the point array) belongs to the plugin and must stay valid until
 *    its next call of the same function, or Close. The app copies it at once and never frees it. Strings are UTF-8.
 *  - Lines: a point with latDeg = NaN ends a line, the next point starts a new one. At most SKYPLUGIN_MAX_POINTS points.
 *  - Drawings: the one of ExecuteFrame (replaced by each answer; count 0 or NULL = removed) and those of "draw" commands
 *    (each by its name, replaced by the next draw command of that name). All are shown.
 *  - Commands come only as answers to the pilot's own actions (UIButtonPressed, PickOnMap), never from ExecuteFrame.
 *    The exception: Poll may answer "draw" and "toast" (any other command of it is left out). Answer a drawing only when
 *    it changed. Poll must not wait: a socket it reads must be non-blocking.
 *  - Time: a call should take under 5 ms. A call that takes more than 5 s marks the plugin "not responding": it gets
 *    no more calls. If the app ends inside a plugin call, the plugin is turned off at the next start.
 *  - Never let a C++ exception, longjmp or exit() cross this interface.
 */
#ifndef SKYTOUCH_PLUGIN_H
#define SKYTOUCH_PLUGIN_H

#include <stdint.h>

/* 4: UIButtonPressed(name, event, value) and PickOnMap return a command (JSON). 3: SkyPoint in feet (latDeg, lngDeg,
   altFt); SetupUI / UIButtonPressed. 2: ExecuteFrame takes a SkyFrame. */
enum {
    SKYPLUGIN_API_VERSION = 4,      /* SkyPlugin_ApiVersion answers it */
    SKYPLUGIN_MAX_POINTS  = 10000   /* the most points of one answer */
};

#ifdef _WIN32
  #define SKYPLUGIN_EXPORT __declspec(dllexport)
  #define SKYPLUGIN_CALL   __cdecl
#else
  #define SKYPLUGIN_EXPORT __attribute__((visibility("default")))
  #define SKYPLUGIN_CALL
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* A point of the plugin's drawing */
typedef struct SkyPoint {
    double latDeg;          /* WGS84; NaN = the end of a line */
    double lngDeg;
    double altFt;           /* feet above mean sea level; NaN = not known */
} SkyPoint;

/* The aircraft, given to ExecuteFrame (valid only during the call). NaN = not known. */
typedef struct SkyFrame {
    double latDeg;          /* WGS84 */
    double lngDeg;
    double altFt;           /* feet above mean sea level (the GPS altitude) */
    double yawDeg;          /* true heading */
    double pitchDeg;        /* nose up + */
    double rollDeg;         /* right wing down + */
    double speedK;          /* ground speed, knots */
    double courseDeg;       /* true track over the ground */
} SkyFrame;

/* UIButtonPressed's event (passed as int32_t: an enum's size is the compiler's choice) */
typedef enum SkyPluginEvent {
    SKYPLUGIN_EVENT_DOWN   = 0,  /* a button pressed down (value: NULL; a dialog's button: the JSON of its inputs) */
    SKYPLUGIN_EVENT_UP     = 1,  /* released on it = a click (value as DOWN) */
    SKYPLUGIN_EVENT_BLUR   = 2,  /* an input of a dialog left (a checkbox / radio / select: changed); value = its text */
    SKYPLUGIN_EVENT_CLOSED = 3,  /* a message box / dialog closed without a button; name = its id, value NULL */
    SKYPLUGIN_EVENT_ROUTE  = 4,  /* the answer to a getRoute command: name = its name, value = the route (JSON) */
    /* the answers to the file commands (app versions from 27 December 2026; readmeSetupJson.txt "Files and procedures"):
       name = the command's name, value = JSON */
    SKYPLUGIN_EVENT_FILES  = 5,  /* openFiles: the files the pilot chose, or cancelled */
    SKYPLUGIN_EVENT_FILE   = 6,  /* readFile: a piece of one of them */
    SKYPLUGIN_EVENT_POINTS = 7,  /* findPoints: where the points are */
    SKYPLUGIN_EVENT_SAVED  = 8   /* saveProcedures: saved, or why not */
} SkyPluginEvent;

/* Log / toast levels (passed as int32_t) */
typedef enum SkyPluginLevel {
    SKYPLUGIN_INFO    = 0,
    SKYPLUGIN_WARNING = 1,
    SKYPLUGIN_ERROR   = 2
} SkyPluginLevel;

/* The app's standard buttons of the map's side menu, as bit flags: SetupUI's "hideStandardButtons" is their OR
   (a number), e.g. SKY_SIDE_BUTTON_SKETCH | SKY_SIDE_BUTTON_RECORD. They come back when the plugin stops / is turned
   off. Hidden only: what a button had started (a stopwatch, a recording) goes on. */
typedef enum SkySideButton {
    SKY_SIDE_BUTTON_HEADING_UP    = 1 << 0,   /* north up / heads up */
    SKY_SIDE_BUTTON_ACCESSIBILITY = 1 << 1,   /* text size, contrast */
    SKY_SIDE_BUTTON_SKETCH        = 1 << 2,   /* sketch on the map */
    SKY_SIDE_BUTTON_INSTRUMENTS   = 1 << 3,   /* the instrument (HUD) panel */
    SKY_SIDE_BUTTON_TERRAIN       = 1 << 4,   /* terrain ring / glide */
    SKY_SIDE_BUTTON_DIRECT_TO     = 1 << 5,   /* Direct To */
    SKY_SIDE_BUTTON_BEARING       = 1 << 6,   /* bearing / distance line */
    SKY_SIDE_BUTTON_HOLDING       = 1 << 7,   /* holding advisor */
    SKY_SIDE_BUTTON_STOPWATCH     = 1 << 8,   /* stopwatch / timer */
    SKY_SIDE_BUTTON_RECORD        = 1 << 9,   /* GPS recording */
    SKY_SIDE_BUTTONS_ALL          = (1 << 10) - 1
} SkySideButton;

/* The app's services, given to Init. Keep the pointer: it stays valid until Close. Every function takes it first. */
typedef struct SkyHost SkyHost;
struct SkyHost {
    int32_t size;           /* sizeof(SkyHost) in the app: a field past it does not exist (an older app) */
    int32_t apiVersion;     /* the app's plugin API version */
    /* a line in the app's log (the debug output) */
    void (SKYPLUGIN_CALL *Log)(const SkyHost* host, int32_t level, const char* text);
    /* a toast in the app (and its notification list); keep it rare */
    void (SKYPLUGIN_CALL *Toast)(const SkyHost* host, int32_t level, const char* text);
    /* the plugin's saved setting (a key of Setup's "settings"); NULL when none. Valid until the next GetSetting call */
    const char* (SKYPLUGIN_CALL *GetSetting)(const SkyHost* host, const char* key);
    /* a folder only this plugin writes, kept over app updates (UTF-8 path, no trailing separator; "" for WebAssembly) */
    const char* dataFolder;
};

/* Required */
SKYPLUGIN_EXPORT int32_t         SKYPLUGIN_CALL SkyPlugin_ApiVersion(void);
SKYPLUGIN_EXPORT int32_t         SKYPLUGIN_CALL SkyPlugin_Init(const SkyHost* host);
SKYPLUGIN_EXPORT const char*     SKYPLUGIN_CALL SkyPlugin_GetVersion(void);
SKYPLUGIN_EXPORT const char*     SKYPLUGIN_CALL SkyPlugin_Setup(void);
SKYPLUGIN_EXPORT const SkyPoint* SKYPLUGIN_CALL SkyPlugin_ExecuteFrame(const SkyFrame* frame, int32_t* count);
SKYPLUGIN_EXPORT void            SKYPLUGIN_CALL SkyPlugin_Close(void);

/* Optional: the app looks for them and uses them only when they are there */
SKYPLUGIN_EXPORT const char*     SKYPLUGIN_CALL SkyPlugin_SetupUI(void);
SKYPLUGIN_EXPORT const char*     SKYPLUGIN_CALL SkyPlugin_UIButtonPressed(const char* name, int32_t event, const char* value);
SKYPLUGIN_EXPORT const char*     SKYPLUGIN_CALL SkyPlugin_PickOnMap(const char* name, double latDeg, double lngDeg, double altFt);
SKYPLUGIN_EXPORT const char*     SKYPLUGIN_CALL SkyPlugin_Poll(void);     /* not called by app versions before December 2026 */
SKYPLUGIN_EXPORT void            SKYPLUGIN_CALL SkyPlugin_SetSetting(const char* key, const char* value);
SKYPLUGIN_EXPORT const char*     SKYPLUGIN_CALL SkyPlugin_GetStatus(void);

#ifdef __cplusplus
}
#endif

#endif /* SKYTOUCH_PLUGIN_H */
