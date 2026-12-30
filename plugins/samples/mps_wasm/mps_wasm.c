/*
 * mps_wasm - the mps sample built ONLY as WebAssembly (build-wasm.cmd; its package names no native library), under its own
 * id (com.skytouch.sample.mps.wasm) and " (wasm)" labels: it runs in a Web Worker of the app's web view on every platform,
 * and on Windows beside the native mps. Its items have the same names, kept apart by the plugin's id.
 */
#define MPS_SUFFIX " (wasm)"
#include "../mps/mps.c"
