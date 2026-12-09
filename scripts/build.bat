@echo off
rem Builds WinPin (Release, static CRT) using the newest Visual Studio / Build Tools install.
rem Output: build\WinPin.exe
setlocal

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (
    echo vswhere.exe not found. Install Visual Studio 2019/2022 or the Build Tools with the "Desktop development with C++" workload.
    exit /b 1
)

set "VSROOT="
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSROOT=%%i"
if not defined VSROOT (
    echo No Visual Studio installation with the C++ x64 tools was found.
    exit /b 1
)

call "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat" || exit /b 1

cd /d "%~dp0.."
cmake -S . -B build -G "NMake Makefiles" -DCMAKE_BUILD_TYPE=Release || exit /b 1
cmake --build build || exit /b 1

echo.
echo Built %CD%\build\WinPin.exe
endlocal
