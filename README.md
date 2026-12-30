# SkyTouch community development

[SkyTouch website](https://skytouch.app) | [Plugins](#plugins) | [Interfaces](#interfaces) | [Take part](#take-part) | [Licence](#licence)

## SkyTouch EFB

[SkyTouch](https://skytouch.app) is an electronic flight bag for iPhone, iPad, Android, Mac and Windows. It has flight planning with a check of the
route before departure, a moving map with airspace, traffic, terrain and obstacles, a vertical profile and a 3D view, weather and NOTAMs, weight
and balance, aircraft performance, checklists, documents and a pilot logbook. It is made by Inraz Ltd, by aviators for aviators.

- **SkyTouch Professional** is for private pilots, flying clubs, flight schools and business aviation crews.
- **SkyTouch Enterprise** is for operators with needs of their own. It has everything in Professional, and it runs plugins.

## What this repository is for

SkyTouch can not know every training area, sensor, dispatch system or idea. This repository is where you add yours, in one of two ways:

| | [Plugins](#plugins) | [Interfaces](#interfaces) |
|---|---|---|
| In one sentence | Your code runs **inside** SkyTouch | Your program or device **talks to** SkyTouch |
| Good for | New drawings, buttons, dialogs and tools for the pilot | Receivers, sensors, simulators and other planning apps |
| You write in | C or C++ | Any language; samples in Python, C++ and C# |
| Connected by | One file, installed in SkyTouch | Wi-Fi, a local network, Bluetooth or a serial port |
| Needs | SkyTouch Enterprise | SkyTouch |
| Source | **[plugins folder](https://github.com/inraz-ltd/Skytouch/tree/plugins-and-interfaces/plugins)** | **[interfaces folder](https://github.com/inraz-ltd/Skytouch/tree/plugins-and-interfaces/interfaces)** |

Both folders are on the branch [`plugins-and-interfaces`](https://github.com/inraz-ltd/Skytouch/tree/plugins-and-interfaces). To get everything:

```
git clone -b plugins-and-interfaces https://github.com/inraz-ltd/Skytouch.git
```

Here you find tools to build with, working samples to start from, and testers that tell you what is wrong. The source of SkyTouch itself is not here.

## Plugins

A plugin is a small C or C++ library. SkyTouch gives it the aircraft's position, altitude, heading, attitude, speed and track, up to 30 times a second,
and draws what it answers. The pilot installs it from one `.skyplugin` file and turns it on and off in the settings.

**What you can do with a plugin**

- **Draw** lines, areas, points and symbols on the 2D map and in the 3D view: a training area, a survey grid, company sectors, a line ahead of the aircraft.
- **Add buttons** to the map's side menu, alone or in groups.
- **Ask the pilot**: message boxes, dialogs in your own HTML, a tap on the map, files to choose.
- **Use the flight plan**: read the route with its times, fuel, wind and altitudes, or set a new route after the pilot agrees.
- **Add to SkyTouch's data**: restricted and danger areas, obstacles, airports, waypoints and NOTAMs. They then count in the search, the profile, the
  airspace alerts and the flight plan check.
- **Have settings of your own**, and tell the pilot things with a status line or a notification.

**One source, three builds**

| Build | Runs on | Note |
|---|---|---|
| WebAssembly | iPhone, iPad, Android, Mac, Windows | Closed off in a sandbox: no network, and only the files the pilot chooses. The best one to start with |
| Windows library | Windows | Full speed, files and network |
| Android library | Android | Full speed, files and network; delivered in an organization's own SkyTouch build |

**Start here**

1. Read the [plugin SDK's README](https://github.com/inraz-ltd/Skytouch/blob/plugins-and-interfaces/plugins/README.md). It says what to install and which sample fits your idea.
2. Not sure which one? Copy [`range_rings`](https://github.com/inraz-ltd/Skytouch/tree/plugins-and-interfaces/plugins/samples/range_rings). It is short and has settings, a drawing, buttons, a map tap and a dialog.
3. Build it, install the `.skyplugin` file in SkyTouch under Settings > Plugins, and turn it on.

**With an AI coding agent:** give it the plugins folder and the [guide for AI agents](https://github.com/inraz-ltd/Skytouch/blob/plugins-and-interfaces/plugins/AI_AGENT_GUIDE.md), and say what the plugin should do.

On the website: [what plugins are](https://skytouch.app/plugins), [plugins to download](https://skytouch.app/community),
[developer guide](https://skytouch.app/plugin-developers), [C API](https://skytouch.app/plugin-api), [setup JSON](https://skytouch.app/plugin-setup-json),
[build and package](https://skytouch.app/plugin-build).

## Interfaces

An interface is a documented way for another program or device to send data to SkyTouch. Nothing of yours is installed in SkyTouch: your side sends, SkyTouch shows it.

**What you can do with the interfaces**

| Interface | Over | Use it to |
|---|---|---|
| [Route Sync](https://github.com/inraz-ltd/Skytouch/tree/plugins-and-interfaces/interfaces/RouteSync) | HTTP or HTTPS | Send a route from your planning app or dispatch system. It becomes the flight plan; the pilot decides in the settings whether SkyTouch asks first |
| [GDL90](https://github.com/inraz-ltd/Skytouch/tree/plugins-and-interfaces/interfaces/GDL90) | UDP | Connect an ADS-B receiver or a simulator: position, attitude and traffic. With SkyTouch's own message you also draw areas, lines and symbols on its map |
| [NMEA 0183](https://github.com/inraz-ltd/Skytouch/tree/plugins-and-interfaces/interfaces/NMEA) | Serial or Bluetooth | Connect a GPS receiver |

**Each one has a sample and a tester**, the same in Python, C++ and C#:

- the **sample** speaks the protocol to SkyTouch. Read it, or take its code into your own program;
- the **tester** listens in SkyTouch's place and names every fault it finds, whatever language your program is written in.

**Start here:** the [interfaces README](https://github.com/inraz-ltd/Skytouch/blob/plugins-and-interfaces/interfaces/README.md). The Python ones run at once, with nothing to install.
What each protocol says, byte by byte: [External interfaces](https://skytouch.app/external-interfaces) on the website.

## Take part

- **Share a plugin:** open a pull request to the branch `plugins-and-interfaces`. What it needs is in
  [CONTRIBUTING.md](https://github.com/inraz-ltd/Skytouch/blob/plugins-and-interfaces/plugins/CONTRIBUTING.md). After a review it is built from its source and listed on the website.
- **A question, a problem or an idea:** [open an issue](https://github.com/inraz-ltd/Skytouch/issues).
- **Share only what you may publish.** Procedure, chart and airspace data is often licensed: leave it out and let the pilot choose the files.
- **Try it on the ground first.** What a plugin or a connected device shows comes from its author, not from SkyTouch's own aviation data.

## Licence

[MIT](LICENSE), for everything here: free to use, change, reuse and sell, in open or closed products; keep the licence text with it.
It comes as it is, without any warranty, and the authors are not liable for anything that comes of using it.
