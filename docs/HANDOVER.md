# WinPin — Handover

Status as of **v1.0.0**. This document is for whoever (human or AI) picks the project up next.

## 1. What it is

WinPin overlays a pin button beside the minimize button of eligible top-level Windows windows.
Clicking it toggles `WS_EX_TOPMOST` on that window. Pinned windows get a blue pin and a blue
border. Single static C++17 Win32 executable (~270 KB), CMake + MSVC, no dependencies beyond
Windows system DLLs.

Repo: <https://github.com/granterogers/AlwaysOnTopPin> · License: MIT · Releases: `WinPin.exe` + SHA-256.

## 2. Layout

```
src/main.cpp           entry, window classes, GDI+/COM init, hidden message window, 500 ms timer, tray wiring
src/WindowTracker.*    SetWinEventHook tracking, eligibility, de-dup, reposition/toggle, foreground reclaim
src/ButtonLocator.*    UIA minimize-button lookup + geometric fallback; computes the pin cell
src/PinOverlay.*       per-window layered pin cell: paint, hover, hit-testing, click
src/BorderOverlay.*    click-through blue ring on the visible DWM frame when pinned
src/PinGlyph.*         icon-font pin glyph (shared with tray icon)
src/TopmostToggle.*    SetWindowPos TOPMOST/NOTOPMOST + elevation (UIPI) failure detection
src/TrayIcon.*         Shell_NotifyIcon + context menu
src/Config.*           winpin.exclude.txt, run-at-startup registry value
src/dpi_utils.*        effective DPI (monitor DPI for DPI-unaware windows), Scale(), Win11 detect
app.manifest, winpin.rc  Per-Monitor V2 DPI manifest, embedded via the .rc (linker manifest is off)
scripts/build.bat      one-command local build (vswhere -> vcvars64 -> CMake/NMake)
.github/workflows      CI: Windows build of Release, uploads WinPin.exe artifact
docs/images            README screenshots
```

## 3. Building

`scripts\build.bat` -> `build\WinPin.exe`, or
`cmake -S . -B build -A x64 && cmake --build build --config Release` -> `build\Release\WinPin.exe`.
Verify static linking after any CMake change: `dumpbin /dependents WinPin.exe` must list no
`VCRUNTIME140`/`MSVCP140`/`api-ms-win-crt-*`.

## 4. Behaviour in one paragraph

Win event hooks (create/destroy/show/hide/minimize/location/foreground) plus a 500 ms resync
timer keep a map of tracked windows. A window is eligible if visible, `WS_CAPTION`, not cloaked,
non-empty, not a shell/tray/overlay class and not on the exclusion list; windows whose bounds
match an already-tracked window (within 2 px) are treated as duplicates. For each, a pin cell is
placed immediately left of the minimize button (UIA first, geometry fallback). Pin state is
initialised from the window's actual `WS_EX_TOPMOST` bit.

## 5. Hard-won gotchas (read before changing overlay/DPI code)

1. **Transparent layered pixels are click-through.** In a per-pixel-alpha layered window, pixels
   with alpha 0 pass clicks through. The pin cell is filled with alpha=1 black so the *whole* cell is
   hit-testable. Removing that fill shrinks the clickable area to the glyph's ink.
2. **`UpdateLayeredWindow` doesn't touch z-order.** The target becoming topmost can bury its own
   overlay, so every `Paint()` re-asserts `HWND_TOPMOST`, and `WindowTracker` reclaims topmost for all
   overlays on every foreground change.
3. **`WIN32_LEAN_AND_MEAN` strips headers** — include `<objbase.h>`/`<oleauto.h>` before
   `<uiautomation.h>`, and `<shellapi.h>` for the tray.
4. **`GetWindowRect` includes the invisible resize border.** Use
   `DWMWA_EXTENDED_FRAME_BOUNDS` for anything visual (border ring, caption-button geometry).
5. **DPI-unaware windows report 96 DPI** but are stretched to the monitor scale. `dpi::GetDpiForWindowSafe`
   returns the monitor's effective DPI for them. Without this the fallback cell is too small.
6. **`DWMWA_CAPTION_BUTTON_BOUNDS` was unreliable** for DPI-unaware windows in testing; the fallback
   instead assumes 46-logical-px caption buttons flush to the visible frame's right edge, counting
   buttons from `WS_MINIMIZEBOX|WS_MAXIMIZEBOX`.
