# Flight plan filing plugins

Plugins that make an ICAO flight plan from SkyTouch's current route, check it, and file it with the air traffic service. One
engine does the work; a country's plugin is a small file of texts, rules and the service's message format.

| Folder | Service | Does it send? | What you need |
|---|---|---|---|
| `fpf_template/` | your own server (JSON) | yes | the template: copy it for a new country |
| `fpf_faa/` | FAA Flight Service, run by Leidos (1800wxbrief.com web services) | yes: file, cancel, activate and close (VFR) | a vendor id from Leidos |
| `fpf_europe/` | EUROCONTROL Network Manager (IFPS), FF-ICE messages in FIXM 4.3 | yes: file, cancel; IFR only | an NM B2B certificate |
| `fpf_australia/` | Airservices Australia, NAIPS (SOAP) | yes: file | a NAIPS interface subscription |
| `fpf_canada/` | NAV CANADA | **no**: it prepares and checks, the pilot files | nothing |
| `fpf_israel/` | Flight Information, Israel (domestic flights) | **no**: it writes the email, the pilot sends it | nothing |
| `fpf_autorouter/` | autorouter (autorouter.aero), Europe | yes: check, file, ask its state, delay, cancel; IFR only | an autorouter account with the API turned on |
| `engine/` | shared by all of them (`#include`d, not a plugin) | | |
| `tools/fpf_mock_server.py` | a stand-in for all the services, to try the plugins | | Python 3 |

**Sending works in the Windows build only.** A WebAssembly plugin has no network and the Android NDK has no HTTPS library:
there the plugin makes and checks the flight plan and the pilot copies the message (`engine/fpf_send.h`, `FPF_CAN_SEND`).

## What was checked, and what was not (December 2026)

None of these plugins was tried on a real service: that needs an account of each. They were tested on the mock server.

- **FAA**: every field and its pattern come from the published `WebService.xml`. The operational address is the one of its
  example: Leidos confirms yours. Leidos gives access to organizations with a finished product, first to its lab.
- **Europe**: the messages are valid against the published FIXM Core 4.3 / FF-ICE Message 1.1 schemas. The NM B2B Reference
  Manual (addresses, the envelope around the message) is for certificate holders and was not read: `Envelope()` in
  `fpf_europe.c` is the place for it. Wholly IFR civil flights in the FF-ICE mandate area must also give a 4D trajectory,
  performance data and the take-off mass: **not done**, so EUROCONTROL may refuse them. VFR is not EUROCONTROL's: each State has
  its own service.
- **Australia**: the message is valid against the published NAIPS schema. But the published service description offers
  briefings only, no operation that takes a flight plan: the address and the SOAPAction are in the Interface Control Document
  that comes with the subscription. Both are settings; the SOAPAction's default is a guess.
- **Canada**: NAV CANADA publishes no interface for programs. Other apps do file there, so there is one by agreement: ask it.

- **Israel**: no web page or interface for programs was found; the domestic AIP (procedures A-11 and A-12) names two email addresses:
  published routes (the ICAO flight plan) and flights outside them (the form of A-11 appendix B, in Hebrew). The plugin works
  out until when each must be sent; it does not know the public holidays. The form is the edition of November 2021: the one of
  May 2023 was not found, so **compare the lines with your AIP**. International flights are not covered.
- **autorouter**: written from its public API pages. It has no test system, so **Test only asks for EUROCONTROL's check** and nothing
  is filed; Operational files. The documentation does not show the answer that gives a route its number: three forms are
  accepted. The plugin signs in with the pilot's own login, which autorouter allows for your own use only: **an application
  for other pilots must be registered with autorouter** and use its other sign-in (authorization code), not done here.

## Using one

Side menu, the plugin's group:
- **New**: the form, filled in from the route (aerodromes, time, route, speed, level, elapsed time, alternates) and from SkyTouch's
  own flight plan form: flight rules, wake turbulence, aircraft type, equipment, surveillance, colour, pilot, endurance, and
  what the pilot typed or crossed out there (persons on board, survival equipment ...). A field with the mark **SkyTouch** has
  SkyTouch's value; one that differs shows "SkyTouch has: ...". What you correct for an aircraft is remembered and stays until
  the value changes in SkyTouch. A SkyTouch from before 27 December 2026 gives the route only. **Check and review** lists what is wrong, or shows the FPL message to send or copy.
- **Last filed**: the service's answer, and what can be done then (cancel, activate, close).
- **Account**: kept on this computer, encrypted for the Windows user (not in SkyTouch's settings).

Settings / Plugins: **Send flight plans to** is Test until the pilot chooses Operational; an operational flight plan also needs a tick
on the review page. When no clear answer comes the plugin says that the flight plan **may be filed**: ask the service.

Try it without an account: `python tools/fpf_mock_server.py` (its text has the addresses and the account to type).

## A new country

1. Copy `fpf_template/` to `fpf_<country>/`, rename the `.c` file, change `manifest.json` (its `id` too).
2. Go through the parts marked `CHANGE`: texts and addresses, extra fields, `Check`, `BuildFile`, `ParseReply`, actions.
   Not needed by most, see `fpf_autorouter` and `fpf_israel`: several requests one after the other (`Next`), a service that
   only checks (`testChecks`), an action with a text to type, fields made from the route (`FromRoute`), a form of its own
   instead of the ICAO message (`ShowsFpl`). `engine/fpf_engine.h` describes each; `engine/fpf_plan.h` has the fields and the checks every State shares.
3. Add the name to `SAMPLES` in the three build scripts and to the `foreach (fpf ...)` line of `CMakeLists.txt`.
4. Add the service to `tools/fpf_mock_server.py`, then use the service's own test system.

Rules worth keeping: `ParseReply` answers `FPF_ACCEPTED` only on a clear yes, and 0 for what it does not understand; nothing is
sent except by the pilot's press; no `http://` address but this computer's.

## Build

```
build-windows.cmd fpf_template fpf_faa fpf_europe fpf_australia fpf_canada fpf_israel fpf_autorouter
build-wasm.cmd    fpf_template fpf_faa fpf_europe fpf_australia fpf_canada fpf_israel fpf_autorouter
build-android.cmd fpf_template fpf_faa fpf_europe fpf_australia fpf_canada fpf_israel fpf_autorouter
```
The packages: `out/com.skytouch.sample.fpf.<name>.skyplugin`. Run them one after another (they pack the same files).
