/*
 * skytouch_wasm.c - compiled INTO a WebAssembly plugin (build-wasm.cmd does it). It joins the plugin's C interface
 * (skytouch_plugin.h, unchanged) to the Skytouch WebAssembly host:
 *  - the SkyHost functions call the host's imports (module "skytouch": log, toast, get_setting);
 *  - the host starts the plugin with SkyWasm_Init() (it calls SkyPlugin_Init with that SkyHost);
 *  - SkyWasm_Alloc / SkyWasm_Free give the host memory inside the plugin for the strings it passes in (SetSetting) and
 *    for ExecuteFrame's count.
 * A WebAssembly plugin has no files (SkyHost dataFolder is ""), no network, no threads, nothing but these imports.
 */
#include <stdlib.h>
#include "skytouch_plugin.h"

#define SKY_IMPORT(name) __attribute__((import_module("skytouch"), import_name(name)))

SKY_IMPORT("log")         void    sky_import_log(int32_t level, const char* text);
SKY_IMPORT("toast")       void    sky_import_toast(int32_t level, const char* text);
/* copies the setting's value (UTF-8, NUL ended, cut to size) into buf; the value's length, or -1 when none */
SKY_IMPORT("get_setting") int32_t sky_import_get_setting(const char* key, char* buf, int32_t size);

static char settingValue[2048];

static void SKYPLUGIN_CALL ShimLog(const SkyHost* host, int32_t level, const char* text) { (void)host; sky_import_log(level, text); }
static void SKYPLUGIN_CALL ShimToast(const SkyHost* host, int32_t level, const char* text) { (void)host; sky_import_toast(level, text); }
static const char* SKYPLUGIN_CALL ShimGetSetting(const SkyHost* host, const char* key)
{
    (void)host;
    return (sky_import_get_setting(key, settingValue, (int32_t)sizeof(settingValue)) < 0) ? NULL : settingValue;
}

static const SkyHost wasmHost = { (int32_t)sizeof(SkyHost), SKYPLUGIN_API_VERSION, ShimLog, ShimToast, ShimGetSetting, "" };

SKYPLUGIN_EXPORT int32_t SkyWasm_Init(void) { return SkyPlugin_Init(&wasmHost); }
SKYPLUGIN_EXPORT void*   SkyWasm_Alloc(int32_t size) { return malloc((size_t)size); }
SKYPLUGIN_EXPORT void    SkyWasm_Free(void* p) { free(p); }
