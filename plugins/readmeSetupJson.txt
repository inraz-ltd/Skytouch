Skytouch plugins: the JSON of SkyPlugin_Setup, SkyPlugin_SetupUI and the commands (plugin API version 4)
========================================================================================================

Both functions return one UTF-8 JSON object (a C string the plugin keeps valid until its next call of the same function,
or Close). The app reads it once, after Init. It is checked: a key the app does not know is ignored, a bad value is
left out or set to its default, and every such case is listed as a warning in Settings / Plugins (and the app's log).
A plugin never fails because of its Setup JSON: at worst it runs with the defaults.

Keys are case sensitive. Numbers are JSON numbers (not strings).


1. SkyPlugin_Setup  (required)
------------------------------

{
  "title": "Ahead of the aircraft",
  "layer": {
    "name": "Ahead line",
    "kind": "polyline",
    "color": "#00e5ff",
    "widthPx": 3,
    "show3D": false,
    "curtain3D": false,
    "clampToGround": false
  },
  "maxRateHz": 10,
  "settings": [
    { "key": "distanceNM", "label": "Line length", "type": "number", "min": 1, "max": 50, "step": 1, "unit": "NM",
      "default": 10, "help": "How far ahead the line goes" },
    { "key": "showTicks", "label": "Ticks every NM", "type": "bool", "default": true },
    { "key": "mode", "label": "Direction", "type": "select", "options": ["heading", "track"], "default": "heading" },
    { "key": "note", "label": "Label", "type": "text", "default": "" }
  ]
}

Top level keys

  title       string   The plugin's name in the app's lists (Settings / Plugins, the map layer menu).
                       Default: the manifest's "name".

  layer       object   How the plugin's points are drawn on the map (ExecuteFrame's drawing, and the base of every
                       "draw" command's: its own fields replace these).
                       Default: every field's default below.

  maxRateHz   number   At most this many ExecuteFrame calls a second. 0.2 .. 30 (a value outside is clamped).
                       Default: 10. The app calls less often when the GPS gives fewer positions; only the newest
                       position is given (a slow plugin never gets a queue of old ones).

  settings    array    The plugin's settings, shown under it in Settings / Plugins. At most 50 (the rest are left
                       out). Default: none.

"layer" keys

  name        string   The item's name in the map's layer menu (group "Plugins"). Default: the title.

  kind        string   "polyline"  each line of points (see "Lines" below) drawn as a line          (default)
                       "polygon"   each line drawn closed (the last point joined to the first)
                       "points"    each point drawn as a dot (its size = 2 x widthPx, at least 4 px)
                       "symbol"    each point drawn as the picture "image" (sizePx square); without an image a dot
                       Another value: a warning, drawn as a polyline.

  image       string   "symbol" only: a file of the package's images folder ("tower.png": png, svg or jpg, at most
                       256 KB, name of A-Z a-z 0-9 _ . -) or a "data:image/png;base64,...", "data:image/jpeg;base64,..."
                       or "data:image/svg+xml..." URL of at most 300000 characters.

  sizePx      number   "symbol" only: the picture's size on the screen, 8 .. 128 (clamped). Default 24.

  color       string   "#rrggbb" (6 hexadecimal digits, no alpha). Default "#00e5ff". Another form: a warning, default.

  widthPx     number   The line width in screen pixels, 1 .. 20 (clamped). Default 3.

  filled      bool     "polygon" only: its inside is filled with the color. Default false (the outline).

  fillOpacity number   With "filled": 0.05 .. 1 (clamped). Default 0.35. In the 3D view the fill is at the points' altitudes;
                       a point without one: the whole fill on the ground.

  show3D      bool     The plugin's switch in the 3D view's layers list ("Plugins") starts on. The user's own choice
                       there is kept and wins. Default false (off in 3D until the user turns it on).

  curtain3D   bool     The 3D view only: a see-through wall in the layer color hangs under every line, from the line
                       down to sea level (the terrain hides the part under the ground) - shows how high a drawing is
                       over the ground. A "polygon" gets a closed wall; "points" get none. Default false.

  clampToGround bool   The 3D view only: the drawing lies ON the terrain whatever its altitudes - lines draped over
                       the hills and valleys (as an area on a map), points at the ground height. No curtain then
                       (curtain3D is ignored). For areas and tracks on the ground. Default false (drawn at altFt).