7. **Static CRT:** newer CMake ignores `string(REPLACE "/MD" "/MT")` (policy CMP0091). Use
   `CMAKE_MSVC_RUNTIME_LIBRARY` set *before* `project()`. The README's "no redistributable" claim depends on it.
8. **Duplicate manifests:** the manifest is embedded via `winpin.rc`; `/MANIFEST:NO` stops the linker adding another (CVT1100).
9. **Glyph source:** hand-drawn vector pins looked bad; the Segoe Fluent Icons / MDL2 glyphs
   (U+E718 pin, U+E840 pinned) are rendered via `GraphicsPath::AddString`, scaled to true ink bounds and
   nudged down 12 % for perceptual centring. Use `static_cast<wchar_t>(0xE718)`, not literal private-use
   characters (they get stripped from source).
10. **Ink colour** is chosen by sampling the screen pixel at the cell's top-left (luma > 150 -> dark ink), so
    it adapts to any app's title-bar colour.
11. **Modern Notepad / WinUI custom title bars** expose only a "Close Tab" button to UIA, so these use the geometric fallback.

## 6. How it was verified (and what wasn't)

Verified:
- Clean builds with both generators; static CRT confirmed via `dumpbin /dependents`; embedded PerMonitorV2 manifest.
- In **Windows Sandbox** (100% clean desktop): 8 real mouse clicks on a demo window's pin produced 8 correct
  alternating toggles; all `SetWindowPos` calls succeeded. Pin positioned as a 58x38 cell directly left of
  minimize at 125% scaling, dark ink on a light title bar, blue + border when pinned.
- Earlier live checks: Chrome (UIA path) and a standard WinForms window.

Not verified / known soft spots:
- Final release exe was **not** re-run in the sandbox after instrumentation was stripped (it is
  byte-identical to a rebuild of the verified source; the stripped lines were temporary logging only).
- Notepad (WinUI) fallback alignment, maximized/snapped windows, multi-monitor mixed DPI, Teams/VS Code/
  Office title bars, and high-contrast themes have **not** been systematically checked.
- Live-desktop click automation is unreliable (other windows steal z-order/focus, and it is disruptive for
  the user). Use Windows Sandbox (`WindowsSandbox.exe` with a `.wsb` mapping the exe read-only and an output
  folder writable; only one sandbox instance can run at a time) or a throwaway window.
  Remember Windows PowerShell 5.1 (`powershell.exe`), not `pwsh`, for inline `Add-Type` C# that uses System.Drawing.

## 7. Releasing

- A user-level hook auto-tags on push to `main`: first push -> `v1.0.0`, every later push to `main` bumps the
  **minor** (v1.1.0, v1.2.0...). **Do not tag manually.** Batch changes into as few pushes to `main` as practical,
  or use PRs and merge when ready.
- To publish: build with `scripts\build.bat`, compute `Get-FileHash build\WinPin.exe`, then
  `gh release create vX.Y.Z build\WinPin.exe --title ... --notes ...` against the tag the hook created.
- Update `CHANGELOG.md` with each release.

## 8. Roadmap / suggested next steps

1. Add a version resource (`VERSIONINFO`) and show the version in tray > About (bug template asks for it).
2. Systematic cross-app test matrix (see "Not verified") — ideally scripted inside Windows Sandbox.
3. Persist pinned windows per exe (optional) and a hotkey toggle for the foreground window.
4. Code-sign the exe to avoid SmartScreen warnings.
5. Smarter placement for custom title bars (e.g. UIA tree heuristics or per-app offsets).
6. Cap UIA cost: the 500 ms timer runs a UIA search per visible tracked window on the UI thread; cache
   the located rect per window and only re-query on size/DPI change if this shows up in profiling.
7. Arm64 build and a MSIX/winget package.

## 9. Environment notes (author's machine)

Windows 11 Pro 26300 (125 % scaling), VS 2022 Build Tools, CMake bundled with VS, `gh` CLI authenticated as
`granterogers`. Untracked local file `image-*.png` is a third-party reference pushpin image used during design;
it is git-ignored and must not be redistributed.
