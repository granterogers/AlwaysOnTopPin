cmake_minimum_required(VERSION 3.20)

# Statically link the CRT (/MT) so the .exe needs no Visual C++ redistributable. Set before
# project(): since CMake policy CMP0091 the runtime is chosen via this variable, and
# rewriting /MD inside CMAKE_CXX_FLAGS_* no longer has any effect.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

project(WinPin LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_compile_definitions(
    UNICODE
    _UNICODE
    _WIN32_WINNT=0x0A00
    WINVER=0x0A00
    NOMINMAX
    WIN32_LEAN_AND_MEAN
)

add_executable(WinPin WIN32
    src/main.cpp
    src/WindowTracker.cpp
    src/WindowTracker.h
    src/PinOverlay.cpp
    src/PinOverlay.h
    src/BorderOverlay.cpp
    src/BorderOverlay.h
    src/PinGlyph.cpp
    src/PinGlyph.h
    src/ButtonLocator.cpp
    src/ButtonLocator.h
    src/TopmostToggle.cpp
    src/TopmostToggle.h
    src/TrayIcon.cpp
    src/TrayIcon.h
    src/Config.cpp
    src/Config.h
    src/dpi_utils.cpp
    src/dpi_utils.h
    src/ZOrder.cpp
    src/ZOrder.h
    winpin.rc
)

target_include_directories(WinPin PRIVATE src)

target_link_libraries(WinPin PRIVATE
    user32
    gdi32
    gdiplus
    shell32
    shcore
    shlwapi
    ole32
    oleaut32
    uuid
    uiautomationcore
    dwmapi
    comctl32
    advapi32
)

set_target_properties(WinPin PROPERTIES OUTPUT_NAME "WinPin")

# The app manifest is already embedded via winpin.rc (resource ID 1); suppress the
# linker's own auto-generated manifest to avoid a duplicate-resource link error.
target_link_options(WinPin PRIVATE /MANIFEST:NO)

# Diagnostics probe for the UI test matrix (not shipped). Off by default.
option(WINPIN_BUILD_PROBE "Build WinPinProbe.exe (UI-test diagnostics)" OFF)
if(WINPIN_BUILD_PROBE)
    add_executable(WinPinProbe tests/probe/probe.cpp src/ButtonLocator.cpp src/dpi_utils.cpp)
    target_include_directories(WinPinProbe PRIVATE src)
    target_link_libraries(WinPinProbe PRIVATE user32 ole32 oleaut32 uuid uiautomationcore dwmapi shcore advapi32)
endif()