"settings" items

  key         string   REQUIRED. The name the plugin reads (SkyHost GetSetting, SkyPlugin_SetSetting).
                       1 .. 40 characters of A-Z a-z 0-9 _ . -   A key that is not valid, or used twice, is left out.

  label       string   The text shown beside the control. Default: the key.

  type        string   "text"    a text box                                                         (default)
                       "number"  a number box (min / max / step / unit apply)
                       "bool"    a switch; the plugin gets "true" / "false"
                       "select"  a list of "options"; the plugin gets the chosen option's text
                       Another value: the setting is left out.

  min         number   "number" only: the smallest value the control offers.
  max         number   "number" only: the largest value.
  step        number   "number" only: the step of the control's arrows.
  unit        string   "number" only: shown after the box ("NM", "ft", "s").

  options     array    "select" only, REQUIRED there: the choices (strings; numbers are turned into their text).
                       A select without options is left out.

  default     any      The value until the user changes it: a string, a number or true / false. The plugin gets it
                       as text: true -> "true", 12.5 -> "12.5" (invariant: a dot, never a comma).

  help        string   One line shown under the control.

How the plugin gets its settings

  - Every value is TEXT (UTF-8). A number "12.5", a switch "true" / "false".
  - SkyHost.GetSetting(host, key) answers the user's saved value, or NULL when the user never changed it (then use
    your default). The answer is valid until the next GetSetting call: copy it.
  - SkyPlugin_SetSetting(key, value) (optional export) is called on the plugin's thread when the user changes one,
    between two frames. Without it, read GetSetting when you need the value.
  - The values are kept by the app (config.json), per plugin, over app restarts and plugin updates.


2. SkyPlugin_SetupUI  (optional)
--------------------------------

Buttons the plugin adds to the map's side menu (the menu that opens from the arrow at the left of the map). They are
shown while the plugin runs. A press calls SkyPlugin_UIButtonPressed(name, SKYPLUGIN_EVENT_DOWN, NULL) on the plugin's
thread, before its next frame, its release (SKYPLUGIN_EVENT_UP); each may answer a command (section 4).

{
  "hideStandardButtons": 516,
  "buttons": [
    { "name": "circle", "label": "Circle", "title": "A 3 NM circle around LLHA" },
    { "name": "clear",  "label": "Clear",  "title": "Remove the circle" },
    { "name": "mark",   "label": "Mark",   "icon": "data:image/svg+xml;utf8,<svg ...>...</svg>" },
    { "name": "zones",  "label": "Zones",  "title": "Draw a zone",
      "buttons": [
        { "name": "zone.a", "label": "Zone A" },
        { "name": "zone.b", "label": "Zone B" },
        { "name": "zone.clear", "label": "Clear" }
      ] }
  ]
}

