@echo off
rem Builds mps_udp_send.exe in this folder. Needs Visual Studio with "Desktop development with C++".
setlocal
cd /d "%~dp0"
set VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe
if not exist "%VSWHERE%" (echo vswhere.exe not found: install Visual Studio & exit /b 1)
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -prerelease -products * -property installationPath`) do set VSDIR=%%i
if not exist "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" (echo MSVC not found in "%VSDIR%" & exit /b 1)
set PATH=%PATH%;%ProgramFiles(x86)%\Microsoft Visual Studio\Installer
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1

cl /nologo /std:c++17 /EHsc /W4 /O2 /MT mps_udp_send.cpp /Fe:mps_udp_send.exe /link ws2_32.lib
set RESULT=%ERRORLEVEL%
if exist mps_udp_send.obj del mps_udp_send.obj
exit /b %RESULT%
