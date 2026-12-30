/*
 * xplane_procedures_wasm - xplane_procedures built ONLY as WebAssembly (build-wasm.cmd; its package names no native library),
 * under its own id (com.skytouch.xplane.procedures.wasm): one small file for every device SkyTouch runs on.
 */
#define XP_SUFFIX " (wasm)"
#include "../xplane_procedures/xplane_procedures.c"
