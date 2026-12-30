# For AI coding agents

Read `AI_AGENT_GUIDE.md` before you write or change a plugin: the interface, the rules, every command, the build steps and the
checklist. The contract is `include/skytouch_plugin.h` and `readmeSetupJson.txt`; when a text disagrees with them, they win.

- A new plugin is a folder of its own: `samples/<name>/<name>.c` and `manifest.json` with its own `id`. Do not change the other samples.
- Do not change `include/skytouch_plugin.h` or `src/skytouch_wasm.c`: SkyTouch itself is built to them.
- Build with `build-windows.cmd <name>`, `build-android.cmd <name>`, `build-wasm.cmd <name>`.
- Say which targets you built and what you could not test. SkyTouch itself is not in this repository.
