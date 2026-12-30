@echo off
rem Builds the sample plugins for Android (arm64-v8a = phones, x86_64 = emulator) with the Android NDK, then per sample
rem  - out\<sample>\android-arm64\libplugin.so, android-x64\libplugin.so  (a package for side-loaded builds: pack.ps1)
rem  - out\bundled\arm64-v8a\libskyplugin_<sample>.so, x86_64\..., <id>.json
rem    (to pack into the app: copy into Skytouch\Plugins\Bundled, or build the app with -p:SkytouchBundledPluginsDir=<out\bundled>)
rem build-android.cmd <sample> [<sample> ...] builds and packs only those.
rem Needs the NDK (Android SDK Manager: "NDK (Side by side)"; ANDROID_NDK_ROOT, else the newest in the Android SDK) and
rem Visual Studio's CMake + Ninja (or cmake / ninja on PATH).
setlocal enabledelayedexpansion
set ROOT=%~dp0
set SAMPLES=sample_ahead trapezoid_llha commands_demo draw_shapes message_box dialog_box pick_on_map show_info toast_types set_route get_route add_data mps mps_udp range_rings xplane_procedures fpf_template fpf_faa fpf_europe fpf_australia fpf_canada fpf_israel fpf_autorouter
if not "%~1"=="" set SAMPLES=%*
if "%ANDROID_NDK_ROOT%"=="" (
    for %%s in ("%ANDROID_SDK_ROOT%" "%ProgramFiles(x86)%\Android\android-sdk" "%LOCALAPPDATA%\Android\Sdk") do (
        if exist "%%~s\ndk" for /f "delims=" %%n in ('dir /b /ad /o-n "%%~s\ndk" 2^>nul') do if "!ANDROID_NDK_ROOT!"=="" set ANDROID_NDK_ROOT=%%~s\ndk\%%n
    )
)
if not exist "%ANDROID_NDK_ROOT%\build\cmake\android.toolchain.cmake" (echo Android NDK not found: set ANDROID_NDK_ROOT & exit /b 1)
echo NDK: %ANDROID_NDK_ROOT%

set CMAKE=cmake
set NINJA=ninja
set VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe
if exist "%VSWHERE%" for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -prerelease -products * -property installationPath`) do set VSDIR=%%i
if exist "%VSDIR%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe" set CMAKE=%VSDIR%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe
if exist "%VSDIR%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe" set NINJA=%VSDIR%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe

for %%a in (arm64-v8a:android-arm64 x86_64:android-x64) do (
    for /f "tokens=1,2 delims=:" %%b in ("%%a") do (
        "%CMAKE%" -S "%ROOT%." -B "%ROOT%build\%%b" -G Ninja -DCMAKE_MAKE_PROGRAM="%NINJA%" -DCMAKE_BUILD_TYPE=Release ^
            -DCMAKE_TOOLCHAIN_FILE="%ANDROID_NDK_ROOT%\build\cmake\android.toolchain.cmake" -DANDROID_ABI=%%b -DANDROID_PLATFORM=android-35 || exit /b 1
        "%CMAKE%" --build "%ROOT%build\%%b" --target %SAMPLES% || exit /b 1
        if not exist "%ROOT%out\bundled\%%b" mkdir "%ROOT%out\bundled\%%b"
        for %%s in (%SAMPLES%) do (
            if not exist "%ROOT%out\%%s\%%c" mkdir "%ROOT%out\%%s\%%c"
            copy /y "%ROOT%build\%%b\%%s\libplugin.so" "%ROOT%out\%%s\%%c\libplugin.so" >nul || exit /b 1
            copy /y "%ROOT%build\%%b\%%s\libplugin.so" "%ROOT%out\bundled\%%b\libskyplugin_%%s.so" >nul || exit /b 1
        )
    )
)
for %%s in (%SAMPLES%) do (
    set SRC=%ROOT%samples\%%s
    if not exist "!SRC!\manifest.json" set SRC=%ROOT%samples\flight_plan_filing\%%s
    copy /y "!SRC!\manifest.json" "%ROOT%out\%%s\manifest.json" >nul || exit /b 1
    if exist "!SRC!\images" xcopy /y /q /i "!SRC!\images" "%ROOT%out\%%s\images" >nul
    powershell -NoProfile -ExecutionPolicy Bypass -File "%ROOT%pack.ps1" -Folder "%ROOT%out\%%s" -Bundled "%ROOT%out\bundled" -BundledName libskyplugin_%%s.so || exit /b 1
)
