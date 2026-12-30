# Building a SkyTouch plugin: a guide for AI coding agents

Plugin API version 4. SkyTouch Enterprise only.

This file is for an AI coding agent (Claude Code, Copilot, Cursor and the like) that is asked to write, build and
package a SkyTouch plugin. Give it to the agent together with the plugin SDK (`include/skytouch_plugin.h`, `src/`,
`samples/`, the build scripts). It is complete on its own: the agent should not need the web pages. When this file and
the SDK's `include/skytouch_plugin.h` or `readmeSetupJson.txt` disagree, the SDK files win: they are the contract.

Human-readable versions of the same material: https://skytouch.app/plugin-developers, /plugin-api, /plugin-setup-json,
/plugin-build.

---

## 0. Instructions to the agent

1. Read `include/skytouch_plugin.h` and `readmeSetupJson.txt` of the SDK before writing code. Do not guess a key, a
   function or a unit that is not in them.
2. Start from the sample nearest to the task (section 9). Copy it, do not edit the samples in place.
3. Write portable C99 (or C++ with `extern "C"` and no exceptions crossing the interface). The same source must build
   for Windows x64, Android ARM64 / x86_64 and WebAssembly (wasm32-wasip1) unless the user asked for one target only.
4. Keep every rule of section 3. A plugin that breaks them is turned off by SkyTouch, often without an error message.
5. Build with the SDK's scripts, pack with `pack.ps1`, and run the checklist of section 11 before you report.
6. Report: what the plugin does, which targets were built, the `.skyplugin` path, and what you could not test (an agent
   usually can not run SkyTouch: say so, do not claim a test you did not run).

---

## 1. What a plugin is

A SkyTouch plugin is a C library that the SkyTouch app (an electronic flight bag for pilots) loads and calls:

- with the aircraft's position, attitude and speed, up to `maxRateHz` times a second; the plugin answers with points
  (lines, polygons, dots, symbols) that SkyTouch draws on its 2D map and in its 3D view;
- when the pilot presses one of the plugin's side menu buttons, answers its message box or dialog, taps a place it asked
  for, or changes one of its settings; the plugin answers with COMMANDS (JSON): draw, message box, dialog, pick on the
  map, show information, toast, set / get the route, add airspaces / NOTAMs / obstacles / airports / waypoints /
  holdings to SkyTouch's own data.

One source, three builds, one package (`<id>.skyplugin`, a zip):

| Build | File | Runs on |
|---|---|---|
| Windows native | `win-x64/plugin.dll` | Windows PCs |
| Android native | `android-arm64/libplugin.so`, `android-x64/libplugin.so` | Android phones / tablets (see section 10) |
| WebAssembly | `wasm/plugin.wasm` | every platform (iOS too), sandboxed in the app's web view |

The app runs the native library of its device when native plugins are allowed there, else the WebAssembly module.
Ship a WebAssembly module in every package unless the user says otherwise: it is the only form that installs on every
device.

---

## 2. The functions

Export them with C names, using the header's macros: `SKYPLUGIN_EXPORT <type> SKYPLUGIN_CALL Name(...)`.

Call order:

```
SkyPlugin_ApiVersion()                         must return SKYPLUGIN_API_VERSION (4); anything else = not loaded
SkyPlugin_Init(host)                           once; 0 = ok, other = not used (the number is shown to the user)
SkyPlugin_GetVersion()                         the plugin's own version text, "1.0.0"
SkyPlugin_Setup()                              JSON: title, layer style, rate, settings (section 5)
SkyPlugin_SetupUI()                            optional; JSON: side menu buttons and groups (section 6)
  SkyPlugin_ExecuteFrame(frame, &count)        for the aircraft's positions; returns SkyPoint[count]
  SkyPlugin_UIButtonPressed(name, event, value)  optional; a UI event; returns a command (JSON) or NULL
  SkyPlugin_PickOnMap(name, lat, lng, altFt)   optional; the place tapped for a pickOnMap command; returns a command or NULL
  SkyPlugin_SetSetting(key, value)             optional; the pilot changed a setting
  SkyPlugin_GetStatus()                        optional; one line shown under the plugin's name, asked every 2 s
SkyPlugin_Close()                              once, last (plugin turned off, removed, app closing)
```

Required: `ApiVersion`, `Init`, `GetVersion`, `Setup`, `ExecuteFrame`, `Close`. The others are looked up and used only
when exported.

### Signatures (from `skytouch_plugin.h`)

```c
SKYPLUGIN_EXPORT int32_t         SKYPLUGIN_CALL SkyPlugin_ApiVersion(void);
SKYPLUGIN_EXPORT int32_t         SKYPLUGIN_CALL SkyPlugin_Init(const SkyHost* host);
SKYPLUGIN_EXPORT const char*     SKYPLUGIN_CALL SkyPlugin_GetVersion(void);
SKYPLUGIN_EXPORT const char*     SKYPLUGIN_CALL SkyPlugin_Setup(void);
SKYPLUGIN_EXPORT const SkyPoint* SKYPLUGIN_CALL SkyPlugin_ExecuteFrame(const SkyFrame* frame, int32_t* count);
SKYPLUGIN_EXPORT void            SKYPLUGIN_CALL SkyPlugin_Close(void);

SKYPLUGIN_EXPORT const char*     SKYPLUGIN_CALL SkyPlugin_SetupUI(void);
SKYPLUGIN_EXPORT const char*     SKYPLUGIN_CALL SkyPlugin_UIButtonPressed(const char* name, int32_t event, const char* value);
SKYPLUGIN_EXPORT const char*     SKYPLUGIN_CALL SkyPlugin_PickOnMap(const char* name, double latDeg, double lngDeg, double altFt);
SKYPLUGIN_EXPORT const char*     SKYPLUGIN_CALL SkyPlugin_Poll(void);      /* native only: section 7 "Poll" */
SKYPLUGIN_EXPORT void            SKYPLUGIN_CALL SkyPlugin_SetSetting(const char* key, const char* value);
SKYPLUGIN_EXPORT const char*     SKYPLUGIN_CALL SkyPlugin_GetStatus(void);
```

### The types

