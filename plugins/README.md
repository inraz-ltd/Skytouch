# Skytouch plugin SDK (plugin API version 4)

A Skytouch plugin is C / C++ code that Skytouch calls with the aircraft's position, and whose answer (lines of lat / lng /
alt points) it draws on the map; it can also add buttons to the map's side menu. The same source builds three ways:
- **Windows** native library (`plugin.dll`, x64), **Android** native library (`libplugin.so`, ARM64 / x86_64);
- **WebAssembly** module (`plugin.wasm`): runs on every platform (iOS too), sandboxed, in the app's web view.

**Let an AI agent write it:** everything an AI coding agent needs to write a plugin is in one file,
`AI_AGENT_GUIDE.md`, also at **<https://skytouch.app/assets/skytouch-plugin-ai-agent-guide.md>**. Give the agent that link (or the file) and this folder, and
say what the plugin should do. `samples/range_rings` was written from that guide alone.

The same subjects on the SkyTouch site: [Plugin developers](https://skytouch.app/plugin-developers),
[the functions](https://skytouch.app/plugin-api), [the JSON](https://skytouch.app/plugin-setup-json),
[build and package](https://skytouch.app/plugin-build). Every plugin here ready to install:
[Community](https://skytouch.app/community); how to add yours: `CONTRIBUTING.md`.

**Licence:** MIT (`LICENSE`): free to use, change, reuse and sell, in open or closed products; keep the licence text with it. It comes as
it is, without any warranty, and the authors are not liable for anything that comes of using it. A plugin you write with it is yours.

**In this file:** [Folder tree](#folder-tree) | [Samples](#samples) | [Which sample to start from](#which-sample-to-start-from) |
[The libraries](#the-libraries) | [The source code in detail](#the-source-code-in-detail) |
[Create a new plugin](#create-a-new-plugin) | [The functions](#the-functions) | [Setup JSON](#setup-json) |
[SetupUI JSON](#setupui-json-optional) | [Package](#package-skyplugin) | [Build on Windows](#build-on-windows) |
[Android](#build-for-android) | [WebAssembly](#build-as-webassembly)

## Folder tree

```
PluginSDK/
+-- README.md                    this file
+-- AI_AGENT_GUIDE.md            everything an AI coding agent needs, in one file (a copy, made by the website's build)
+-- AGENTS.md                    what an AI agent reads first
+-- CONTRIBUTING.md              sharing your plugin
+-- LICENSE                      MIT
+-- readmeSetupJson.txt          every key of the JSON a plugin gives: Setup, SetupUI, the commands, the route of getRoute
+-- CMakeLists.txt               builds the native libraries (Windows, Android): one line per plugin
+-- build-windows.cmd            MSVC: plugin.dll, then the package
+-- build-android.cmd            NDK: libplugin.so for phones (ARM64) and the emulator (x86_64), then the package
+-- build-wasm.cmd               clang: plugin.wasm, then the package (does not use CMakeLists.txt)
+-- pack.ps1                     makes <id>.skyplugin from a folder that has a manifest.json (the build scripts call it)
|
+-- include/
|   +-- skytouch_plugin.h        THE INTERFACE: the functions, structures and rules. The only file a plugin must include
+-- src/
|   +-- skytouch_wasm.c          added by build-wasm.cmd to a WebAssembly plugin: joins the interface to the web view
|
+-- samples/                     a folder per sample: <name>/<name>.c + manifest.json, and images/ when it draws pictures
|   +-- sample_ahead/            drawing from the aircraft's position; settings; a status line
|   +-- trapezoid_llha/          a fixed area; a curtain in 3D; side menu buttons and a group
|   +-- trapezoid_llha_wasm/     the same, only as WebAssembly
|   +-- commands_demo/           a button for every command
|   |   +-- images/tower.svg     the picture of its symbols
|   +-- draw_shapes/             the draw command: symbols, areas, tracks, dots, labels
|   |   +-- images/tower.svg
|   +-- message_box/             the messageBox command
|   +-- dialog_box/              the dialogBox / closeDialog commands: a form in your own HTML
|   +-- pick_on_map/             the pickOnMap command: the pilot taps places
|   |   +-- images/flag.svg
|   +-- show_info/               the showInfo command
|   +-- toast_types/             the toast command
|   +-- set_route/               the setRoute command
|   +-- get_route/               the getRoute command: reading the flight plan
|   +-- add_data/                adding airspaces, NOTAMs, obstacles, airports, waypoints, holdings to SkyTouch
|   +-- add_data_wasm/           the same, only as WebAssembly
|   +-- mps/                     a small mission planning tool: tap, fill in a form, add
|   +-- mps_wasm/                the same, only as WebAssembly
|   +-- mps_udp/                 mps with a network link to a planning station
|   |   +-- mps_udp.c            the plugin
|   |   +-- mps_udp_icd.h        the messages as C structures: include it in the station's program too
|   |   +-- ICD.md               the same messages as tables with byte offsets
|   |   +-- images/              airport, circle, flag, target, tower, vor, warning, waypoint (.svg)
|   |   +-- console/             mps_udp_send.cpp: a C++ test program (a fixed route and polygon, prints the positions);
|   |   |                        build.cmd builds mps_udp_send.exe
|   |   +-- tools/mps_udp_peer.py   a planning station in Python
|   +-- xplane_procedures/       a finished tool: X-Plane procedure files (SIDs, STARs, approaches) into SkyTouch
|   +-- xplane_procedures_wasm/  the same, only as WebAssembly
|   +-- range_rings/             rings, a pinned place, a form: a complete small plugin
|   +-- range_rings_wasm/        the same, only as WebAssembly
|   +-- flight_plan_filing/      filing flight plans over the internet (its own README.md)
|       +-- engine/              shared by its plugins, not a plugin itself
|       |   +-- fpf_engine.h, .c    what a country's plugin gives, and the form, review, sending and record of all of them
|       |   +-- fpf_plan.h          the ICAO flight plan: made from the route, checked, written as an FPL message
|       |   +-- fpf_send.h          HTTPS in the background, an encrypted account, small files (sending: Windows)
|       |   +-- fpf_text.h          a growing text buffer, a JSON reader, escapes for JSON / HTML / XML / URLs
|       +-- fpf_template/        the one to copy for another country or your own server
|       +-- fpf_faa/ fpf_europe/ fpf_australia/ fpf_canada/ fpf_israel/ fpf_autorouter/    one service each
|       +-- tools/fpf_mock_server.py   a stand-in for the services, to try the plugins without an account
|
+-- build/                       MADE BY THE BUILDS (CMake's working files). Safe to delete
+-- out/                         MADE BY THE BUILDS. Safe to delete; build again to get it back
    +-- <id>.skyplugin           THE PACKAGE to install in SkyTouch (Settings / Plugins)
    +-- <name>/                  what went into it: manifest.json, win-x64/, android-arm64/, android-x64/, wasm/, images/
    +-- bundled/                 the form for packing a plugin INTO the app ("Build for Android" below)
```

Each sample's source starts with a comment that says what it does, button by button.

## Samples

**The basics: drawing and buttons**

| Sample | What it does | What it shows you |
|---|---|---|
| `sample_ahead` | a line ahead of the aircraft on its heading, a ring around it | `ExecuteFrame` (the aircraft in, points out), breaking a line, a missing heading, number / switch settings, a status line, great circle math |
| `trapezoid_llha` | a fixed trapezoid around LLHA (Haifa) at 1,500 ft; Circle, Clear, and a Size group (1 / 3 / 5 NM) | a drawing that does not follow the aircraft, 3D view with a curtain under it, side menu buttons and a group |
| `range_rings` | rings around the aircraft or a pinned place, a line to it with distance and bearing, a form for spacing and count | settings + buttons + a map tap + a dialog together; hiding one of SkyTouch's own buttons |

**One command each** (a command is what your plugin answers when the pilot presses something)

| Sample | What it does | What it shows you |
|---|---|---|
| `commands_demo` | a button for each of: symbols, message, dialog, pick, info, toast, route, clear | all the everyday commands in one short file |
| `draw_shapes` | towers with labels, an area, a climbing track, dots, Clear | several named drawings at once, pictures, altitudes, clearing them |
| `message_box` | a question with three buttons, a notice with OK | the answer as an event; a box closed by its X |
| `dialog_box` | a form with text, number, list and checkbox that draws a circle | HTML forms, reading the values, an input left |
| `pick_on_map` | a flag with the terrain height; a line between two taps with its length | taps, two taps in a row, Cancel |
| `show_info` | opens the information page of an airport, waypoint, navaid | names that repeat, names not found |
| `toast_types` | the four kinds of toast; a button that reacts to press and release | DOWN and UP events |
| `set_route` | replaces the route by a route text | the pilot is asked first when there is a route |
| `get_route` | draws every leg with its ETA and shows the totals | positions, times, fuel, wind, altitudes from the nav log |
| `add_data` | areas, a NOTAM, an obstacle, an airport, waypoints, a holding around Frankfurt | objects SkyTouch treats as its own: map, search, profile, alerts, flight plan check; removing them |

**Complete tools**

| Sample | What it does | What it shows you |
|---|---|---|
| `mps` | adds obstacles, danger / prohibited zones and points (IFR waypoint, VFR reporting point, VFR mandatory reporting point, airport, heliport: Add point's Type list) by tapping the map and filling in a form; draws where a target will be in 10 minutes from its heading and Mach number, and adds the target's place as an IFR or VFR waypoint | many taps with Undo and OK, SkyTouch's own position box in a dialog, checking what was typed, hiding standard buttons |
| `mps_udp` | everything `mps` does, and over UDP: receives a route and polygons (colour, fill, an icon and size for each point), sends the aircraft's position | a network link without a thread, `SkyPlugin_Poll` (drawing without a press), a message format with length, version and checksum, a test program and a test station |
| `xplane_procedures` | the pilot chooses X-Plane CIFP files (as many as wanted); each becomes that airport's procedure file in SkyTouch | files in a native AND a WebAssembly plugin: `openFiles`, `readFile` piece by piece, `findPoints`, `saveProcedures`; a long job done in steps with a progress line and Stop; a report of what was left out and why |
| `flight_plan_filing` | makes an ICAO flight plan from the route, checks it, files it with a service | HTTPS in the background, an encrypted account, a review before sending, one engine for many plugins. Sending works in the Windows library only |

The `..._wasm` samples are the same sources built only as WebAssembly under another id, so both can run side by side.

## Which sample to start from

**Not sure? Start from `range_rings`.** It is short (255 lines) and has one of nearly everything: settings, a drawing that follows the
aircraft, buttons, a group, a map tap, a dialog and a status line. Delete what you do not need.

| You want to | Start from | Add from |
|---|---|---|
| draw something around or ahead of the aircraft | `sample_ahead` | `range_rings` |
| show a fixed area, border or training zone | `trapezoid_llha` | `draw_shapes` (labels, pictures) |
| show your own points with pictures | `draw_shapes` | `add_data` (to make them searchable) |
| ask the pilot for values | `dialog_box` | `range_rings` |
| let the pilot tap places or draw an area | `mps` | `pick_on_map` |
| calculate something from the flight plan (times, fuel, a report) | `get_route` | `message_box` |
| build or change a route | `set_route` | `get_route` |
| add your own airspaces, obstacles, airfields, NOTAMs | `add_data` | `mps` (typed by the pilot) |
| read files the pilot chooses | `xplane_procedures` | |
| bring your own SIDs, STARs and approaches | `xplane_procedures` | its `WriteLeg` for the file format |
| receive data from another program or device on the network | `mps_udp` | `mps_udp/console` to test it |
| send the aircraft's position to another system | `mps_udp` | |
| talk to a web service (HTTPS, an account) | `flight_plan_filing/fpf_template` | `engine/fpf_send.h` |
| file flight plans in another country | `flight_plan_filing/fpf_template` | its `README.md` |
| run on iOS, or on Android from Google Play | any sample but `mps_udp`, built as WebAssembly | `range_rings_wasm` |

A WebAssembly plugin has no network and no folder of its own; a plugin that needs them must be a native library. Files the pilot
chooses (`openFiles`, `readFile`) it can read like a native one.

## The libraries

What a build makes. Each is ONE file with your code in it; SkyTouch loads it and calls the functions of `skytouch_plugin.h`.

| Library | For | Made by | What it is linked with |
|---|---|---|---|
| `win-x64/plugin.dll` | Windows | `build-windows.cmd` (MSVC) | the C runtime, statically (`/MT`): the user installs nothing. Windows' own libraries when you ask for them: `ws2_32` (UDP / TCP), `winhttp` (HTTPS), `crypt32`, `bcrypt` |
| `android-arm64/libplugin.so` | phones and tablets | `build-android.cmd` (NDK) | `libm` and Android's C library, already on the device |
| `android-x64/libplugin.so` | the emulator | the same | the same |
| `wasm/plugin.wasm` | every platform, iOS too | `build-wasm.cmd` (clang) | the WASI C library, statically, and `src/skytouch_wasm.c` |

- There is **no SkyTouch library to link with**. The header has declarations only; the app hands your plugin its services as
  function pointers (`SkyHost`) in `SkyPlugin_Init`.
- Nothing else of your code is visible outside: only the functions marked `SKYPLUGIN_EXPORT` (`CMAKE_C_VISIBILITY_PRESET hidden`).
- One package may hold all of them. SkyTouch takes the native library of the device where native plugins are allowed, else the
  WebAssembly module.
- You may link other static libraries. A second DLL / .so is not packed: `pack.ps1` takes only the files the manifest names.

## The source code in detail

### include/skytouch_plugin.h

- **`SKYPLUGIN_API_VERSION`** (4): your plugin answers it from `SkyPlugin_ApiVersion`; another number and it is not loaded.
- **`SKYPLUGIN_EXPORT` / `SKYPLUGIN_CALL`**: write both on every function SkyTouch calls (they make it visible, and set the calling
  convention). In C++ the header gives the functions C names itself.
- **`SkyFrame`**: the aircraft, given to `ExecuteFrame`. **`SkyPoint`**: a point you give back.
- **`SkyPluginEvent`**: what happened in `UIButtonPressed` (DOWN, UP, BLUR, CLOSED, ROUTE, and FILES, FILE, POINTS, SAVED: the
  answers to the commands about files). **`SkyPluginLevel`**: info / warning / error.
- **`SkySideButton`**: flags for SkyTouch's own side menu buttons you want hidden while your plugin runs.
- **`SkyHost`**: `Log`, `Toast`, `GetSetting`, `dataFolder`. Keep the pointer from `Init`.
- The comment at its top holds the rules on units, threads, memory and time. Read it once: most plugin faults break one of them.

### src/skytouch_wasm.c

A WebAssembly module can call only what the page gives it. This file makes a `SkyHost` whose functions call the page (`log`, `toast`,
`get_setting`), starts your plugin with it (`SkyWasm_Init`), and lends the page memory for the texts it passes in (`SkyWasm_Alloc`,
`SkyWasm_Free`). You never call it or change it.

### How a plugin's source is built up

All samples have the same order. `samples/sample_ahead/sample_ahead.c`, from the top:

1. **Its data**: `static` variables: the `host` pointer, the settings with their defaults, the array of points it returns. Static, because
   what you return must stay valid until the next call.
2. **`ReadSetting`**: one setting from its text, with its limits checked. Used by both `Init` and `SetSetting`.
3. **Its own math**: `Destination` (a point at a bearing and distance), `BearingDeg`, `DistanceNM`.
4. **`SkyPlugin_ApiVersion`, `Init`, `GetVersion`**: keep `host`, read the settings, answer 0.
5. **`SkyPlugin_Setup`**: one JSON text: the name, how it is drawn, how often it wants the position, its settings.
6. **`SkyPlugin_ExecuteFrame`**: called for the aircraft's positions. Fills the array, sets `*count`, returns it. A point with
   `latDeg` = NaN ends a line.
7. **`SkyPlugin_SetSetting`, `GetStatus`**: a changed setting; the line shown under the plugin's name.
8. **`SkyPlugin_Close`**: let go of everything.

A plugin with buttons also has `SkyPlugin_SetupUI` (the buttons, JSON) and `SkyPlugin_UIButtonPressed`: a list of `strcmp(name, ...)`,
each answering a command as a JSON text. `SkyPlugin_PickOnMap` gets the tapped place.

### Code worth copying

There is no JSON or math library here on purpose: each sample is one file. Take these functions as they are:

| You need | Function | In |
|---|---|---|
| a point at a bearing and distance, bearing, distance | `Destination`, `BearingDeg`, `DistanceNM` | `sample_ahead.c` |
| a value from a dialog's JSON | `JsonText`, `JsonNumber` | `mps.c` |
| typed text made safe for JSON / HTML; an ident; a valid place | `CleanText`, `CleanIdent`, `ValidPlace` | `mps.c` |
| the speed of sound at an altitude (Mach to knots) | `SpeedOfSound` | `mps.c` |
| a text put together piece by piece without overflow | `Text`, `Add` | `mps_udp.c` |
| a UDP socket on Windows and Android, non-blocking | `OpenSocket`, `ServiceLink` | `mps_udp.c` |
| a CRC-32 | `MpsCrc32` | `mps_udp_icd.h` |
| a real JSON reader, escapes | | `flight_plan_filing/engine/fpf_text.h` |
| HTTPS in the background, an encrypted account | `HttpStart`, `HttpTake` | `flight_plan_filing/engine/fpf_send.h` |

### The larger samples

- **`mps.c`**: helpers, then a part per thing it adds (obstacle, point, zone, target): each has a function that makes its dialog and
  one that takes the values and answers the commands. `UIButtonPressed` and `PickOnMap` at the end only choose between them.
- **`mps_udp.c`**: `#include`s `mps.c` with its interface functions renamed (`Mps_...`) and passes on what it does not handle itself.
  Then: the socket, sending (`Send`, `SendAircraft`), the messages received (`TakeRoute`, `TakePolygon`, `TakeDatagram`), their
  drawings, the route dialog, the settings. `SkyPlugin_Poll` runs it all 10 times a second and never waits.
- **`flight_plan_filing`**: a country's file is one `FpfAdapter` structure between `#include "../engine/fpf_engine.h"` and
  `#include "../engine/fpf_engine.c"`. The engine holds the interface functions.

### How SkyTouch runs a plugin

In SkyTouch's own source (not in this folder), `Skytouch/Plugins/`: `PluginManager.cs` installs, turns on and off; `PluginRunner.cs` gives each native plugin one thread, and makes
every call on it; `NativePlugin.cs` loads the library; `PluginCommands.cs` checks every command before anything is shown;
`PluginData.cs` turns added data into SkyTouch objects. On the page: `wwwroot/src/drawers/pluginlayer.js` draws,
`wwwroot/src/plugins/plugincommands.js` runs the commands, `wasmhost.js` / `wasmworker.js` run WebAssembly plugins.

## Create a new plugin

Two ways. **A** is the quickest and uses the build scripts here. **B** is for a plugin that lives in its own folder or repository.

In both, use one name of small letters, digits and `_` (here `my_plugin`) for the folder and the source file.

### A. In this SDK

1. **Copy a sample's folder.** Pick it from the table above; here `range_rings`:
   ```
   xcopy /e /i samples\range_rings samples\my_plugin
   ren samples\my_plugin\range_rings.c my_plugin.c
   ```
   Copy the whole folder: the source, `manifest.json`, and `images\` if it has one. The source must be called
   `<folder name>.c`: the build looks for that.

2. **Change `samples\my_plugin\manifest.json`**
   - `id`: your own, for example `com.yourcompany.myplugin`. SkyTouch tells plugins apart by it: with a sample's id yours would replace
     the sample. Never change it later: settings and data belong to it.
   - `name`, `publisher`, `version`, `description`: shown in SkyTouch.
   - `keywords` (optional): the words the search in Settings / Plugins finds it by.
   - `apiVersion`: leave 4. `binaries`: leave it; what you do not build is left out of the package by itself.

3. **Change `samples\my_plugin\my_plugin.c`**: the comment at the top, the version in `SkyPlugin_GetVersion`, the `title` and `layer` in
   `SkyPlugin_Setup`, the buttons in `SkyPlugin_SetupUI`; then your own work.

4. **Add one line to `CMakeLists.txt`**, after the other `skytouch_plugin(...)` lines:
   ```cmake
   skytouch_plugin(my_plugin)
   ```
   That makes a target `my_plugin` from `samples/my_plugin/my_plugin.c`. Only if you need them, below it:
   ```cmake
   target_sources(my_plugin PRIVATE samples/my_plugin/more.c)      # another source file
   if (WIN32)
       target_link_libraries(my_plugin PRIVATE ws2_32)             # a Windows library: here sockets
   endif()
   ```
   A folder deeper under `samples`: `skytouch_plugin(my_plugin group/my_plugin)`.
   (`build-wasm.cmd` does not read this file and compiles only `my_plugin.c`: `#include` the other sources there if you want
   WebAssembly too.)

5. **Build it**, with its name after the script. Each script packs what is built so far; run them one after another:
   ```
   build-windows.cmd my_plugin
   build-android.cmd my_plugin
   build-wasm.cmd my_plugin
   ```
   The result is `out\com.yourcompany.myplugin.skyplugin`. To have it built with all the others, add the name to the `SAMPLES` line of
   each script.

6. **Install and try it**: SkyTouch, Settings / Plugins / Install plugin..., choose the file, turn it on. After every change: build,
   install the same file again (it replaces the old one and keeps the settings).

7. **It does not work?** Look under the plugin's name in Settings / Plugins: it shows why a plugin did not start and every JSON key it
   did not understand. A line of your own: `host->Log(host, SKYPLUGIN_INFO, "text")` (the app's debug output) or the status line of
   `SkyPlugin_GetStatus`.

### B. In its own folder

1. **Make the folder** and copy four things from this SDK into it:
   ```
   my_plugin/
   +-- CMakeLists.txt             new: below
   +-- manifest.json              from a sample, changed as in step A 2
   +-- my_plugin.c                from the same sample, renamed
   +-- images/                    only if the sample has it
   +-- sdk/
       +-- skytouch_plugin.h      from include/
       +-- skytouch_wasm.c        from src/      (only for WebAssembly)
       +-- pack.ps1
   ```

2. **Write `CMakeLists.txt`.** This one builds Windows and Android, and puts everything into `package/`, ready to be packed:
   ```cmake
   cmake_minimum_required(VERSION 3.20)
   project(my_plugin C CXX)                        # CXX: only needed when you have .cpp files

   set(CMAKE_C_STANDARD 99)
   set(CMAKE_CXX_STANDARD 17)
   set(CMAKE_C_VISIBILITY_PRESET hidden)           # only the SKYPLUGIN_EXPORT functions are visible
   set(CMAKE_CXX_VISIBILITY_PRESET hidden)
   if (MSVC)
       add_compile_options(/utf-8)
       # the C runtime inside the DLL: the user needs no Visual C++ redistributable
       set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
   endif()

   add_library(my_plugin SHARED my_plugin.c)       # more sources: my_plugin.c other.c parser.cpp
   target_include_directories(my_plugin PRIVATE sdk)

   # the folder names SkyTouch's manifest uses, and the start of the library's file name
   set(prefix lib)
   if (WIN32)
       set(platform win-x64)
       set(prefix "")
       # target_link_libraries(my_plugin PRIVATE ws2_32)     # sockets, if you use them
   elseif (ANDROID_ABI STREQUAL "arm64-v8a")
       set(platform android-arm64)
   else()
       set(platform android-x64)
   endif()
   if (NOT WIN32)
       target_link_libraries(my_plugin PRIVATE m)
   endif()

   # package/<platform>/plugin.dll or libplugin.so, as the manifest names them
   set(out ${CMAKE_SOURCE_DIR}/package)
   set_target_properties(my_plugin PROPERTIES OUTPUT_NAME plugin PREFIX "${prefix}"
       RUNTIME_OUTPUT_DIRECTORY ${out}/${platform}
       LIBRARY_OUTPUT_DIRECTORY ${out}/${platform}
       ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
   configure_file(manifest.json ${out}/manifest.json COPYONLY)
   if (EXISTS ${CMAKE_SOURCE_DIR}/images)
       file(COPY images DESTINATION ${out})
   endif()
   ```
   What must not change: the output is called `plugin` (`plugin.dll`, `libplugin.so`), because `manifest.json` says so, and it is
   `SHARED`.

3. **Build and pack**, in "x64 Native Tools Command Prompt for VS":
   ```
   cmake -S . -B build\win-x64 -G Ninja -DCMAKE_BUILD_TYPE=Release
   cmake --build build\win-x64
   powershell -ExecutionPolicy Bypass -File sdk\pack.ps1 -Folder package
   ```
   The package `<id>.skyplugin` is made beside `package\`. For Android, before packing (`ANDROID_NDK_ROOT` = your NDK's folder):
   ```
   cmake -S . -B build\arm64 -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE="%ANDROID_NDK_ROOT%\build\cmake\android.toolchain.cmake" -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-35
   cmake --build build\arm64
   ```
   For WebAssembly, take the clang command out of `build-wasm.cmd` and write the module to `package\wasm\plugin.wasm`.

4. **Install it** as in steps A 6 and 7.

**C++:** use way B: name the source `.cpp` and list it in `add_library`. Catch every exception inside your functions: none may reach SkyTouch. `build-wasm.cmd` builds C only.

### Before you give it to others

- The version is the same in `manifest.json` and `SkyPlugin_GetVersion`; raise both with every release.
- Every value that may be missing (`NaN`) is checked, and every text typed by the pilot or received from outside is cleaned before it goes
  into JSON or HTML.
- No call takes long (aim under 5 ms); nothing waits for a network or a file.
- It was turned off and on again, and tried without a GPS position and without a route.

## The functions

Export these with C names (`SKYPLUGIN_EXPORT`, see the header):

| Function | Called | Returns |
|---|---|---|
| `SkyPlugin_ApiVersion()` | first | `SKYPLUGIN_API_VERSION` (4). Another number: the plugin is not loaded |
| `SkyPlugin_Init(const SkyHost* host)` | once | 0 = ok; anything else = the plugin is not used, the number is shown to the user |
| `SkyPlugin_GetVersion()` | once | the plugin's own version text, "1.0.0" |
| `SkyPlugin_Setup()` | once | JSON: the plugin's layer and settings (below, all keys in `readmeSetupJson.txt`) |
| `SkyPlugin_SetupUI()` (optional) | once, after Setup | JSON: buttons for the map's side menu (`readmeSetupJson.txt`) |
| `SkyPlugin_ExecuteFrame(const SkyFrame* frame, &count)` | for the aircraft's positions | the points to draw, `count` of them |
| `SkyPlugin_UIButtonPressed(const char* name, int32_t event, const char* value)` (optional) | a UI event: a side menu button pressed (DOWN) / released (UP), a message box / dialog button, a dialog input left (BLUR, value = its text), a box closed (CLOSED), the route of a `getRoute` (ROUTE, value = its JSON), the answers to `openFiles`, `readFile`, `findPoints`, `saveProcedures` (FILES, FILE, POINTS, SAVED) | a command (JSON) or NULL |
| `SkyPlugin_PickOnMap(const char* name, double lat, double lng, double altFt)` (optional) | the place the pilot tapped for its `pickOnMap` command (NaN = cancelled) | a command or NULL |
| `SkyPlugin_Poll()` (optional, native only) | 10 times a second, also without positions | `draw` / `toast` commands for what the plugin has to show by itself (data it received), or NULL; any other command is left out |
| `SkyPlugin_Close()` | once, last | - |
| `SkyPlugin_SetSetting(key, value)` (optional) | a setting changed | - |
| `SkyPlugin_GetStatus()` (optional) | every 2 s | one line shown under the plugin's name |

- **The aircraft** (`SkyFrame`, valid during the call): `latDeg`, `lngDeg` (WGS84), `altFt` (feet MSL), `yawDeg` (true
  heading), `pitchDeg` (nose up +), `rollDeg` (right wing down +), `speedK` (ground speed, knots), `courseDeg` (true track).
  Missing values are NaN (no attitude source: yaw / pitch / roll; standing still: course).
- **Your points** (`SkyPoint`): `latDeg`, `lngDeg` (WGS84), `altFt` (feet MSL; NaN = not known).
- **Lines:** a point with `latDeg` = NaN ends a line. `count` 0 = nothing to draw. At most 10,000 points.
- **Drawings:** ExecuteFrame's (replaced by each answer; `count` 0 removes it) and those of `draw` commands, each by its
  name. All are shown; a draw command's own style keys replace the Setup layer's.
- **Commands** (plugin API 4, `readmeSetupJson.txt` section 4): UIButtonPressed / PickOnMap answer one command or an array:
  `draw` (polyline, polygon, points, or `symbol` with a picture of the package's `images` folder; labels), `messageBox`,
  `dialogBox` (your HTML, shown as given) / `closeDialog`, `pickOnMap`, `showInfo`, `toast`, `setRoute` (an empty route
  at once, else the pilot is asked), `getRoute` (the route in detail from the nav log, back as `SKYPLUGIN_EVENT_ROUTE`).
  Only as answers to the pilot's own actions, never from ExecuteFrame.
- **Files and procedures** (app versions from 27 December 2026): `openFiles` (the pilot chooses files), `readFile` (their text, up to
  1 MB a piece), `findPoints` (where named fixes and navaids are), `saveProcedures` (an airport's SIDs, STARs and approaches;
  the pilot is asked, SkyTouch checks the text with its own loader). Each answer comes as an event, the next command answers it.
- **Adding to SkyTouch's data:** `addArea` (an airspace of a kind - restricted, danger, prohibited, CTR, TMA ... - or a
  NOTAM, with its points, floor and ceiling, dates and text), `addPoint` (an obstacle with its height, an airport with
  runways and frequencies, a waypoint), `addHolding` (drawn as the holding advisor's), `remove` / `removeAll` by the
  plugin's own name. They become SkyTouch's own objects (map layers, search, information view, routes, profile, alerts,
  the flight plan check, NOTAM lists) while the plugin runs.
- **Where they show:** on the 2D map (flat) with the plugin's "Show on the 2D map" switch, and in the 3D view at their
  altitude with its own switch in the 3D layers list (`layer.show3D` true = on until the user chooses); `layer.curtain3D`
  true hangs a see-through wall under the lines there, `layer.clampToGround` true lays the drawing on the terrain.
- **Threads:** all calls come from one thread (a button press comes between two frames). A frame should take under 5 ms; a call that takes more than 5 s marks the
  plugin "not responding" (no more frames). If the app ends inside one of your calls, your plugin is turned off at the
  next start.
- **Memory:** what you return stays yours and valid until your next call of the same function.
- **Host services** (`SkyHost`): `Log`, `Toast` (at most one shown every 5 s), `GetSetting(key)`, `dataFolder` (yours to
  write, kept over updates). Each takes the `host` pointer first.

## Setup JSON

```json
{
  "title": "Line ahead",
  "layer": { "name": "Line ahead", "kind": "polyline", "color": "#00e5ff", "widthPx": 3 },
  "maxRateHz": 10,
  "settings": [
    { "key": "rangeNM", "label": "Line length", "type": "number", "min": 1, "max": 50, "step": 1, "unit": "NM", "default": 5 },
    { "key": "ring", "label": "Ring around the aircraft", "type": "bool", "default": true },
    { "key": "mode", "label": "Mode", "type": "select", "options": ["Fast", "Accurate"], "default": "Fast", "help": "..." }
  ]
}
```
- `layer.kind`: `polyline`, `points`, `polygon` (closed; `"filled": true` fills it, `fillOpacity` 0.05-1) or `symbol` (a
  picture, `image` and `sizePx`). `color` `#rrggbb`, `widthPx` 1-20.
- `maxRateHz`: how often you want frames, at most 30.
- `settings`: `bool`, `number`, `text`, `select`. Up to 50; `key` = letters, digits, `.`, `_`, `-`. Values reach you as
  text: `"true"` / `"false"`, numbers like `"10"` or `"2.5"`. Shown in Skytouch Settings / Plugins.
- Anything not understood is left out and listed under the plugin in Settings.
- Every key, its values and limits: `readmeSetupJson.txt`.

## SetupUI JSON (optional)

```json
{ "buttons": [ { "name": "circle", "label": "Circle", "title": "A 3 NM circle around LLHA" },
               { "name": "clear", "label": "Clear" },
               { "name": "zones", "label": "Zones", "buttons": [ { "name": "zone.a", "label": "Zone A" },
                                                               { "name": "zone.b", "label": "Zone B" } ] } ] }
```
- A button per item in the map's side menu while the plugin runs; a press calls `SkyPlugin_UIButtonPressed(name, SKYPLUGIN_EVENT_DOWN, NULL)`, the
  release `SKYPLUGIN_EVENT_UP`; each may answer a command.
- `name` 1-40 letters, digits, `.`, `_`, `-`; `label` at most 24 characters; `icon` (optional) a `data:image/png;base64` or
  `data:image/svg+xml` URL instead of the text. At most 10 buttons and groups.
- A GROUP = an item with its own `buttons` list (at most 10, no group inside a group): one side menu button that opens
  its buttons beside the menu. Its buttons are pressed as plain ones; the group's own button gives the plugin nothing.
  Every name (groups' too) is different.

## Package (.skyplugin)

A zip with `manifest.json` at its root, the libraries it names and an optional `images` folder (the pictures of its symbols:
png, svg, jpg, at most 256 KB each; `pack.ps1` packs `images\*`, and with `-Bundled` writes them as `<id>@<name>` beside the
packed-in manifest - Skytouch.csproj packs those in too):
```json
{
  "id": "com.example.myplugin", "name": "My plugin", "publisher": "Example", "version": "1.0.0", "apiVersion": 4,
  "description": "One line for the user.",
  "keywords": ["survey", "photo lines", "grid"],
  "binaries": { "win-x64": "win-x64/plugin.dll", "android-arm64": "android-arm64/libplugin.so", "wasm": "wasm/plugin.wasm" }
}
```
`keywords` (optional): what the search in Settings / Plugins finds the plugin by, with its name; at most 30 texts of at most 40
characters. Without them the search looks in the name and the description. Put there what a pilot would type that the name does
not say. App versions before 27 December 2026 ignore the key.

Keys of `binaries`: `win-x64`, `win-arm64`, `android-arm64`, `android-x64`, `wasm`. `id` = 3-80 letters, digits, `.`, `_`, `-`.
The app runs the native library of its device when native plugins are allowed there, else the WebAssembly module.

Install it in Skytouch: Settings / Plugins / Install plugin... A plugin is off after install. Installing the same
id again replaces it (its settings and data folder are kept).

## Build on Windows

Run `build-windows.cmd` (needs Visual Studio with "Desktop development with C++"). The C runtime is linked statically, so the
DLL needs nothing but Windows.

## Build for Android

Run `build-android.cmd` (needs the Android NDK - Android SDK Manager, "NDK (Side by side)", or `ANDROID_NDK_ROOT` - and CMake +
Ninja, taken from Visual Studio). It builds `arm64-v8a` (phones) and `x86_64` (emulator) for Android 15+ (API 35), then:
- `out\<sample>\android-arm64\libplugin.so`, `android-x64\...` - packed into the same `.skyplugin` as the Windows DLL
  (`pack.ps1` packs the libraries that exist);
- `out\bundled\<abi>\libskyplugin_<sample>.so` + `<id>.json` - the form for packing a plugin INTO the
  Android app (below).

Two ways onto a phone:
- **Packed into the app** (any build, Google Play too): put `<abi>\libskyplugin_<name>.so` (a name no other library of the app
  has) and `<id>.json` (its manifest, `"binaries"` naming that file for `android-arm64` / `android-x64`) into
  `Skytouch\Plugins\Bundled`, or build the app with `-p:SkytouchBundledPluginsDir=<folder>`. It shows "packed into the app" and
  can not be removed. After removing bundled plugins, delete `obj\<cfg>\<tfm>\<rid>\assets\plugins` and
  `android\bin\packaged_resources` there (or build twice, or clean): the Android build packs the old copies once more.
- **Installed from a .skyplugin file**: native libraries only in builds made with `-p:SkytouchAllowPluginInstall=true`
  (side-loaded / managed builds): Google Play does not allow an app to load native code it did not get from Play. A
  WebAssembly module can be installed in every build: ship one in your package.

A library for another processor is refused with the reason ("built for x86-64, this device needs ARM64").

## Build as WebAssembly

Run `build-wasm.cmd`. It needs a clang with the WebAssembly target (the Android NDK's is found by itself; or `WASI_CLANG`) and
the WASI C library: wasi-sdk's `wasi-sysroot-*` and `libclang_rt-*` from https://github.com/WebAssembly/wasi-sdk/releases,
unpacked into `C:\tools\wasi-sdk-34` (or `WASI_SDK_ROOT`). Your plugin source + `src/skytouch_wasm.c` ->
`out\<sample>\wasm\plugin.wasm` (sample_ahead: 47 KB, trapezoid_llha: 19 KB, trapezoid_llha_wasm: 19 KB, commands_demo: 49 KB), packed with the other libraries, and `out\bundled\<id>.wasm` +
`<id>.json` for packing into the app (copy them into `Skytouch\Plugins\Bundled`: every platform).

What a WebAssembly plugin can and can not do:
- the same functions and rules as a native one; the C library works (math, `malloc`, `snprintf`; `printf` goes to the log);
- no files (`dataFolder` is ""), no network, no threads; the module may import only the host's functions;
- each plugin runs in its own worker: a call that does not return in 5 s ends the plugin (it is stopped, not only marked),
  a trap ends only that plugin, more than 256 MB of memory ends it.