A GROUP is an item of "buttons" that has a "buttons" list of its own. It is ONE button in the side menu (with a small
corner mark); a press opens its buttons in a panel beside it (right of the menu, or under it when the menu is a row).
A press on one of them is given to the plugin as any other button (DOWN, UP with that button's name) and closes the
panel; it also closes by the group's button again, a press elsewhere, or Escape. The group's own button gives the
plugin NOTHING. Plain buttons and groups can be mixed, in the order shown.

Top level keys

  buttons     array    The buttons and groups, in the order shown (after the app's own buttons). At most 10 of them
                       together (the rest are left out). No "buttons", or SkyPlugin_SetupUI not exported: no buttons.

  hideStandardButtons  number   The app's OWN side menu buttons to hide while the plugin runs: the OR of the header's
                       SkySideButton flags (skytouch_plugin.h), e.g. SKY_SIDE_BUTTON_SKETCH | SKY_SIDE_BUTTON_RECORD = 516.
                         SKY_SIDE_BUTTON_HEADING_UP     1  north up / heads up
                         SKY_SIDE_BUTTON_ACCESSIBILITY  2  text size, contrast
                         SKY_SIDE_BUTTON_SKETCH         4  sketch on the map
                         SKY_SIDE_BUTTON_INSTRUMENTS    8  the instrument (HUD) panel
                         SKY_SIDE_BUTTON_TERRAIN       16  terrain ring / glide
                         SKY_SIDE_BUTTON_DIRECT_TO     32  Direct To
                         SKY_SIDE_BUTTON_BEARING       64  bearing / distance line
                         SKY_SIDE_BUTTON_HOLDING      128  holding advisor
                         SKY_SIDE_BUTTON_STOPWATCH    256  stopwatch / timer
                         SKY_SIDE_BUTTON_RECORD       512  GPS recording
                         SKY_SIDE_BUTTONS_ALL        1023  all of them
                       Default 0 (none). Write it with snprintf("%d", ...) from the enum, never the numbers by hand.
                       Several plugins: what any running one hides is hidden. The buttons come back when the plugin
                       stops or is turned off. Only the button is hidden: what it had started goes on. Not a whole
                       number: ignored; other bits ignored (both with a warning).

"buttons" items

  name        string   REQUIRED. What UIButtonPressed gets. 1 .. 40 characters of A-Z a-z 0-9 _ . -
                       A name that is not valid, or used twice, is left out.

  label       string   The button's text (wrapped onto two lines in a button as wide as the menu's icons).
                       At most 24 characters (cut). Default: the name.

  title       string   The tooltip (and the screen reader's name); the app adds the plugin's name.
                       Default: the label.

  icon        string   A picture instead of the text: a "data:image/png;base64,..." or "data:image/svg+xml..." URL
                       of at most 100000 characters, drawn 30 px wide (the app's other menu icons are white on a dark
                       button). Anything else: a warning, the label is shown. No file paths or web addresses.

  buttons     array    Makes the item a GROUP: its buttons, each with name / label / title / icon as above (no
                       group inside a group: its "buttons" is ignored). At most 10 (the rest are left out); a group
                       with no valid button is left out. The group's own name and label are required / used as for a
                       button, but its name is never given to the plugin. Every name - groups' and buttons' - must be
                       different from all others.


3. What the plugin draws  (SkyPoint arrays)
-------------------------------------------

  SkyPlugin_ExecuteFrame(frame, &count)       -> the FRAME drawing (replaced by every answer)
  "draw" commands (section 4)                 -> drawings of their own, each by its name

  All are shown together. count 0 or a NULL pointer removes the frame drawing. Turning the plugin off removes every
  drawing everywhere. The 2D map shows them while the plugin's "Show on the 2D map" switch is on (Settings / Plugins, or
  the 2D map's layer menu); the 3D view while its own switch is on (its layers list).

  SkyPoint { double latDeg; double lngDeg; double altFt; }
    latDeg, lngDeg   WGS84 degrees. A point off the globe (|lat| > 90, |lng| > 180, infinite) is left out.
    altFt            feet above mean sea level; NaN = not known. The 2D map draws everything at the ground; the 3D view
                     at this altitude (a point under the terrain is hidden by it), a NaN altitude on the ground; with
                     layer.clampToGround every point on the ground.

  Lines: a point whose latDeg is NaN ends a line; the next point starts a new one. At most 10000 points an answer
  (the rest are left out, with a warning in the log). The array belongs to the plugin and must stay valid until its
  next call of the same function (or Close); the app copies it at once.


4. Commands  (what SkyPlugin_UIButtonPressed and SkyPlugin_PickOnMap return)
----------------------------------------------------------------------------

  const char* SkyPlugin_UIButtonPressed(const char* name, int32_t event, const char* value);
  const char* SkyPlugin_PickOnMap(const char* name, double latDeg, double lngDeg, double altFt);

  UIButtonPressed is called for
    a side menu button (SetupUI)        DOWN when pressed, UP when released on it      value NULL
    a message box button                UP                                             value NULL
    a dialog's button                   DOWN, UP                                       value: JSON of the dialog's
                                                                                       named inputs {"r": "3", ...}
    a dialog's input left (a checkbox,  BLUR                                           value: its text (a checkbox
    radio or select: changed)                                                          "true" / "false")
    a message box / dialog closed by    CLOSED, name = the box's id                     value NULL
    its X (or Escape)
    the answer to a getRoute command     ROUTE, name = the command's name               value: the route (JSON, below)
    the answers to openFiles, readFile,  FILES, FILE, POINTS, SAVED, name = the         value: JSON ("Files and
    findPoints, saveProcedures           command's name                                 procedures" below)
  A dialog's button / input is named by its name attribute, else its id. The events are SKYPLUGIN_EVENT_DOWN 0, UP 1,
  BLUR 2, CLOSED 3, ROUTE 4, FILES 5, FILE 6, POINTS 7, SAVED 8.

  PickOnMap is called after a "pickOnMap" command: the place the pilot tapped, altFt = the terrain there in feet (NaN
  where the app has no terrain data); all three NaN = cancelled.

  The answer is ONE command object, an ARRAY of them (run in order), or NULL / "" = nothing. Valid until the plugin's
  next call of the same function (or Close). A plugin can issue commands only this way: as the answer to the pilot's
  own action, never from ExecuteFrame. The exception is

    const char* SkyPlugin_Poll(void);        (optional, native libraries only; app versions from December 2026)

  called 10 times a second, also without aircraft positions, for what the plugin has to show by itself (data it received
  over a network): its answer may hold "draw" and "toast" commands only, any other is left out with a warning. Answer a
  drawing only when it changed, and never wait in it (a socket: non-blocking). Example: samples/mps_udp.

  Each command is checked like the Setup: a bad one is left out, with a warning
  in the app's log. At most 20 commands an answer.

  {"command": "draw", "drawing": "marks", "kind": "symbol", "image": "tower.png", "sizePx": 32,
   "points": [[32.81, 35.04, 1500, "Tower"], [32.80, 35.05, null], null, [32.7, 35.1, 2000]]}
      drawing   the drawing's name (A-Z a-z 0-9 _ . -, 1 .. 40, not "frame"); default "button". A draw command
                replaces the plugin's drawing of that name; "points": [] removes it.
      kind, color, widthPx, image, sizePx, filled, fillOpacity   as "layer" (section 1); a field not given = the plugin's layer's.
      points    [latDeg, lngDeg, altFt or null, label?]; null = a line break; at most 10000. A label (at most 60
                characters) is written under the point.

  {"command": "messageBox", "id": "confirm", "caption": "Leaving the area", "text": "Turn back now?",
   "buttons": ["Yes", "No"]}
      buttons   strings, or {"name": "yes", "label": "Yes, turn"}; at most 8; none = one "OK". A button = UIButtonPressed
                (its name, UP, NULL); the box closed by its X = (id, CLOSED, NULL). text: plain text, "\n" = a new line.

  {"command": "dialogBox", "id": "ring", "caption": "Ring", "widthPx": 360,
   "html": "<label>Radius NM <input name='r' value='3'></label> <button name='ok'>OK</button>"}
      html      shown AS GIVEN, at most 200000 characters (a script in it runs with the app page's access: write only
                HTML you trust). A link is not followed, a form is not sent. widthPx 200 .. 900, default 360.
                A dialogBox with the id of an open dialog replaces its caption and HTML.

  {"command": "closeDialog", "id": "ring"}            closes that dialog (the plugin gets no CLOSED)

  {"command": "pickOnMap", "name": "centre", "text": "Tap the ring's centre"}
      The map is shown with a bar holding the text and Cancel; the tap calls SkyPlugin_PickOnMap(name, ...).
      Optional (app versions from 25 December 2026; an older one shows Cancel alone):
      endText   another text for Cancel, at most 24 characters: "OK" where it ends a drawing instead of cancelling it.
                It (and Escape) still calls PickOnMap with NaN.
      buttons   more buttons in the bar, as a messageBox's, at most 3: "buttons": [{"name": "undo", "label": "Undo"}].
                One ends the pick and calls UIButtonPressed(its name, UP, NULL), not PickOnMap: answer with the next
                pickOnMap to go on. Example: samples/mps (a zone's corners: Undo, OK).

  {"command": "showInfo", "name": "LLHA", "lat": 32.81, "lng": 35.04}
      The map explorer's information page of the waypoint / airport / navaid of that name: the one nearest lat / lng
      (optional; else the nearest to the map's centre). Not found: a toast.

  {"command": "toast", "type": "warning", "text": "Fuel check", "ms": 4000}
      type info | warning | error | success (success is shown as info); ms 1000 .. 30000, default 4000. At most 3
      in 3 s a plugin (more are not shown).

  {"command": "setRoute", "route": "LLHA GALIM LLBG"}
      The route text as the route editor reads it. An empty route is replaced at once; a route with points: the pilot
      is asked first (Replace / Cancel) - the route now is lost unless saved.

  {"command": "getRoute", "name": "route"}
      The current route in detail, from the nav log, given back as UIButtonPressed(name, SKYPLUGIN_EVENT_ROUTE, JSON):
      { "bValid": true,                        false + "error" (a text) when there is no route or no nav log yet
        "departure": "EDDF", "arrival": "EDDM", "aircraft": "D-EABC",
        "cruiseAltFt": 9000, "flightRules": "IFR", "departureTime": "2026-12-07T14:00:00Z", "arrivalTime": "...",
        "distanceNM": 162.4, "timeMin": 71.5, "fuel": 18.9, "fuelUnit": "gal" (or "kg" / "lb"),
        "alternates": ["EDDN"],
        "text": "EDDF RID DKB EDDM", "words": ["EDDF", "RID", "DKB", "EDDM"],   the route as setRoute takes it
        "points": [ { "name", "type" (eAirport, eVOR, eWP...), "lat", "lng", "altFt" (none: cruise), "procedure" (the airway
                     / procedure it is in), "bFlyOver", "rulesChange" ("V" / "I"), "TAS" (the nav log's true airspeed, knots,
                     arriving at the point; the departure: leaving it), "speedLimitKt" (a procedure's published
                     speed limit there) }, ... ]   every named point in order
        "legs": [ { "from", "to", "fromLat", "fromLng", "toLat", "toLng", "airway", "procedure", "bVFR",
                    "distNM", "accDistNM", "trueTrack", "magTrack", "magVar", "magHeading",
                    "altFromFt", "altToFt", "climbFpm" (+ climb, - descent), "ias", "TAS", "gs",
                    "windDirMag", "windKt" (the wind FROM, magnetic), "oatC", "bWeatherEstimated",
                    "legMin", "accMin", "eta", "fuel", "accFuel", "fuelFlow" (per hour),
                    "moraFt", "msaFt", "msaAirport", "errors", "warnings" }, ... ]   the nav log's rows: a TOC / TOD
                    splits a leg ("from": "TOC"); a descent after a fly-over point ends at "BOD"
        "toc": [ { "lat", "lng", "distNM" } ], "tod": [ ... ], "pnr": { "lat", "lng", "distNM" },
        "etp": { ... }, "lpd": { ... } }
      Units: degrees, feet, knots, NM, minutes; times ISO 8601 UTC; fuel in fuelUnit. A key without a value is left out.
      It can be large (a long route: tens of KB): copy what you need, the value is valid only during the call.

  {"command": "getRoute", "name": "route", "form": true}
      The same, with the data of SkyTouch's ICAO flight plan form (the route editor's form button) as "form". Ask for it
      only when you need it: it has the pilot's name and address. App versions from 27 December 2026; an older one, or no
      "form": true: no "form" key, so test for it. It is there without a nav log too (bValid false).
      "form": { "aircraftId": "D-EABC" (the tail as in SkyTouch), "flightRules": "I" ("V", "Y" IFR then VFR, "Z" VFR then IFR),
                "typeOfFlight" ("S" "N" "G" "M" "X"; ONLY when the pilot chose it: SkyTouch does not know it),
                "number" (of aircraft), "aircraftType": "C172", "wakeTurbulence": "L" ("M", "H", "J"; from the aircraft's
                maximum take-off weight, "" = not known), "equipment": "SDFGR" (10a), "surveillance": "S" (10b),
                "departure", "time": "1400" (UTC), "cruisingSpeed": "N0120", "level": "F090", "route", "destination",
                "totalEet", "alternate1", "alternate2" (the destination's), "otherInformation" (item 18: "TALT/EDDN"),
                "endurance": "0500" (SkyTouch's estimate, full tanks), "personsOnBoard", "aircraftColor", "remarks",
                "emergencyRadio" (of "UVE"), "survivalEquipment" (of "PDMJ"), "jackets" (of "LFUV"): the letters CARRIED,
                    all of them when nothing is crossed out (the paper form's rule; then not in "typed"), "" = all crossed out,
                "dinghies", "dinghiesCapacity", "dinghiesCover", "dinghiesColor",
                "pilotInCommand", "filedBy", "originator", "address", "filingTime", "additionalInformation",
                "typed": ["personsOnBoard", ...] }     the keys the pilot typed in the form; the others SkyTouch filled in
      Texts as they stand in the form, "" = an empty box. What the pilot typed is kept until SkyTouch closes, for the same
      flight (aircraft, departure, destination, day). Example: samples/flight_plan_filing (engine/fpf_engine.c FormRead).

  FILES AND PROCEDURES. App versions from 27 December 2026 (an older one leaves these commands out: no answer comes). A
  plugin can not open a file of the pilot's by itself; the pilot chooses the files, the plugin gets their text. It works
  the same for native and WebAssembly plugins, on every platform. Each command is answered by one more call of
  UIButtonPressed(name, event, JSON), whose answer is the next command: a plugin goes on from file to file this way.

  {"command": "openFiles", "name": "files", "text": "Choose the airport files", "accept": [".dat"], "multiple": true}
      The device's own file dialog. text: at most 200 characters. accept: at most 10 file extensions (a hint: the pilot can
      choose others; not used on Android, whose dialog does not know them). multiple: more than one file, default false.
      Answer it to a button the pilot pressed; without a press just before it, SkyTouch shows text with a button first.
      Answered by UIButtonPressed(name, SKYPLUGIN_EVENT_FILES, JSON):
      { "files": [ { "file": "LGRP.dat", "size": 48211 }, ... ] }       in the order the device gives them; no folders
      { "bCancelled": true, "files": [] }
      The files stay chosen until the next openFiles, or the plugin's UI is closed (turned off).

  {"command": "readFile", "name": "files", "index": 0, "offset": 0, "length": 1000000}
      A piece of a chosen file (index: its place in "files") as UTF-8 text. length 16 .. 1000000 bytes (default 1000000).
      Answered by UIButtonPressed(name, SKYPLUGIN_EVENT_FILE, JSON):
      { "index": 0, "file": "LGRP.dat", "size": 48211, "offset": 0, "next": 48211, "bEnd": true, "text": "..." }
      { "index": 0, "error": "..." }          no such file, over 256 MB, or it can not be read
      Go on with "offset": next until bEnd. The text ends at a whole character, not at a whole line.

  {"command": "findPoints", "name": "points", "airport": "LGRP",
   "points": [ { "ident": "BANRO", "region": "LG", "kind": "fix", "terminal": false }, ... ]}
      Where points named in a file are, in SkyTouch's database. airport REQUIRED (3 or 4 letters / digits): of several of a name
      the one of that region, else the nearest to the airport is taken. kind: "fix" (default), "vor", "ndb", "airport".
      region: the 2 letter ICAO region, "" = not known. terminal: a terminal fix of that airport. At most 2000 points.
      Answered by UIButtonPressed(name, SKYPLUGIN_EVENT_POINTS, JSON), one entry a point in the order asked:
      { "airport": "LGRP", "points": [ [36.4066, 27.6303], null, ... ] }           null = not found

  {"command": "saveProcedures", "name": "save", "airport": "LGRP", "text": "[SID/BANR3P/RW24  /BANRO/2]\n2, BANRO,010,..."}
      Replaces the airport's SIDs, STARs and approaches: text = its whole procedure file (db/proc/<icao>.dat) in the format
      SkyTouch has them in, at most 8000000 characters. SkyTouch reads it with its own loader first and saves nothing it can
      not read. The pilot is asked once for all the files of one openFiles. The airport's [VFR/ sections are kept; the
      file of before the first import is kept in db/proc-before-import. In use at once, no restart.
      Answered by UIButtonPressed(name, SKYPLUGIN_EVENT_SAVED, JSON):
      { "airport": "LGRP", "sids": 74, "stars": 72, "approaches": 6, "bReplaced": true }
      { "airport": "LGRP", "error": "...", "bRefused": true }        bRefused: the pilot said no; else why it is not saved
      The file stays when the plugin is turned off or removed. A later procedure package of SkyTouch replaces it again.
      Example of all four, and of the file format (a line a leg, 23 fields): samples/xplane_procedures.

  ADDING TO SKYTOUCH'S DATA. What these commands add becomes SkyTouch's OWN data, as if it came with the database: an
  area is an airspace (the airspace map layers and their tap list, the profile / VNAV, the airspace alerts in flight,
  the flight plan check) or a NOTAM (the NOTAM lists and layer, the profile); an obstacle is in the obstacle layer, the
  profile, the terrain / obstacle checks; an airport or a waypoint is on the map, in the search, in the information view
  and can be put in a route. Every item has a NAME of the plugin's own (A-Z a-z 0-9 _ . -, 1 .. 40): the same name again
  REPLACES the plugin's item of that name (whatever its kind: one name, one item). The items stay while the plugin runs:
  it turned off, failed, not responding, removed, the app closed = they are gone (a route keeps a point it used, as a plain
  point). Two plugins' items of the same name are separate. At most 2000 items a plugin.

  {"command": "addArea", "name": "r1", "kind": "restricted", "title": "ED-R PLG1",
   "points": [[49.99, 8.46], [49.99, 8.54], [49.95, 8.54], [49.95, 8.46]],
   "minAltFt": 0, "maxAltFt": 4500, "maxRef": "MSL", "from": "2026-12-01T06:00:00Z", "to": "2027-12-31T18:00:00Z",
   "text": "Test firing area. Active daily 0600-1800Z."}
      kind      REQUIRED: airspace (a class: "class" A .. G), ctr, tma, cta, atz, tmz, fir, tra, tsa, adiz, restricted,
                danger, prohibited (or prohibit), military, moa, training, warning, alert - SkyTouch's airspace type of that
                kind (restricted / danger / prohibited are always alerted, as the published ones) - or notam (below).
      points    REQUIRED: [latDeg, lngDeg] (or {"lat", "lng"}), 3 .. 1000; closed by the app (the first point again).
      title     the name shown (the map label, the lists, the search). Default: the item's name.
      minAltFt  the floor in feet, default 0 (= GND / SFC). minRef "MSL" (default), "AGL" or "STD" (a flight level: the
                feet / 100). maxAltFt the ceiling; none = unlimited. maxRef as minRef. A ceiling below the floor (same
                reference): left out.
      from, to  ISO 8601 times, UTC when the text has no zone. Shown with the area; after "to" the area is removed (checked
                every minute). An airspace kind is in force at any time it is there (from / to are information); a NOTAM
                uses them as its effective times (active now / scheduled for the flight, its colour on the map).
      text      the remarks shown with it (at most 4000 characters). The app adds "Added by the plugin ...".
      notam only: location ("EDDF": the NOTAM is also listed with that airport's NOTAMs), qcode ("QRTCA": Q + 4 letters,
                SkyTouch colours it by it: a restriction red, an advisory yellow; none = by its text), number ("P0001/26",
                default the item's name). Listed with the NOTAMs of the airports / legs / places around it, also with no
                NOTAM service.

  {"command": "addPoint", "name": "crane", "kind": "obstacle", "lat": 50.112, "lng": 8.682, "type": "CRANE",
   "title": "Crane Frankfurt", "heightFt": 400, "groundFt": 330, "lighted": true, "text": "..."}
  {"command": "addPoint", "name": "field", "kind": "airport", "lat": 49.90, "lng": 8.75, "ident": "XPLG",
   "title": "Plugin airfield", "elevationFt": 420, "heliport": false,
   "runways": [{"designator": "07", "lengthFt": 2600, "widthFt": 60, "headingDeg": 70, "surface": "ASPH"}],
   "frequencies": [{"name": "XPLG Info", "mhz": 122.805}]}
  {"command": "addPoint", "name": "wp1", "kind": "waypoint", "lat": 50.05, "lng": 8.85, "ident": "PLGA",
   "title": "Plugin IFR point", "vfr": false, "compulsory": false, "elevationFt": 600}
      kind      REQUIRED: obstacle, airport or waypoint. lat / lng REQUIRED (degrees).
      ident     the code shown and searched (1 .. 10 letters / digits, upper case); default the item's name. REQUIRED for
                an airport. title: the long name. text: remarks (at most 4000 characters).
      obstacle  heightFt REQUIRED (above the ground, > 0); its top above sea level = topFt when given, else groundFt +
                heightFt, else the terrain there (the app's terrain data) + heightFt (none: heightFt). type: the obstacle
                type ("TOWER" default, "CRANE", "ANTENNA", "WINDMILL", ... - SkyTouch's obstacle symbols), lighted
                true / false.
      airport   elevationFt, heliport (true: a heliport symbol), runways (at most 10): designator 01 .. 36 (+ L / C / R)
                and lengthFt REQUIRED, widthFt, headingDeg (TRUE heading of that end; default designator x 10), surface
                (ASPH, CONC, GRAS ...); the runway is laid through the airport's position. frequencies (at most 10): name,
                mhz (100 .. 400).
      waypoint  vfr (true: a VFR reporting point; compulsory true: a mandatory one), elevationFt.

  {"command": "addHolding", "name": "hold", "lat": 50.05, "lng": 8.85, "fix": "PLGA", "inboundCourse": 250,
   "turn": "R", "altFt": 5000, "speedK": 160, "legMin": 1}
      Drawn on the map as the holding advisor draws one, with its gear button (the pilot can open, edit or delete it);
      the flight plan is not changed. lat / lng REQUIRED: the holding fix; fix = the label (default the item's name).
      inboundCourse or outboundCourse REQUIRED (TRUE degrees, 0 .. 360; inbound wins when both). turn "R" (default) or
      "L". altFt (default 0), speedK 40 .. 400 (default 120), legMin 0 .. 10 (default 1) or legNM 0 .. 30 (a distance).

  {"command": "remove", "name": "r1"}       removes the plugin's area / point / holding of that name
  {"command": "removeAll"}                  removes everything the plugin added with these commands (not its drawings)


5. Limits in one place
----------------------

  maxRateHz                 0.2 .. 30, default 10
  layer.widthPx             1 .. 20, default 3
  settings                  at most 50; key 1 .. 40 of [A-Za-z0-9_.-]
  buttons                   at most 10 (buttons and groups), 10 in a group; name 1 .. 40 of [A-Za-z0-9_.-]; label at
                            most 24 characters; icon at most
                            100000 characters (data:image/png;base64 / data:image/svg+xml)
  points per answer         10000
  commands per answer       20; text 2000 characters, html 200000, buttons 8
  added items               2000 a plugin; an area 3 .. 1000 points; runways 10, frequencies 10 an airport; text 4000
  event value               100000 characters (a dialog's values); the getRoute route and the answers about files 4000000
  files                     readFile 1000000 bytes a piece, a file 256 MB; findPoints 2000 points; saveProcedures 8000000
                            characters
  a call                    should take under 5 ms; more than 5 s = "not responding" (no more calls; a WebAssembly
                            plugin is stopped)