```c
typedef struct SkyPoint {   /* a point of the plugin's drawing */
    double latDeg;          /* WGS84; NaN = the end of a line */
    double lngDeg;
    double altFt;           /* feet above mean sea level; NaN = not known (on the ground in 3D) */
} SkyPoint;

typedef struct SkyFrame {   /* the aircraft; valid only during ExecuteFrame. NaN = not known */
    double latDeg, lngDeg;  /* WGS84 */
    double altFt;           /* feet MSL (GPS altitude) */
    double yawDeg;          /* TRUE heading 0..360 */
    double pitchDeg;        /* nose up + */
    double rollDeg;         /* right wing down + */
    double speedK;          /* ground speed, knots */
    double courseDeg;       /* TRUE track over the ground 0..360 */
} SkyFrame;

/* UIButtonPressed's event (passed as int32_t) */
SKYPLUGIN_EVENT_DOWN   = 0   /* button pressed (a dialog's button: value = JSON of its named inputs) */
SKYPLUGIN_EVENT_UP     = 1   /* released on it = a click */
SKYPLUGIN_EVENT_BLUR   = 2   /* a dialog input left / changed; value = its text ("true"/"false" for a checkbox) */
SKYPLUGIN_EVENT_CLOSED = 3   /* a message box / dialog closed by its X or Escape; name = the box's id */
SKYPLUGIN_EVENT_ROUTE  = 4   /* answer to getRoute; name = the command's name, value = the route JSON */
SKYPLUGIN_EVENT_FILES  = 5   /* answer to openFiles: the files the pilot chose, or cancelled */
SKYPLUGIN_EVENT_FILE   = 6   /* answer to readFile: a piece of one of them */
SKYPLUGIN_EVENT_POINTS = 7   /* answer to findPoints: where the points are */
SKYPLUGIN_EVENT_SAVED  = 8   /* answer to saveProcedures: saved, or why not */

/* Log / toast levels */
SKYPLUGIN_INFO = 0, SKYPLUGIN_WARNING = 1, SKYPLUGIN_ERROR = 2

/* SkySideButton: the app's own side menu buttons, bit flags; SetupUI's "hideStandardButtons" = their OR (section 6) */
SKY_SIDE_BUTTON_HEADING_UP = 1 << 0,  SKY_SIDE_BUTTON_ACCESSIBILITY = 1 << 1,  SKY_SIDE_BUTTON_SKETCH    = 1 << 2,
SKY_SIDE_BUTTON_INSTRUMENTS = 1 << 3, SKY_SIDE_BUTTON_TERRAIN       = 1 << 4,  SKY_SIDE_BUTTON_DIRECT_TO = 1 << 5,
SKY_SIDE_BUTTON_BEARING    = 1 << 6,  SKY_SIDE_BUTTON_HOLDING       = 1 << 7,  SKY_SIDE_BUTTON_STOPWATCH = 1 << 8,
SKY_SIDE_BUTTON_RECORD     = 1 << 9,  SKY_SIDE_BUTTONS_ALL          = (1 << 10) - 1

struct SkyHost {            /* the app's services, given to Init, valid until Close; every function takes it first */
    int32_t size;           /* sizeof(SkyHost) in the app: a field past it does not exist (older app) */
    int32_t apiVersion;
    void        (*Log)(const SkyHost* host, int32_t level, const char* text);    /* the app's log */
    void        (*Toast)(const SkyHost* host, int32_t level, const char* text);  /* at most one shown every 5 s */
    const char* (*GetSetting)(const SkyHost* host, const char* key);  /* saved value or NULL; valid until next call */
    const char* dataFolder; /* a folder only this plugin writes, kept over updates; "" in WebAssembly */
};
```

---

## 3. Hard rules (break one and the plugin is turned off or misbehaves)

- **Units everywhere:** degrees WGS84; altitudes FEET above mean sea level; speeds KNOTS; distances in JSON in NM or
  feet as each key says; headings and courses TRUE unless a key says magnetic. Times in JSON: ISO 8601, UTC.
- **NaN:** any `SkyFrame` value may be NaN (no attitude source, no altitude, standing still = no course). Test every
  value you use with `isnan()` before computing with it. Never return NaN longitude or altitude where you mean a value;
  NaN `latDeg` means "end of line".
- **One thread:** all plugin functions are called from one app thread, never two at once. Do not start threads (they do
  not exist in WebAssembly). `SkyHost` functions may be called from any thread.
- **Time:** a call should take under 5 ms. A call over 5 s marks the plugin "not responding" (a WebAssembly plugin is
  stopped). No blocking I/O, no sleeping, no network, no long loops in a frame. If the app ends during one of your
  calls, the plugin is turned off at the next start.
- **Memory you return:** every pointer you return (strings, the point array, commands) belongs to you and must stay
  valid until your NEXT call of the SAME function (or Close). Use static or plugin-owned buffers. Never return a
  pointer to a stack (local) variable. The app copies at once and never frees it.
- **Strings:** UTF-8, null-terminated. JSON must be valid: escape `"` and `\` and control characters in any text you
  put into JSON (labels, user input from a dialog). Use `snprintf` with the buffer size and check it was big enough.
- **Numbers in JSON:** always a dot as the decimal mark. Do not call `setlocale`; the C locale prints a dot. Do not
  print `nan` or `inf` into JSON: write `null` (allowed for a point's altitude) or leave the point out.
- **Points:** at most 10,000 an answer (`SKYPLUGIN_MAX_POINTS`). A point with `latDeg` NaN ends a line, the next point
  starts a new one. `count` 0 (or a NULL pointer) removes the frame drawing.
- **Commands only from the pilot's actions:** return them from `UIButtonPressed` and `PickOnMap` only. ExecuteFrame
  returns points, never commands.
- **No C++ exception, `longjmp` or `exit()` may cross the interface.** Catch everything inside.
- **ExecuteFrame is called only once the app has a position.** A fixed drawing still waits for the first position.
- **Settings arrive as text:** `"true"` / `"false"`, numbers like `"12.5"`. `GetSetting` returns NULL when the pilot
  never changed the value: then use your own default (the same one you gave in Setup). Copy the returned string before
  the next `GetSetting` call.
- **Older apps:** check `host->size` before using a `SkyHost` field you are not sure exists, and check a function
  pointer for NULL before calling it.
- **WebAssembly limits:** no folder of its own (`dataFolder` is ""; files the PILOT chooses it can read: `openFiles`, section 7), no network, no threads, only the host's imports and the WASI
  basics; a trap or more than 256 MB of memory ends the plugin. The C library works (`math.h`, `malloc`, `snprintf`;
  `printf` goes to the log).

---

## 4. A complete minimal plugin

This compiles for all three targets with the SDK unchanged. It draws a line from the aircraft along its course, with a
length setting and a side menu button that drops a marker at the aircraft.

```c
/* ahead_marker.c - a line ahead of the aircraft on its track; a button marks where the aircraft is */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "skytouch_plugin.h"

#define PI 3.14159265358979323846

static const SkyHost* host = NULL;
static SkyPoint line[2];
static double lengthNM = 5;                 /* the setting "lengthNM"; same default as in Setup */
static SkyFrame last;                       /* the last position, for the button */
static int haveLast = 0;
static char command[512];
static char status[96];

