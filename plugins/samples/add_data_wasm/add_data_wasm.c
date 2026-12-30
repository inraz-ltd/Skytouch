/*
 * add_data_wasm - the add_data sample built ONLY as WebAssembly (build-wasm.cmd; its package names no native library), under
 * its own id (com.skytouch.sample.adddata.wasm) and " (wasm)" labels: it runs in a Web Worker of the app's web view on every
 * platform, and on Windows beside the native add_data. Its items have the same names, kept apart by the plugin's id.
 */
#define ADD_DATA_SUFFIX " (wasm)"
#include "../add_data/add_data.c"
