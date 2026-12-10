# WinPin

[![Build](https://github.com/granterogers/AlwaysOnTopPin/actions/workflows/build.yml/badge.svg)](https://github.com/granterogers/AlwaysOnTopPin/actions/workflows/build.yml)
[![Release](https://img.shields.io/github/v/release/granterogers/AlwaysOnTopPin)](https://github.com/granterogers/AlwaysOnTopPin/releases/latest)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)
![Platform: Windows 10/11](https://img.shields.io/badge/platform-Windows%2010%20%7C%2011-0078D4)

**A pin button on every window's title bar. Click it and that window stays on top.**

WinPin is a tiny, standalone Windows utility (one small `.exe`, no runtime to install) that
keeps itself up to date. It draws a pin next to each window's minimize button; clicking the pin toggles
"always on top" for that window. Pinned windows get a blue pin and a blue border so you can
see at a glance what is floating.

![A pinned window: blue pin beside the minimize button and a blue border](docs/images/window-pinned.png)

| Unpinned | Hover | Pinned |
| :---: | :---: | :---: |
| ![Unpinned](docs/images/titlebar-unpinned.png) | ![Hover](docs/images/titlebar-hover.png) | ![Pinned](docs/images/titlebar-pinned.png) |

## Features

- **Looks native** — a real caption-button cell, edge to edge with minimize, with the same
  glyph weight, hover / pressed fills and inactive dimming as the Windows 10/11 buttons, and a
  tooltip.
- **Clear state** — black or white (matching the title bar) when unpinned, blue when pinned,
  plus a thin blue border around pinned windows that follows Windows 11's rounded corners.
- **Stays with its window** — a pin is covered by whatever covers its window, and hides while
  the window is full-screen.
- **Works everywhere top-level windows have a title bar** — tracked with `SetWinEventHook`,
  so new, moved, minimized and closed windows are handled live, with a 500 ms resync and a
  2 s sweep for missed windows as a safety net. A busy or frozen app never holds WinPin up.
- **DPI-correct** — Per-Monitor V2, including DPI-unaware apps on scaled monitors.
- **Tray icon** — enable/disable, run at startup, edit/reload the exclusion list, exit.
- **Exclusion list** — skip any app by executable name.
- **Keeps itself up to date** — checks GitHub Releases every 15 minutes and installs new
  versions silently (verified by SHA-256), then restarts itself; no reboot ever needed.
- **Tiny and self-contained** — statically linked CRT, single executable.

## Install

Paste this into PowerShell (no admin rights needed):

```powershell
irm https://github.com/granterogers/AlwaysOnTopPin/releases/latest/download/install.ps1 | iex
```

From `cmd.exe` or the Run box (Win+R):

```bat
powershell -NoProfile -ExecutionPolicy Bypass -Command "irm https://github.com/granterogers/AlwaysOnTopPin/releases/latest/download/install.ps1 | iex"
```

It downloads the latest `WinPin.exe`, checks its SHA-256, installs it to
`%LOCALAPPDATA%\Programs\WinPin`, turns on **Run at Startup** and starts it. Look for the pin
icon in the system tray. Run the same command again at any time to reinstall. The folder holds
`WinPin.exe` and nothing else: WinPin keeps no logs or settings files beside it.

Prefer a plain download? Grab `WinPin.exe` from the
[latest release](https://github.com/granterogers/AlwaysOnTopPin/releases/latest) (with its
SHA-256), put it in a folder you can write to, and run it. It updates itself from there.

> The binary is not code-signed, so Windows SmartScreen may warn if you download it with a
> browser. You can also build it yourself in a minute — see below.

### Updates

WinPin checks for a new release a minute after it starts and then every 15 minutes. When there
is one it downloads it next to itself, verifies it against the SHA-256 GitHub publishes for the
release, swaps it in and restarts — silently, in about a second, with pinned windows staying
pinned. **Check for Updates** in the tray menu checks right away and tells you the result. Update
activity is not logged to disk unless you turn on the diagnostic trace (see Testing). WinPin needs to be in a folder it can
write to (the install command takes care of that); copies under `Program Files` can't update
themselves. Only one WinPin runs per user session.

## Using WinPin

Right-click the tray icon for:

- **Enable/Disable Pin Overlays** — pause everything without exiting
- **Run at Startup** — adds/removes a `HKCU\...\Run` entry
- **Edit Exclusion List...** — opens `winpin.exclude.txt` (next to the .exe) in Notepad,
  creating it the first time
- **Reload Exclusions** — re-reads that file without restarting
- **Check for Updates** — check GitHub now instead of waiting for the next 15-minute check
- **About WinPin** (shows the version) / **Exit**

### Exclusion list

`winpin.exclude.txt` sits next to the executable and exists only once you open it from the tray
menu (WinPin creates nothing on its own; an empty list left by an older version is removed at
start). One executable name per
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

- **Custom title bars**: WinPin finds caption buttons through UI Automation, checked against
  the window's own hit-testing. A title bar that exposes neither gets the pin placed from the
  standard 46 px caption-button layout, which can be a few pixels off for non-standard bars.
- **Apps with their own buttons beside the caption buttons** (VS Code, Firefox) get the pin
  moved left to the nearest empty stretch of title bar — when the app reports which parts of its
  title bar are buttons (through hit-testing and UI Automation). If there is no room within a few cells, the pin stays next to minimize
  and covers the nearest app button (exclude the app if that matters).
- **Elevated targets** need WinPin to run elevated too.
- **Exclusive full-screen** apps and games are intentionally not decorated.
- **Pin state is not persisted** across restarts (a window handle from a previous session is
  meaningless); only the exclusion list persists.
- **Icon font dependency**: the glyph comes from *Segoe Fluent Icons* (Windows 11) or *Segoe MDL2
  Assets* (Windows 10), which ship with Windows.

## How it works

| Component | Role |
| --- | --- |
| `WindowTracker` | `SetWinEventHook` discovery/lifecycle tracking of eligible windows, de-duplication of twin HWNDs, 500 ms resync timer and 2 s sweep for missed windows; reads the title-bar colour under all pins in one screen capture |
| `ButtonLocator` | Pruned UI Automation walk of the title bar's top-right corner, minimize identified by layout and verified with `WM_NCHITTEST`, on a background thread (a busy or hung app is skipped; a stuck lookup is abandoned), cached per window; DPI-aware geometric estimate until it answers |
| `PinOverlay` | Per-window layered (`WS_EX_LAYERED \| WS_EX_NOACTIVATE`) popup painted with GDI+ via `UpdateLayeredWindow`; native-matched hover/pressed/inactive looks; dark/light ink from the title-bar colour underneath |
| `ZOrder` | Keeps each pin and border directly above its own window in z-order |
| `BorderOverlay` | Click-through layered ring drawn on the window's visible DWM frame when pinned |
| `PinGlyph` | Pin / pinned glyph from the system icon font, centred on its true ink bounds; shared with the tray icon |
| `TopmostToggle` | `SetWindowPos(HWND_TOPMOST / HWND_NOTOPMOST)`, distinguishing UIPI failures from others |
| `TrayIcon`, `Config`, `dpi_utils` | Tray menu, exclusion list + startup registry toggle, DPI helpers |
| `Updater`, `Json` | Self-update from GitHub Releases (WinHTTP, SHA-256 via CNG, in-place swap and restart); minimal JSON reader |

For design rationale, gotchas and the roadmap, see [docs/HANDOVER.md](docs/HANDOVER.md).

## Testing

`tests/ui/run-matrix.ps1` drives real apps, clicks the pin and measures it against the native
caption buttons, writing a report and screenshots. It moves the mouse and opens/closes apps, so
run it only in a throwaway session (Windows Sandbox or a VM); the **UI matrix** workflow runs it
on GitHub-hosted Windows VMs at 100 % and 125 %.

`tests/stress/run-stress.ps1` (the **Stress test** workflow) floods, churns and storms 50+
windows, changes display scale, resolution and theme, freezes an app, restarts Explorer and
runs a random-use soak, while sampling WinPin's CPU, memory, handles and responsiveness. On a
work branch it builds and tests that branch; run by hand it tests the latest release.

Setting the environment variable `WINPIN_TRACE` to a file path before starting WinPin makes it
log what it does (windows tracked, caption-button lookups, pin clicks, display changes) to that
file; the stress test uses this.

`tests/update/run-update-test.ps1` (the **Update test** workflow) checks the self-updater end to
end on a throwaway VM: an older build updating from a local fake release and from the real
GitHub release, tampered downloads being refused, the single-instance hand-over, and the
one-line install. It kills WinPin processes and edits the HKCU Run key, so never run it on your
own desktop.

## Releasing

Bump `project(WinPin VERSION x.y.z)` in `CMakeLists.txt`, add a `## vx.y.z` section to
`CHANGELOG.md`, and merge to `main`. The **Release** workflow builds and checks `WinPin.exe` and
publishes release `vx.y.z` with the exe, its SHA-256 and `install.ps1`; installed copies pick it
up within 15 minutes. Pushes to `main` that don't change the version publish nothing.

## Contributing

Issues and pull requests are welcome — please read [CONTRIBUTING.md](CONTRIBUTING.md) first.

## License

[MIT](LICENSE) © 2026 Grant Rogers