/* a point distNM from lat / lng on a true course (spherical earth, fine for an EFB drawing) */
static void Destination(double lat, double lng, double courseDeg, double distNM, double* outLat, double* outLng)
{
    double d = distNM / 3440.065, b = courseDeg * PI / 180, p1 = lat * PI / 180, l1 = lng * PI / 180;
    double p2 = asin(sin(p1) * cos(d) + cos(p1) * sin(d) * cos(b));
    double l2 = l1 + atan2(sin(b) * sin(d) * cos(p1), cos(d) - sin(p1) * sin(p2));
    *outLat = p2 * 180 / PI;
    *outLng = fmod(l2 * 180 / PI + 540, 360) - 180;
}

static void ReadSettings(void)
{
    const char* v = (host && host->GetSetting) ? host->GetSetting(host, "lengthNM") : NULL;
    if (v != NULL) {
        double x = atof(v);
        if (x >= 1 && x <= 50) lengthNM = x;
    }
}

SKYPLUGIN_EXPORT int32_t SKYPLUGIN_CALL SkyPlugin_ApiVersion(void) { return SKYPLUGIN_API_VERSION; }

SKYPLUGIN_EXPORT int32_t SKYPLUGIN_CALL SkyPlugin_Init(const SkyHost* h)
{
    host = h;
    ReadSettings();
    if (host->Log) host->Log(host, SKYPLUGIN_INFO, "ahead_marker: started");
    return 0;
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_GetVersion(void) { return "1.0.0"; }

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_Setup(void)
{
    return "{"
        "\"title\": \"Ahead and marker\","
        "\"layer\": { \"name\": \"Ahead line\", \"kind\": \"polyline\", \"color\": \"#00e5ff\", \"widthPx\": 3, \"show3D\": true },"
        "\"maxRateHz\": 5,"
        "\"settings\": ["
          "{ \"key\": \"lengthNM\", \"label\": \"Line length\", \"type\": \"number\", \"min\": 1, \"max\": 50,"
          "  \"step\": 1, \"unit\": \"NM\", \"default\": 5, \"help\": \"How far ahead the line goes\" }"
        "]"
        "}";
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_SetupUI(void)
{
    return "{ \"buttons\": ["
        "{ \"name\": \"mark\", \"label\": \"Mark\", \"title\": \"Mark where the aircraft is\" },"
        "{ \"name\": \"clear\", \"label\": \"Clear\", \"title\": \"Remove the marks\" }"
        "] }";
}

SKYPLUGIN_EXPORT const SkyPoint* SKYPLUGIN_CALL SkyPlugin_ExecuteFrame(const SkyFrame* f, int32_t* count)
{
    *count = 0;
    if (isnan(f->latDeg) || isnan(f->lngDeg))
        return NULL;
    last = *f;
    haveLast = 1;
    double course = !isnan(f->courseDeg) ? f->courseDeg : f->yawDeg;    /* track, else heading */
    if (isnan(course))
        return NULL;                        /* standing still, no heading: nothing to draw */
    line[0].latDeg = f->latDeg; line[0].lngDeg = f->lngDeg; line[0].altFt = f->altFt;
    Destination(f->latDeg, f->lngDeg, course, lengthNM, &line[1].latDeg, &line[1].lngDeg);
    line[1].altFt = f->altFt;
    *count = 2;
    return line;                            /* static: valid until the next call */
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_UIButtonPressed(const char* name, int32_t event, const char* value)
{
    (void)value;
    if (event != SKYPLUGIN_EVENT_UP)        /* act on the release (a click) */
        return NULL;
    if (strcmp(name, "mark") == 0) {
        if (!haveLast)
            return "{\"command\":\"toast\",\"type\":\"warning\",\"text\":\"No position yet\"}";
        snprintf(command, sizeof(command),
            "{\"command\":\"draw\",\"drawing\":\"marks\",\"kind\":\"points\",\"color\":\"#ff4081\","
            "\"points\":[[%.6f,%.6f,null,\"Mark\"]]}", last.latDeg, last.lngDeg);
        return command;
    }
    if (strcmp(name, "clear") == 0)
        return "{\"command\":\"draw\",\"drawing\":\"marks\",\"points\":[]}";
    return NULL;
}

SKYPLUGIN_EXPORT void SKYPLUGIN_CALL SkyPlugin_SetSetting(const char* key, const char* value)
{
    if (strcmp(key, "lengthNM") == 0 && value != NULL) {
        double x = atof(value);
        if (x >= 1 && x <= 50) lengthNM = x;
    }
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_GetStatus(void)
{
    snprintf(status, sizeof(status), "Line %.0f NM", lengthNM);
    return status;
}

SKYPLUGIN_EXPORT void SKYPLUGIN_CALL SkyPlugin_Close(void)
{
    if (host && host->Log) host->Log(host, SKYPLUGIN_INFO, "ahead_marker: closed");
    host = NULL;
}
```

Note the patterns: static buffers, NaN checks, act on `SKYPLUGIN_EVENT_UP`, the setting read both at Init and in
SetSetting, a dot decimal mark from `snprintf`, `null` for an unknown altitude in JSON.

`manifest.json` beside it:

```json
{
  "id": "com.example.aheadmarker",
  "name": "Ahead and marker",
  "publisher": "Example",
  "version": "1.0.0",
  "apiVersion": 4,
  "description": "A line ahead on the track; a button marks the aircraft's place.",
  "binaries": {
    "win-x64": "win-x64/plugin.dll",
    "android-arm64": "android-arm64/libplugin.so",
    "android-x64": "android-x64/libplugin.so",
    "wasm": "wasm/plugin.wasm"
  }
}
```

---

## 5. Setup JSON (`SkyPlugin_Setup`, required)

The app reads it once, after Init. A key it does not know is ignored, a bad value is left out or defaulted, each case
listed as a warning in Settings / Plugins. Keys are case sensitive; numbers are JSON numbers, not strings.

```json
{
  "title": "Ahead of the aircraft",
  "layer": { "name": "Ahead line", "kind": "polyline", "color": "#00e5ff", "widthPx": 3,
             "show3D": false, "curtain3D": false, "clampToGround": false },
  "maxRateHz": 10,
  "settings": [
    { "key": "distanceNM", "label": "Line length", "type": "number", "min": 1, "max": 50, "step": 1, "unit": "NM",
      "default": 10, "help": "How far ahead the line goes" },
    { "key": "showTicks", "label": "Ticks every NM", "type": "bool", "default": true },
    { "key": "mode", "label": "Direction", "type": "select", "options": ["heading", "track"], "default": "heading" },
    { "key": "note", "label": "Label", "type": "text", "default": "" }
  ]
}
```

| Key | Type | Meaning, default |
|---|---|---|
| `title` | string | The plugin's name in the app's lists. Default: the manifest's `name`. |
| `layer.name` | string | The item in the map layer menu (group "Plugins"). Default: the title. |
| `layer.kind` | string | `polyline` (default), `polygon` (each line closed), `points` (dots, 2 x widthPx, >= 4 px), `symbol` (the picture `image`). |
| `layer.image` | string | `symbol` only: a file of the package's `images` folder (png / svg / jpg, <= 256 KB, name `[A-Za-z0-9_.-]`) or a `data:image/...` URL (<= 300,000 chars). |
| `layer.sizePx` | number | `symbol` only: 8 .. 128, default 24. |
| `layer.color` | string | `#rrggbb` (no alpha). Default `#00e5ff`. |
| `layer.widthPx` | number | 1 .. 20, default 3. |
| `layer.show3D` | bool | The plugin's switch in the 3D view starts on. Default false. |
| `layer.curtain3D` | bool | 3D only: a see-through wall under every line down to sea level. Default false. |
| `layer.clampToGround` | bool | 3D only: the drawing lies on the terrain. Default false. |
| `maxRateHz` | number | Most ExecuteFrame calls a second, 0.2 .. 30, default 10. Only the newest position is given. |
| `settings` | array | At most 50, shown in Settings / Plugins. |

Setting items: `key` (REQUIRED, 1 .. 40 of `[A-Za-z0-9_.-]`, unique), `label`, `type` (`text` default, `number`,
`bool`, `select`), `min` / `max` / `step` / `unit` (number), `options` (select, REQUIRED there), `default`, `help`.
Values reach the plugin as text, with a dot as decimal mark; they are kept by the app per plugin over restarts and
updates.

---

## 6. SetupUI JSON (`SkyPlugin_SetupUI`, optional)

Buttons added to the map's side menu while the plugin runs. A press calls `UIButtonPressed(name, DOWN, NULL)`, the
release `UIButtonPressed(name, UP, NULL)`; each may return a command.

```json
{ "hideStandardButtons": 64,
  "buttons": [
    { "name": "circle", "label": "Circle", "title": "A 3 NM circle around LLHA" },
    { "name": "clear",  "label": "Clear" },
    { "name": "mark",   "label": "Mark", "icon": "data:image/svg+xml;utf8,<svg ...>...</svg>" },
    { "name": "zones",  "label": "Zones", "title": "Draw a zone", "buttons": [
        { "name": "zone.a", "label": "Zone A" },
        { "name": "zone.b", "label": "Zone B" } ] }
] }
```

- At most 10 items (buttons and groups together). `name` 1 .. 40 of `[A-Za-z0-9_.-]`, REQUIRED, unique across ALL
  buttons and groups. `label` at most 24 characters. `title` = tooltip. `icon` = a `data:image/png;base64,...` or
  `data:image/svg+xml...` URL (<= 100,000 chars, drawn 30 px wide, white on a dark button looks native); no file paths
  or web addresses.
- A GROUP = an item with its own `buttons` list (at most 10, no group in a group): one side menu button that opens its
  buttons in a panel. Its buttons are pressed as plain ones; the group's own button gives the plugin NOTHING.
- `hideStandardButtons` (number, default 0) = the app's OWN side menu buttons hidden while the plugin runs: the OR of
  the header's `SkySideButton` flags - `SKY_SIDE_BUTTON_HEADING_UP` 1, `_ACCESSIBILITY` 2, `_SKETCH` 4, `_INSTRUMENTS` 8,
  `_TERRAIN` 16, `_DIRECT_TO` 32, `_BEARING` 64, `_HOLDING` 128, `_STOPWATCH` 256, `_RECORD` 512, `SKY_SIDE_BUTTONS_ALL`
  1023. Build the JSON from the enum, never type the numbers (as the `mps` sample does):
  ```c
  SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_SetupUI(void)
  {
      static char ui[1500];                  /* static: the app reads it after the call returns */
      snprintf(ui, sizeof ui,
          "{\"hideStandardButtons\": %d, \"buttons\": ["
            "{\"name\": \"target\", \"label\": \"Add target\"}"
          "]}",
          (int)(SKY_SIDE_BUTTON_SKETCH | SKY_SIDE_BUTTON_HOLDING | SKY_SIDE_BUTTON_STOPWATCH | SKY_SIDE_BUTTON_RECORD));
      return ui;
  }
  ```
  - The string now goes through `snprintf`: a `%` in a label or title must be written `%%`; make the buffer big enough
    for the whole JSON (a cut string is not valid JSON and every button is lost - check the return value in tests).
  - Hide only what the user asked for, or a button whose tool the plugin replaces (`range_rings` hides the bearing
    button, `mps` the four tools a mission planner does not use). Never hide everything without being asked: the pilot
    can not reach those tools while the plugin runs.
  - They come back when the plugin stops or is turned off; only the button is hidden (a stopwatch or recording it had
    started goes on). Several plugins: what any running one hides is hidden. Not a whole number = ignored; bits outside
    the enum = dropped (both a warning in Settings / Plugins).
  - The enum's values are fixed by the header: use the names, never the numbers, in C.

---

## 7. Commands (what `UIButtonPressed` and `PickOnMap` return)

Return ONE command object, an ARRAY of up to 20 (run in order), or NULL / "" for nothing. Each is checked; a bad one is
left out with a warning in the app's log.

When `UIButtonPressed` is called:

| Source | Event | value |
|---|---|---|
| side menu button | DOWN when pressed, UP when released on it | NULL |
| message box button | UP | NULL |
| dialog button | DOWN, UP | JSON of the dialog's named inputs, `{"r": "3", ...}` |
| dialog input left / changed | BLUR | its text (checkbox `"true"` / `"false"`) |
| message box / dialog closed by X or Escape | CLOSED, name = the box's id | NULL |
| answer to getRoute | ROUTE, name = the command's name | the route JSON |
| answer to openFiles / readFile / findPoints / saveProcedures | FILES / FILE / POINTS / SAVED, name = the command's name | JSON, see "Files and procedures" |

A dialog's button / input is named by its `name` attribute, else its `id`.

### Poll: draw and toast without a press

`SkyPlugin_Poll()` (optional, native libraries only, app versions from December 2026) is called 10 times a second, also
without aircraft positions. It is for data the plugin receives by itself (a UDP socket): it may answer `draw` and `toast`
commands, any other command is left out. Answer a drawing only when it changed, else NULL; never wait in it (non-blocking
sockets). Example: `samples/mps_udp`.

### draw

```json
{"command": "draw", "drawing": "marks", "kind": "symbol", "image": "tower.png", "sizePx": 32,
 "points": [[32.81, 35.04, 1500, "Tower"], [32.80, 35.05, null], null, [32.7, 35.1, 2000]]}
```

`drawing` = its name (`[A-Za-z0-9_.-]`, 1 .. 40, not "frame"; default "button"); the next draw of that name replaces
it; `"points": []` removes it. `kind`, `color`, `widthPx`, `image`, `sizePx` as the layer (not given = the layer's);
a polygon also `"filled": true` and `"fillOpacity"` 0.05 .. 1 (default 0.35).
`points`: `[lat, lng, altFt or null, label?]`; `null` = line break; at most 10,000; label at most 60 characters.

### messageBox

```json
{"command": "messageBox", "id": "confirm", "caption": "Leaving the area", "text": "Turn back now?",
 "buttons": ["Yes", "No"]}
```

`buttons`: strings or `{"name": "yes", "label": "Yes, turn"}`, at most 8, none = one "OK". A button = `UIButtonPressed`
(its name, UP, NULL); closed by X = (id, CLOSED, NULL). `text` is plain text, `\n` = new line.

### dialogBox / closeDialog

```json
{"command": "dialogBox", "id": "ring", "caption": "Ring", "widthPx": 360,
 "html": "<label>Radius NM <input name='r' value='3'></label> <button name='ok'>OK</button>"}
{"command": "closeDialog", "id": "ring"}
```

`html` is shown AS GIVEN (<= 200,000 chars); a script in it runs with the app page's access: put in only HTML you
built, and escape any text that came from the pilot or from data (`<`, `>`, `&`, quotes). A link is not followed, a
form not sent. `widthPx` 200 .. 900, default 360. A dialogBox with the id of an open dialog replaces its content.
`closeDialog` sends no CLOSED.

### pickOnMap

```json
{"command": "pickOnMap", "name": "centre", "text": "Tap the ring's centre"}
```

Shows the map with a bar (the text, Cancel). The tap calls `SkyPlugin_PickOnMap(name, lat, lng, altFt)`; `altFt` =
terrain there (NaN without terrain data); all three NaN = cancelled. Chain several picks by returning another
pickOnMap from PickOnMap (a polygon's corners one by one).

Optional (app versions from 25 December 2026; an older app shows Cancel alone): `endText` = another text for Cancel (<= 24
chars; "OK" where it ends a drawing instead of cancelling it; it still calls PickOnMap with NaN). `buttons` = <= 3 more
buttons in the bar, as a messageBox's: `"buttons": [{"name": "undo", "label": "Undo"}]`. One ends the pick and calls
`UIButtonPressed("undo", UP, NULL)`, not PickOnMap: answer with the next pickOnMap to go on.

### showInfo

```json
{"command": "showInfo", "name": "LLHA", "lat": 32.81, "lng": 35.04}
```

The information page of the waypoint / airport / navaid of that name, nearest `lat` / `lng` (optional). Not found: a toast.

### toast

```json
{"command": "toast", "type": "warning", "text": "Fuel check", "ms": 4000}
```

`type` info | warning | error | success; `ms` 1000 .. 30000, default 4000; at most 3 in 3 s per plugin.

### setRoute

```json
{"command": "setRoute", "route": "LLHA GALIM LLBG"}
```

The route text as the route editor reads it (ICAO identifiers, airways, `LGRP.BANR3P BANRO` for procedures,
`N32.30.000,E034.57.000` map points). An empty route is replaced at once; otherwise the pilot is asked first.

### getRoute

```json
{"command": "getRoute", "name": "route"}
```

The answer comes back as `UIButtonPressed("route", SKYPLUGIN_EVENT_ROUTE, json)` (valid only during that call: copy
what you need; it can be tens of KB, up to 4 MB):

```
{ "bValid": true,                       false + "error" when there is no route or no nav log yet
  "departure", "arrival", "aircraft", "cruiseAltFt", "flightRules", "departureTime", "arrivalTime",
  "distanceNM", "timeMin", "fuel", "fuelUnit" ("gal" / "kg" / "lb"), "alternates": [...],
  "text", "words": [...],               the route as setRoute takes it
  "points": [ { "name", "type", "lat", "lng", "altFt", "procedure", "bFlyOver", "rulesChange",
                "TAS", "speedLimitKt" }, ... ],
  "legs": [ { "from", "to", "fromLat", "fromLng", "toLat", "toLng", "airway", "procedure", "bVFR",
              "distNM", "accDistNM", "trueTrack", "magTrack", "magVar", "magHeading", "altFromFt", "altToFt",
              "climbFpm", "ias", "TAS", "gs", "windDirMag", "windKt", "oatC", "bWeatherEstimated",
              "legMin", "accMin", "eta", "fuel", "accFuel", "fuelFlow", "moraFt", "msaFt", "msaAirport",
              "errors", "warnings" }, ... ],   nav log rows; a TOC / TOD splits a leg ("from": "TOC")
  "toc": [ { "lat", "lng", "distNM" } ], "tod": [ ... ], "pnr": { ... }, "etp": { ... }, "lpd": { ... } }
```

With `"form": true` in the command (app versions from 27 December 2026) the answer also has `"form"`, the data of
SkyTouch's ICAO flight plan form. Ask for it only when the plugin needs it: it holds the pilot's name and address.

```
"form": { "aircraftId", "flightRules" (I V Y Z), "typeOfFlight" (S N G M X; only when the pilot chose it), "number",
          "aircraftType" ("C172"), "wakeTurbulence" (L M H J, "" = not known), "equipment" (10a), "surveillance" (10b),
          "departure", "time" ("1400" UTC), "cruisingSpeed" ("N0120"), "level" ("F090"), "route", "destination", "totalEet",
          "alternate1", "alternate2", "otherInformation" (item 18), "endurance" ("0500", an estimate with full tanks),
          "personsOnBoard", "emergencyRadio" (of UVE), "survivalEquipment" (of PDMJ), "jackets" (of LFUV): letters carried,
          all carried when nothing is crossed out; "dinghies", "dinghiesCapacity", "dinghiesCover",
          "dinghiesColor", "aircraftColor", "remarks", "pilotInCommand", "filedBy", "originator", "address", "filingTime",
          "additionalInformation", "typed": [the keys the pilot typed; SkyTouch filled in the others] }
```

A key without a value is left out: test for it (in `form` an empty box is `""`). To parse it in C, use a small JSON parser compiled into the plugin
(for example cJSON or jsmn, both plain C99 and fine in WebAssembly), not string searching. (A dialog's values are a
flat object of strings, `{"r": "3", "ok": ""}`: a short key lookup is enough there; check the value's range after
`atof` / `atoi`, the pilot can type anything.)

### Files and procedures

App versions from 27 December 2026; an older one leaves these commands out and no answer comes. A plugin can not open the
pilot's files by itself: the pilot chooses them, the plugin gets their text. The same for native and WebAssembly plugins.
Each command is answered by one call of `UIButtonPressed(name, event, json)`; return the next command from it, and so go on
from piece to piece and file to file (never loop inside one call: each call stays short).

```json
{"command": "openFiles", "name": "files", "text": "Choose the airport files", "accept": [".dat"], "multiple": true}
{"command": "readFile", "name": "files", "index": 0, "offset": 0, "length": 1000000}
{"command": "findPoints", "name": "points", "airport": "LGRP",
 "points": [{"ident": "BANRO", "region": "LG", "kind": "fix", "terminal": false}]}
{"command": "saveProcedures", "name": "save", "airport": "LGRP", "text": "[SID/BANR3P/RW24  /BANRO/2]\n..."}
```

| Command | Answer (event, JSON) |
|---|---|
| openFiles | FILES: `{"files": [{"file", "size"}, ...]}`, or `{"bCancelled": true, "files": []}`. Answer it to a button press |
| readFile | FILE: `{"index", "file", "size", "offset", "next", "bEnd", "text"}` or `{"index", "error"}`. `length` 16 .. 1,000,000 bytes; go on at `next` until `bEnd`. The text ends at a whole character, NOT at a whole line: keep the rest for the next piece. A file may have 256 MB |
| findPoints | POINTS: `{"airport", "points": [[lat, lng] or null, ...]}` in the order asked, null = not found. `kind` fix, vor, ndb, airport; `airport` REQUIRED (the nearest of a name is taken); at most 2,000 |
| saveProcedures | SAVED: `{"airport", "sids", "stars", "approaches", "bReplaced"}` or `{"airport", "error", "bRefused"}` (`bRefused`: the pilot said no: stop) |

`saveProcedures` REPLACES the airport's SIDs, STARs and approaches with `text`, the whole file in SkyTouch's own format
(`db/proc/<icao>.dat`; `samples/xplane_procedures` writes it, `WriteLeg`: a line a leg). SkyTouch reads it with its own loader
first and refuses what it can not read; the pilot is asked once for the files of one `openFiles`; the file of before is
kept in `db/proc-before-import`. It stays after the plugin is removed. Procedures are flown: leave one out and say so
when a fix or a field is not known. Never write a guessed position.

### Adding to SkyTouch's own data

What these add becomes SkyTouch data while the plugin runs (map layers, search, information view, routes, profile,
alerts, the flight plan check, NOTAM lists). Every item has the plugin's own `name` (`[A-Za-z0-9_.-]`, 1 .. 40); the
same name again replaces the item. At most 2,000 items per plugin. Turning the plugin off removes them.

```json
{"command": "addArea", "name": "r1", "kind": "restricted", "title": "ED-R PLG1",
 "points": [[49.99, 8.46], [49.99, 8.54], [49.95, 8.54], [49.95, 8.46]],
 "minAltFt": 0, "maxAltFt": 4500, "maxRef": "MSL", "from": "2026-12-01T06:00:00Z", "to": "2027-12-31T18:00:00Z",
 "text": "Test firing area."}
```

`kind` REQUIRED: airspace (with `class` A .. G), ctr, tma, cta, atz, tmz, fir, tra, tsa, adiz, restricted, danger,
prohibited, military, moa, training, warning, alert, or notam (then `location`, `qcode` "QRTCA", `number`). `points`
3 .. 1000 `[lat, lng]`, closed by the app. `minAltFt` default 0; `minRef` / `maxRef` "MSL" (default), "AGL", "STD"
(flight level: feet / 100); no `maxAltFt` = unlimited. `from` / `to` ISO 8601 (an area is removed after `to`).

```json
{"command": "addPoint", "name": "crane", "kind": "obstacle", "lat": 50.112, "lng": 8.682, "type": "CRANE",
 "title": "Crane Frankfurt", "heightFt": 400, "groundFt": 330, "lighted": true}
{"command": "addPoint", "name": "field", "kind": "airport", "lat": 49.90, "lng": 8.75, "ident": "XPLG",
 "title": "Plugin airfield", "elevationFt": 420, "heliport": false,
 "runways": [{"designator": "07", "lengthFt": 2600, "widthFt": 60, "headingDeg": 70, "surface": "ASPH"}],
 "frequencies": [{"name": "XPLG Info", "mhz": 122.805}]}
{"command": "addPoint", "name": "wp1", "kind": "waypoint", "lat": 50.05, "lng": 8.85, "ident": "PLGA",
 "title": "Plugin IFR point", "vfr": false, "compulsory": false, "elevationFt": 600}
```

Obstacle: `heightFt` REQUIRED (above ground); top = `topFt`, else `groundFt` + height, else terrain + height. Airport:
`ident` REQUIRED; runways (<= 10) need `designator` 01 .. 36 (+ L/C/R) and `lengthFt`; `headingDeg` TRUE. Waypoint:
`vfr`, `compulsory`.

```json
{"command": "addHolding", "name": "hold", "lat": 50.05, "lng": 8.85, "fix": "PLGA", "inboundCourse": 250,
 "turn": "R", "altFt": 5000, "speedK": 160, "legMin": 1}
{"command": "remove", "name": "r1"}
{"command": "removeAll"}
```

Holding: `inboundCourse` or `outboundCourse` REQUIRED (TRUE), `turn` R / L, `speedK` 40 .. 400, `legMin` 0 .. 10 or
`legNM` 0 .. 30. `removeAll` removes what these commands added (not the drawings).

---

## 8. Building

### SDK layout

```
PluginSDK\
  include\skytouch_plugin.h      the interface (do not edit)
  src\skytouch_wasm.c            compiled INTO every WebAssembly plugin (do not edit)
  samples\<name>\<name>.c        a plugin's source
  samples\<name>\manifest.json   its package manifest
  samples\<name>\images\         optional pictures for symbols
  CMakeLists.txt                 native builds: one skytouch_plugin(<name>) line per plugin
  build-windows.cmd              Windows x64          (set SAMPLES=... at its top)
  build-android.cmd              Android ARM64 + x86_64
  build-wasm.cmd                 WebAssembly
  pack.ps1                       packs a folder into <id>.skyplugin
```

### Steps for a new plugin `my_plugin`

1. Create `samples\my_plugin\my_plugin.c` and `samples\my_plugin\manifest.json` (copy a sample, give a NEW `id`:
   3 .. 80 of `[A-Za-z0-9._-]`, reverse domain style).
2. Add `skytouch_plugin(my_plugin)` to `CMakeLists.txt` (native builds). A WebAssembly-only plugin is NOT added there.
3. Add `my_plugin` to the `SAMPLES=` line of each build script you will run. A WebAssembly-only plugin goes in
   `build-wasm.cmd`'s list only. Change only the `SAMPLES=` line of a script and keep the rest as it is.
   The scripts also build every other plugin of `CMakeLists.txt`: harmless, but slower.
4. Run, in a Windows command prompt in the SDK folder (from PowerShell or another shell: `cmd /c "<full path>\build-windows.cmd"` -
   a bare `cmd /c build-windows.cmd` there answers "is not recognized"):
   ```
   build-windows.cmd      rem -> out\my_plugin\win-x64\plugin.dll, packed
   build-android.cmd      rem -> out\my_plugin\android-arm64\libplugin.so, android-x64\libplugin.so, packed
   build-wasm.cmd         rem -> out\my_plugin\wasm\plugin.wasm, packed
   ```
   Each script packs at its end; the last one run gives the package with every library built so far:
   `out\<id>.skyplugin`.
5. To pack by hand: `powershell -NoProfile -ExecutionPolicy Bypass -File pack.ps1 -Folder out\my_plugin`
   (the folder holds `manifest.json`, the libraries it names and `images\`). Only the libraries that exist go in.

### Tools each build needs

| Build | Tools |
|---|---|
| Windows | Visual Studio 2022+ with "Desktop development with C++" (MSVC, CMake, Ninja). The C runtime is linked statically. |
| Android | Android NDK (`ANDROID_NDK_ROOT`, or found in the Android SDK) + CMake / Ninja from Visual Studio. API 35 (Android 15+). |
| WebAssembly | A clang with the wasm target (the NDK's is found, or `WASI_CLANG`) + wasi-sdk's `wasi-sysroot-*` and `libclang_rt-*` (`WASI_SDK_ROOT`, default `C:\tools\wasi-sdk-34`). |

If a tool is missing, tell the user which and build what you can; do not download or install tools without the
user's permission.

The WebAssembly command the script runs (for reference):

```
clang --target=wasm32-wasip1 --sysroot=%SYSROOT% -mexec-model=reactor -O2 -Iinclude -nodefaultlibs ^
      -Wl,--export-dynamic -Wl,--strip-all ^
      samples\my_plugin\my_plugin.c src\skytouch_wasm.c -lc %RT%\libclang_rt.builtins.a ^
      -o out\my_plugin\wasm\plugin.wasm
```

### The package

A zip with `manifest.json` at its root, the libraries it names and an optional `images` folder:

```
com.example.myplugin.skyplugin
  manifest.json
  win-x64/plugin.dll
  android-arm64/libplugin.so
  android-x64/libplugin.so
  wasm/plugin.wasm
  images/tower.svg
```

`manifest.json`:

```json
{
  "id": "com.example.myplugin", "name": "My plugin", "publisher": "Example", "version": "1.0.0", "apiVersion": 4,
  "description": "One line for the pilot.",
  "keywords": ["survey", "photo lines", "grid"],
  "binaries": { "win-x64": "win-x64/plugin.dll", "wasm": "wasm/plugin.wasm" }
}
```

`keywords` is optional: the words the search in Settings / Plugins finds the plugin by, with its name (at most 30, of at most
40 characters). Without them the search looks in the name and the description. Give the words a pilot would type.

`binaries` keys: `win-x64`, `win-arm64`, `android-arm64`, `android-x64`, `wasm`. `apiVersion` must be 4.

Installing (the pilot or admin does it): SkyTouch Enterprise, Settings / Plugins / Install plugin... The plugin is off
after install. Installing the same `id` again replaces it (settings and data folder kept).

---

## 9. Pick the nearest sample

| Task | Start from |
|---|---|
| A drawing that follows the aircraft, with settings | `sample_ahead` |
| A fixed shape, side menu buttons and a group of buttons, 3D curtain | `trapezoid_llha` |
| WebAssembly-only package | `trapezoid_llha_wasm` (manifest names only `wasm`; `#include`s nothing native) |
| Every command in one plugin | `commands_demo` |
| Symbols with pictures, labels, areas, tracks | `draw_shapes` |
| Message boxes and their events | `message_box` |
| Dialogs: inputs, BLUR, reading the values JSON | `dialog_box` |
| Tapping places on the map, several picks | `pick_on_map` |
| Information pages | `show_info` |
| Toasts | `toast_types` |
| Setting the route | `set_route` |
| Reading the route and nav log | `get_route` |
| Reading files the pilot chooses, a long job in steps with progress and Stop, importing SIDs / STARs / approaches | `xplane_procedures` (`xplane_procedures_wasm`) |
| Adding airspaces, NOTAMs, obstacles, airports, waypoints, holdings | `add_data` (`add_data_wasm`) |
| A network link (UDP): messages with an ICD, drawings that come by themselves (`SkyPlugin_Poll`), filled polygons | `mps_udp` |
| A small mission-planning tool: dialogs + picks + data + calculations; a `<select>` choosing what `addPoint` adds (IFR / VFR / VFR mandatory waypoint, airport, heliport); hides app buttons (`hideStandardButtons`) | `mps` (`mps_wasm`) |
| A drawing around the aircraft or a tapped place, settings, a dialog, a group; a WebAssembly twin made with `#define`s | `range_rings` (`range_rings_wasm`), written from this guide alone; hides the bearing button |

A WebAssembly-only twin of a native plugin is a tiny file that `#include`s the native `.c` (so one source serves both)
with its own manifest and id. Give it its own title and colour too, or the two look the same in the app's lists and on
the map when both are installed: in the native `.c` write `#ifndef MY_TITLE` / `#define MY_TITLE "..."` / `#endif` and
use `MY_TITLE` in the Setup JSON; the twin `#define`s its own before the `#include`:

```c
/* my_plugin_wasm.c */
#define MY_TITLE "My plugin (wasm)"
#define MY_COLOR "#ffab00"
#include "../my_plugin/my_plugin.c"
```

---

## 10. Delivery to devices (tell the user)

- **Windows:** install the `.skyplugin`; the native DLL runs.
- **Android:** Google Play does not allow an app to load native code it did not get from Play. So:
  - a WebAssembly module installs from a `.skyplugin` in every build: the easiest way onto phones and tablets;
  - a native `.so` can be packed into the organization's SkyTouch Enterprise build (the scripts write that form in
    `out\bundled`: `<abi>\libskyplugin_<name>.so` + `<id>.json`);
  - side-loaded / managed (MDM) Enterprise builds can install native libraries from a file too.
- **iOS:** WebAssembly only.
- A library for another processor is refused with the reason.

---

## 11. Checklist before you report

Source:
- [ ] `SkyPlugin_ApiVersion` returns `SKYPLUGIN_API_VERSION`; manifest `apiVersion` is 4.
- [ ] All six required functions exported with `SKYPLUGIN_EXPORT` / `SKYPLUGIN_CALL`; C linkage (C++: `extern "C"`).
- [ ] Every returned pointer is static / plugin-owned and stays valid until the next call of the same function.
- [ ] Every `SkyFrame` value used is checked with `isnan()`.
- [ ] No threads, sleeps, network, file access in WebAssembly, or work over a few ms per call.
- [ ] JSON is valid: test each Setup / SetupUI / command string with a JSON parser (for example
      `python -c "import json,sys; json.loads(sys.argv[1])" '<json>'`), including commands built with `snprintf`
      (print one sample of each to check). Text from the pilot or data is escaped.
- [ ] No `nan` / `inf` printed into JSON; decimals use a dot; buffers sized for the largest answer and `snprintf`
      results checked.
- [ ] Setting keys, button names and drawing names match `[A-Za-z0-9_.-]{1,40}` and are unique; labels <= 24 chars.
- [ ] At most 10,000 points an answer, 20 commands an answer, 10 side menu items.
- [ ] Commands returned only from `UIButtonPressed` / `PickOnMap` (`Poll`: `draw` / `toast` only); buttons act on `SKYPLUGIN_EVENT_UP`.
- [ ] `Close` frees what `Init` allocated and clears the host pointer.

Build:
- [ ] Each requested target built without warnings that matter (`-Wall` clean is a good aim).
- [ ] `out\<id>.skyplugin` exists and lists every library built (pack.ps1 prints each with its SHA-256).
- [ ] A new, unique `id`; `version` raised when the plugin changes.

Without SkyTouch to run in, you may still test the logic: compile the `.c` file natively together with a small test
`main()` that fills a `SkyHost` (Log / Toast / GetSetting stubs) and calls Init, Setup, ExecuteFrame with a few
`SkyFrame`s (also with NaN fields), UIButtonPressed with each button name, and prints / parses the JSON returned.
Do not ship that test file in the plugin. A pattern that works (each JSON on its own line, then a script parses them):

```c
/* test.c, saved in the SDK folder (the #include below is relative to it); run there:
   cl /W4 /Iinclude test.c   (MSVC: in a "x64 Native Tools" prompt, or after vcvars64.bat)
   or: gcc / clang -Wall -Iinclude test.c -lm */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "samples/my_plugin/my_plugin.c"           /* the plugin itself, compiled in */

static void Log(const SkyHost* h, int32_t l, const char* t) { (void)h; printf("L %d %s\n", l, t); }
static void Toast(const SkyHost* h, int32_t l, const char* t) { (void)h; printf("T %d %s\n", l, t); }
static const char* Get(const SkyHost* h, const char* k) { (void)h; (void)k; return NULL; }   /* never changed */
static void J(const char* what, const char* s) { printf("J %s %s\n", what, s ? s : "null"); }

int main(void)
{
    SkyHost h = { sizeof(SkyHost), 4, Log, Toast, Get, "" };
    SkyFrame f = { 32.81, 35.04, 1500, NAN, NAN, NAN, 100, 90 };   /* lat lng alt yaw pitch roll speed course */
    int32_t n = -1;
    printf("api %d init %d\n", SkyPlugin_ApiVersion(), SkyPlugin_Init(&h));
    J("setup", SkyPlugin_Setup());
    J("setupui", SkyPlugin_SetupUI());
    SkyPlugin_ExecuteFrame(&f, &n);  printf("F %d\n", n);
    J("button", SkyPlugin_UIButtonPressed("my_button", SKYPLUGIN_EVENT_UP, NULL));
    SkyPlugin_Close();
    return 0;
}
```

```python
# check.py <test.exe>: every "J name json" line must parse, and no NaN may be in it
import json, subprocess, sys
for line in subprocess.run([sys.argv[1]], capture_output=True, text=True).stdout.splitlines():
    if line.startswith('J ') and not line.endswith(' null'):
        name, text = line[2:].split(' ', 1)
        json.loads(text)
        assert 'nan' not in text.lower(), name
print('ok')
```

Call it also with frames full of NaN, at the date line (longitude 179.99), with every button and dialog value,
cancelled picks (`PickOnMap` with NaN) and bad dialog input, and check every point is a number or a line break.

Report what was built, what was tested and how, and what needs the user to try in SkyTouch Enterprise
(Settings / Plugins shows each plugin's state, call times, status line and any Setup JSON warnings; `host->Log` and a
WebAssembly plugin's `printf` go to SkyTouch's log).

---

## 12. Common mistakes

| Mistake | Effect | Fix |
|---|---|---|
| Returning a pointer to a local array or `char buf[]` | garbage drawn, crash | `static` buffers |
| Computing with a NaN course or altitude | NaN points, nothing drawn | `isnan()` checks, a fallback (heading, or nothing) |
| `printf("%f", nan)` into JSON | the whole command is refused | write `null` or leave the point out |
| Acting on both DOWN and UP | the action happens twice | act on UP (DOWN only for press-and-hold) |
| Heavy work in ExecuteFrame (big loops, I/O) | "not responding", plugin stopped | precompute in Init or on a button; keep frames under 5 ms |
| Commands returned from ExecuteFrame | impossible: it returns points | issue commands from UIButtonPressed / PickOnMap |
| Reusing a sample's `id` | replaces the sample in the app | a new reverse-domain id |
| Pilot text pasted into JSON or dialog HTML unescaped | broken command, or HTML injection | escape `"` `\` for JSON, `< > & '` `"` for HTML |
| Magnetic course given where TRUE is wanted | wrong direction (the variation, often 5-15 deg) | courses / headings to the app are TRUE |
| Metres used as feet | wrong heights | feet everywhere |
| Assuming `dataFolder` in WebAssembly | empty string, file calls fail | `openFiles` + `readFile` for the pilot's files; settings for small values |
| Splitting a `readFile` text into lines without keeping the last, unfinished one | a line cut in two at every piece | keep the rest, put it before the next piece |
| `hideStandardButtons` typed as a number, or a `%` left in a SetupUI string given to `snprintf` | the wrong buttons hidden, or broken JSON = no buttons | the `SkySideButton` names ORed; `%%` in the text |
| Forgetting the plugin in a script's `SAMPLES=` or `CMakeLists.txt` | that target not built / not packed | add it to each |
