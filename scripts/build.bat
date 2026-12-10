@echo off
rem Builds WinPin (Release, static CRT) using the newest Visual Studio / Build Tools install.
rem   scripts\build.bat          x64:   build\WinPin.exe
rem   scripts\build.bat arm64    ARM64: build-arm64\WinPin.exe (on an x64 or an ARM64 machine)
setlocal

set "ARCH=%~1"
if "%ARCH%"=="" set "ARCH=x64"
if /i "%ARCH%"=="x64" (
    set "COMPONENT=Microsoft.VisualStudio.Component.VC.Tools.x86.x64"
    set "OUT=build"
) else if /i "%ARCH%"=="arm64" (
    set "COMPONENT=Microsoft.VisualStudio.Component.VC.Tools.ARM64"
    set "OUT=build-arm64"
) else (
    echo Unknown architecture "%ARCH%": use x64 or arm64.
    exit /b 1
)

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (
    echo vswhere.exe not found. Install Visual Studio 2019/2022 or the Build Tools with the "Desktop development with C++" workload.
    exit /b 1
)

set "VSROOT="
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires %COMPONENT% -property installationPath`) do set "VSROOT=%%i"
if not defined VSROOT (
    echo No Visual Studio installation with the C++ %ARCH% tools was found.
    exit /b 1
)

rem Native tools where the machine matches the target, cross tools otherwise.
set "VCVARS=vcvars64.bat"
if /i "%ARCH%"=="arm64" (
    if /i "%PROCESSOR_ARCHITECTURE%"=="ARM64" (set "VCVARS=vcvarsarm64.bat") else (set "VCVARS=vcvarsamd64_arm64.bat")
) else (
    if /i "%PROCESSOR_ARCHITECTURE%"=="ARM64" set "VCVARS=vcvarsarm64_amd64.bat"
)
call "%VSROOT%\VC\Auxiliary\Build\%VCVARS%" || exit /b 1

cd /d "%~dp0.."
cmake -S . -B %OUT% -G "NMake Makefiles" -DCMAKE_BUILD_TYPE=Release || exit /b 1
cmake --build %OUT% || exit /b 1

echo.
echo Built %CD%\%OUT%\WinPin.exe
endlocal
