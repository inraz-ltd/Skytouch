# Sharing a plugin

Plugins are listed, ready to install, on <https://skytouch.app/community>. To add yours, open a pull request with:

- `samples/<name>/`: the source (`<name>.c`), `manifest.json`, and `images/` if it draws pictures;
- a line for it in `CMakeLists.txt` and in the `SAMPLES` of the build scripts, and a row in the table of `README.md`.

Before you open it:

- **Its own `id`**, for example `com.yourname.plugin`, and the same version in `manifest.json` and `SkyPlugin_GetVersion`.
- **A description that says what it does and what it does not.** Pilots read it before they install it.
- **It builds without warnings** for every platform its manifest names. WebAssembly if it can: it then runs on every device.
- **No guessed aviation data.** Leave out what is not known and tell the pilot.
- **Nothing secret or private** in the source: no passwords, keys, account names or addresses of real people.
- **Only data and code you may publish.** Procedure, chart and airspace data is often licensed: let the pilot choose the files
  instead (`samples/xplane_procedures` does).
- What you share here is under this repository's MIT licence (`LICENSE`).
- Say in the pull request where you tried it: Windows, Android, iOS, in flight or at a desk.

A plugin is reviewed, then built from the source in this repository; no built packages are taken.

Found a problem? Open an issue with the plugin's name and version, SkyTouch's version, the device, and what Settings / Plugins shows
under the plugin's name.
