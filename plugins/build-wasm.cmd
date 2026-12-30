@echo off
rem Builds the sample plugins as WebAssembly (out\<sample>\wasm\plugin.wasm) with src\skytouch_wasm.c, then packs each
rem out\<sample> (pack.ps1: every library built so far - Windows, Android, WebAssembly - in one .skyplugin), and the
rem packed-into-the-app form in out\bundled (<id>.wasm + <id>.json).
rem build-wasm.cmd <sample> [<sample> ...] builds and packs only those.
rem Needs a clang with the WebAssembly target (the Android NDK's, or wasi-sdk's: WASI_CLANG) and the WASI C library
rem (wasi-sdk's wasi-sysroot + libclang_rt: WASI_SDK_ROOT, default C:\tools\wasi-sdk-34).
setlocal enabledelayedexpansion
set ROOT=%~dp0
rem trapezoid_llha_wasm, add_data_wasm, mps_wasm, range_rings_wasm, xplane_procedures_wasm: WebAssembly-only samples (its manifest names only wasm; the other build scripts skip it)
set SAMPLES=sample_ahead trapezoid_llha trapezoid_llha_wasm commands_demo draw_shapes message_box dialog_box pick_on_map show_info toast_types set_route get_route add_data add_data_wasm mps mps_wasm range_rings range_rings_wasm xplane_procedures xplane_procedures_wasm fpf_template fpf_faa fpf_europe fpf_australia fpf_canada fpf_israel fpf_autorouter
if not "%~1"=="" set SAMPLES=%*
if "%WASI_SDK_ROOT%"=="" set WASI_SDK_ROOT=C:\tools\wasi-sdk-34
for /d %%d in ("%WASI_SDK_ROOT%\wasi-sysroot-*") do set SYSROOT=%%d
for /d %%d in ("%WASI_SDK_ROOT%\libclang_rt-*") do set RT=%%d\wasm32-unknown-wasip1\libclang_rt.builtins.a
if not exist "%SYSROOT%\include" (echo WASI sysroot not found in %WASI_SDK_ROOT% & exit /b 1)
if not exist "%RT%" (echo libclang_rt.builtins.a not found in %WASI_SDK_ROOT% & exit /b 1)
if "%WASI_CLANG%"=="" (
    for %%s in ("%ANDROID_SDK_ROOT%" "%ProgramFiles(x86)%\Android\android-sdk" "%LOCALAPPDATA%\Android\Sdk") do (
        if exist "%%~s\ndk" for /f "delims=" %%n in ('dir /b /ad /o-n "%%~s\ndk" 2^>nul') do (
            if "!WASI_CLANG!"=="" if exist "%%~s\ndk\%%n\toolchains\llvm\prebuilt\windows-x86_64\bin\clang.exe" set WASI_CLANG=%%~s\ndk\%%n\toolchains\llvm\prebuilt\windows-x86_64\bin\clang.exe
        )
    )
)
if not exist "%WASI_CLANG%" (echo clang with the WebAssembly target not found: set WASI_CLANG & exit /b 1)
echo clang: %WASI_CLANG%

rem reactor = a library (no main); --export-dynamic: the SKYPLUGIN_EXPORT functions; --strip-all: no names / debug info
for %%s in (%SAMPLES%) do (
    set SRC=%ROOT%samples\%%s
    if not exist "!SRC!\manifest.json" set SRC=%ROOT%samples\flight_plan_filing\%%s
    if not exist "%ROOT%out\%%s\wasm" mkdir "%ROOT%out\%%s\wasm"
    "%WASI_CLANG%" --target=wasm32-wasip1 --sysroot="%SYSROOT%" -mexec-model=reactor -O2 -I"%ROOT%include" -nodefaultlibs ^
        -Wl,--export-dynamic -Wl,--strip-all ^
        "!SRC!\%%s.c" "%ROOT%src\skytouch_wasm.c" -lc "%RT%" ^
        -o "%ROOT%out\%%s\wasm\plugin.wasm" || exit /b 1
    copy /y "!SRC!\manifest.json" "%ROOT%out\%%s\manifest.json" >nul || exit /b 1
    if exist "!SRC!\images" xcopy /y /q /i "!SRC!\images" "%ROOT%out\%%s\images" >nul
    powershell -NoProfile -ExecutionPolicy Bypass -File "%ROOT%pack.ps1" -Folder "%ROOT%out\%%s" -Bundled "%ROOT%out\bundled" -BundledName libskyplugin_%%s.so || exit /b 1
)
