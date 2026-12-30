@echo off
rem Builds the C++ samples and testers into build: route_sample, gdl90_sample, nmea_sample, route_tester, gdl90_tester, nmea_tester
rem Needs Visual Studio (2019 or later) with "Desktop development with C++". For routes over HTTPS: CMakeLists.txt with OpenSSL (vcpkg).
setlocal
set ROOT=%~dp0
set VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe
if not exist "%VSWHERE%" (echo Visual Studio not found & exit /b 1)
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -prerelease -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set VSDIR=%%i
if not exist "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" (echo The C++ tools of Visual Studio not found & exit /b 1)
set PATH=%PATH%;%ProgramFiles(x86)%\Microsoft Visual Studio\Installer
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
if not exist "%ROOT%build" mkdir "%ROOT%build"
call :one route RouteSync sample || exit /b 1
call :one route RouteSync tester || exit /b 1
call :one gdl90 GDL90 sample || exit /b 1
call :one gdl90 GDL90 tester || exit /b 1
call :one nmea NMEA sample || exit /b 1
call :one nmea NMEA tester || exit /b 1
echo Done: %ROOT%build
exit /b 0

:one
cl /nologo /std:c++17 /EHsc /O2 /W4 /utf-8 "%ROOT%%2\cpp\%3.cpp" /Fo"%ROOT%build\%1_%3.obj" /Fe"%ROOT%build\%1_%3.exe" ws2_32.lib
exit /b %errorlevel%
