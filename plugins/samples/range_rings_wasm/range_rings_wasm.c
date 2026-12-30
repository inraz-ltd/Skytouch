/*
 * range_rings_wasm - the range_rings sample as a WebAssembly-only package (its manifest names only wasm; built by
 * build-wasm.cmd alone): the same source, its own id, title and colour, so it can run beside the native one.
 */
#define RR_TITLE "Range rings (wasm)"
#define RR_COLOR "#ffab00"
#include "../range_rings/range_rings.c"
