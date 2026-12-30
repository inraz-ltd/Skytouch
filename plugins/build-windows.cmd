@echo off
rem Builds the sample plugins for Windows x64 (out\<sample>\win-x64\plugin.dll) and packs them (out\<id>.skyplugin).
rem build-windows.cmd <sample> [<sample> ...] builds and packs only those.
rem Needs Visual Studio (2022 or later) with "Desktop development with C++" (MSVC + CMake + Ninja).
setlocal enabledelayedexpansion
set ROOT=%~dp0
set SAMPLES=sample_ahead trapezoid_llha commands_demo draw_shapes message_box dialog_box pick_on_map show_info toast_types set_route get_route add_data mps mps_udp range_rings xplane_procedures fpf_template fpf_faa fpf_europe fpf_australia fpf_canada fpf_israel fpf_autorouter
if not "%~1"=="" set SAMPLES=%*
set VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe
if not exist "%VSWHERE%" (echo vswhere.exe not found: install Visual Studio & exit /b 1)
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -prerelease -products * -property installationPath`) do set VSDIR=%%i
if not exist "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" (echo MSVC not found in "%VSDIR%" & exit /b 1)
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1

cmake -S "%ROOT%." -B "%ROOT%build\win-x64" -G Ninja -DCMAKE_BUILD_TYPE=Release || exit /b 1
cmake --build "%ROOT%build\win-x64" --target %SAMPLES% || exit /b 1
for %%s in (%SAMPLES%) do (
    set SRC=%ROOT%samples\%%s
    if not exist "!SRC!\manifest.json" set SRC=%ROOT%samples\flight_plan_filing\%%s
    if not exist "%ROOT%out\%%s\win-x64" mkdir "%ROOT%out\%%s\win-x64"
    copy /y "%ROOT%build\win-x64\%%s\plugin.dll" "%ROOT%out\%%s\win-x64\plugin.dll" >nul || exit /b 1
    copy /y "!SRC!\manifest.json" "%ROOT%out\%%s\manifest.json" >nul || exit /b 1
    if exist "!SRC!\images" xcopy /y /q /i "!SRC!\images" "%ROOT%out\%%s\images" >nul
    powershell -NoProfile -ExecutionPolicy Bypass -File "%ROOT%pack.ps1" -Folder "%ROOT%out\%%s" || exit /b 1
)
