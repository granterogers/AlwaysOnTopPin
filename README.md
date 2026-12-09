# WinPin

[![Build](https://github.com/granterogers/AlwaysOnTopPin/actions/workflows/build.yml/badge.svg)](https://github.com/granterogers/AlwaysOnTopPin/actions/workflows/build.yml)
[![Release](https://img.shields.io/github/v/release/granterogers/AlwaysOnTopPin)](https://github.com/granterogers/AlwaysOnTopPin/releases/latest)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)
![Platform: Windows 10/11](https://img.shields.io/badge/platform-Windows%2010%20%7C%2011-0078D4)

**A pin button on every window's title bar. Click it and that window stays on top.**

WinPin is a tiny, standalone Windows utility (one ~270 KB `.exe`, no installer, no runtime
to install). It draws a pin next to each window's minimize button; clicking the pin toggles
"always on top" for that window. Pinned windows get a blue pin and a blue border so you can
see at a glance what is floating.

![A pinned window: blue pin beside the minimize button and a blue border](docs/images/window-pinned.png)

| Unpinned | Hover | Pinned |
| :---: | :---: | :---: |
| ![Unpinned](docs/images/titlebar-unpinned.png) | ![Hover](docs/images/titlebar-hover.png) | ![Pinned](docs/images/titlebar-pinned.png) |

## Features

- **One click to pin** — a real caption-button-sized cell, edge to edge with minimize,
  with a hover highlight and a large click target.
- **Clear state** — white (or dark on light title bars) when unpinned, blue when pinned,
  plus a thin blue border around pinned windows.
- **Works everywhere top-level windows have a title bar** — tracked with `SetWinEventHook`,
  so new, moved, minimized and closed windows are handled live, with a 500 ms resync as a
  safety net.
- **DPI-correct** — Per-Monitor V2, including DPI-unaware apps on scaled monitors.
- **Tray icon** — enable/disable, run at startup, edit/reload the exclusion list, exit.
- **Exclusion list** — skip any app by executable name.
- **Tiny and self-contained** — statically linked CRT, single executable.

## Download

Grab `WinPin.exe` from the [latest release](https://github.com/granterogers/AlwaysOnTopPin/releases/latest)
(a SHA-256 checksum is published with each release), put it anywhere, and run it. Look for the
pin icon in the system tray.

> The binary is not code-signed, so Windows SmartScreen may warn the first time you run it.
> You can also build it yourself in a minute — see below.

## Using WinPin

Right-click the tray icon for:

- **Enable/Disable Pin Overlays** — pause everything without exiting
- **Run at Startup** — adds/removes a `HKCU\...\Run` entry
- **Edit Exclusion List...** — opens `winpin.exclude.txt` (next to the .exe) in Notepad
- **Reload Exclusions** — re-reads that file without restarting
- **About WinPin** / **Exit**

### Exclusion list

`winpin.exclude.txt` is created next to the executable on first run. One executable name per
line (e.g. `notepad.exe`), case-insensitive; lines starting with `#` or `;` are comments. Use it
for full-screen games, video players, or anything you never want a pin on.

### Elevated windows

Windows (UIPI) won't let a normal process change the z-order of an administrator window. If
you click the pin on an elevated window you get a one-time tray notice; run WinPin as
administrator to pin those.

## Building

Requires MSVC (Visual Studio 2019/2022 or the standalone Build Tools, C++ x64 tools) and
CMake 3.20+.

```bat
scripts\build.bat
```

That locates Visual Studio with `vswhere`, configures a Release build with the NMake generator,
and produces `build\WinPin.exe`. Or, from a Developer prompt with the Visual Studio generator:

```bat
cmake -S . -B build -A x64
cmake --build build --config Release
```

The output is `build\Release\WinPin.exe`. The CRT is linked statically (`/MT`), so the result
runs on a clean machine.

## Known limitations

- **Custom title bars** (some Electron/Chromium/WinUI apps, e.g. modern Notepad) don't expose
  their caption buttons to UI Automation. WinPin then places the pin geometrically from the
  standard 46 px caption-button layout, which can be a few pixels off for non-standard bars.
- **Elevated targets** need WinPin to run elevated too.
- **Exclusive full-screen** apps and games are intentionally not decorated.
- **Other always-on-top windows**: WinPin keeps its own overlay on top but does not arbitrate
  between unrelated topmost windows, so a pin may occasionally sit beneath one.
- **Pin state is not persisted** across restarts (a window handle from a previous session is
  meaningless); only the exclusion list persists.
- **Icon font dependency**: the glyph comes from *Segoe Fluent Icons* (Windows 11) or *Segoe MDL2
  Assets* (Windows 10), which ship with Windows.

## How it works

| Component | Role |
| --- | --- |
| `WindowTracker` | `SetWinEventHook` discovery/lifecycle tracking of eligible windows, de-duplication of twin HWNDs, 500 ms resync timer |
| `ButtonLocator` | UI Automation lookup of the minimize button, falling back to DPI-aware geometry from DWM frame bounds |
| `PinOverlay` | Per-window layered (`WS_EX_LAYERED \| WS_EX_NOACTIVATE`) topmost popup painted with GDI+ via `UpdateLayeredWindow`; picks dark/light ink from the title-bar colour underneath |
| `BorderOverlay` | Click-through layered ring drawn on the window's visible DWM frame when pinned |
| `PinGlyph` | Pin / pinned glyph from the system icon font, centred on its true ink bounds; shared with the tray icon |
| `TopmostToggle` | `SetWindowPos(HWND_TOPMOST / HWND_NOTOPMOST)`, distinguishing UIPI failures from others |
| `TrayIcon`, `Config`, `dpi_utils` | Tray menu, exclusion list + startup registry toggle, DPI helpers |

For design rationale, gotchas and the roadmap, see [docs/HANDOVER.md](docs/HANDOVER.md).

## Contributing

Issues and pull requests are welcome — please read [CONTRIBUTING.md](CONTRIBUTING.md) first.

## License

[MIT](LICENSE) © 2026 Grant Rogers
