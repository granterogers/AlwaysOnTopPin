<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/images/banner-dark.png">
    <img alt="WinPin: keep any window on top with one click" src="docs/images/banner-light.png" width="100%">
  </picture>
</p>

<p align="center">
  <a href="https://github.com/granterogers/AlwaysOnTopPin/releases/latest"><img alt="Latest release" src="https://img.shields.io/github/v/release/granterogers/AlwaysOnTopPin?style=flat-square&label=release&color=2563eb"></a>
  <a href="https://github.com/granterogers/AlwaysOnTopPin/releases"><img alt="Downloads" src="https://img.shields.io/github/downloads/granterogers/AlwaysOnTopPin/total?style=flat-square&color=7c3aed"></a>
  <a href="https://github.com/granterogers/AlwaysOnTopPin/actions/workflows/build.yml"><img alt="Build" src="https://img.shields.io/github/actions/workflow/status/granterogers/AlwaysOnTopPin/build.yml?branch=main&style=flat-square&label=build"></a>
  <img alt="Windows 10 and 11" src="https://img.shields.io/badge/Windows-10%20%7C%2011-0078D4?style=flat-square&logo=windows11&logoColor=white">
  <img alt="x64 and ARM64" src="https://img.shields.io/badge/x64%20%7C%20ARM64-native-0f766e?style=flat-square">
  <a href="LICENSE"><img alt="MIT license" src="https://img.shields.io/badge/license-MIT-16a34a?style=flat-square"></a>
</p>

<p align="center">
  <b><a href="#install">Install</a></b> ·
  <a href="#features">Features</a> ·
  <a href="#using-winpin">Using WinPin</a> ·
  <a href="#faq">FAQ</a> ·
  <a href="#uninstall">Uninstall</a> ·
  <a href="#for-developers">For developers</a>
</p>

<br>

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/images/demo-dark.gif">
    <img alt="Clicking the pin keeps a notes window above the browser; clicking it again lets the browser cover it" src="docs/images/demo-light.gif" width="88%">
  </picture>
</p>

<p align="center"><sub>Pin the notes, keep working in the browser: the notes stay on top. One more click and they behave like any other window again.</sub></p>

## Install

Paste this into PowerShell. No admin rights needed, and it takes a few seconds:

```powershell
irm https://github.com/granterogers/AlwaysOnTopPin/releases/latest/download/install.ps1 | iex
```

That's it. WinPin starts right away, starts with Windows from now on, and keeps itself up to
date. Look for the pin in the system tray.

**Or with winget** (submitted to the Windows Package Manager; this works once Microsoft's review
approves the listing):

```powershell
winget install granterogers.WinPin
```

Then run `winpin` in a new terminal window to start it, and tick **Run at Startup** in its tray
menu if you want it to start with Windows.

<details>
<summary><b>Other ways to install</b></summary>

<br>

**From `cmd.exe` or the Run box (Win+R):**

```bat
powershell -NoProfile -ExecutionPolicy Bypass -Command "irm https://github.com/granterogers/AlwaysOnTopPin/releases/latest/download/install.ps1 | iex"
```

**By hand:** download `WinPin.exe` (or `WinPin-arm64.exe` for ARM64 PCs such as Snapdragon
laptops) from the [latest release](https://github.com/granterogers/AlwaysOnTopPin/releases/latest) (its
SHA-256 is listed next to it), put it in any folder you can write to and run it. It updates
itself from there.

**What the installer does:** it downloads the latest `WinPin.exe` (the native ARM64 build on
an ARM64 PC), checks its SHA-256, puts it
in `%LOCALAPPDATA%\Programs\WinPin`, turns on **Run at Startup** and starts it. Running the
command again reinstalls. The folder holds `WinPin.exe` and nothing else.

</details>

## Features

<table>
<tr>
<td width="50%" valign="top">

**📌 One click, any window**<br>
A pin sits next to the minimize button of every window with a title bar. Click it to keep the
window on top; click again to let it go.

</td>
<td width="50%" valign="top">

**🎨 Looks like it was always there**<br>
Same size, glyph weight, hover and pressed looks as the Windows 10/11 caption buttons, in
light, dark, accent-coloured and high-contrast title bars.

</td>
</tr>
<tr>
<td valign="top">

**🔵 Easy to spot**<br>
Pinned windows get a blue pin and a thin blue border that follows Windows 11's rounded
corners, so you always know what is floating.

</td>
<td valign="top">

**🔄 Keeps itself up to date**<br>
Checks GitHub every 15 minutes and installs new versions silently, verified by SHA-256.
No prompts, no reboots, pinned windows stay pinned.

</td>
</tr>
<tr>
<td valign="top">

**🪶 Tiny and self-contained**<br>
One small `.exe` with no runtime to install, no settings files and no logs. It never holds
your apps up, even when one of them freezes.

</td>
<td valign="top">

**🖥️ Sharp at every scale**<br>
Per-monitor DPI aware: crisp at 100 %, 125 %, 150 % and beyond, on mixed-DPI setups, and with
older apps Windows scales for you.

</td>
</tr>
<tr>
<td colspan="2" valign="top">

**⌨️ Keyboard shortcut**<br>
<kbd>Ctrl</kbd>+<kbd>Win</kbd>+<kbd>T</kbd> pins or unpins whatever window you're in, even one
without a pin (full-screen or borderless).

</td>
</tr>
</table>

### How it looks

<table align="center">
<tr><th></th><th>Unpinned</th><th>Hover</th><th>Pinned</th><th>Pinned, hover</th></tr>
<tr>
<th>Light</th>
<td><img src="docs/images/state-light-unpinned.png" alt="Light title bar, unpinned" width="200"></td>
<td><img src="docs/images/state-light-hover.png" alt="Light title bar, hovering the pin" width="200"></td>
<td><img src="docs/images/state-light-pinned.png" alt="Light title bar, pinned" width="200"></td>
<td><img src="docs/images/state-light-pinned-hover.png" alt="Light title bar, pinned, hovering" width="200"></td>
</tr>
<tr>
<th>Dark</th>
<td><img src="docs/images/state-dark-unpinned.png" alt="Dark title bar, unpinned" width="200"></td>
<td><img src="docs/images/state-dark-hover.png" alt="Dark title bar, hovering the pin" width="200"></td>
<td><img src="docs/images/state-dark-pinned.png" alt="Dark title bar, pinned" width="200"></td>
<td><img src="docs/images/state-dark-pinned-hover.png" alt="Dark title bar, pinned, hovering" width="200"></td>
</tr>
</table>

<br>

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/images/apps-dark.png">
    <img alt="WinPin's pin, pinned, on the title bars of ChatGPT, Figma, Notepad++, Obsidian, Microsoft Teams and Microsoft To Do" src="docs/images/apps-light.png" width="92%">
  </picture>
</p>

## Using WinPin

Click a window's pin to keep it on top; click it again to unpin. Or press
<kbd>Ctrl</kbd>+<kbd>Win</kbd>+<kbd>T</kbd> to pin or unpin the window you're in. Right-clicking
a pin does nothing.

Right-click the tray icon for:

| Menu item | What it does |
| --- | --- |
| **Enable/Disable Pin Overlays** | Hides all pins without quitting |
| **Run at Startup** | Starts WinPin when you sign in |
| **Keyboard Shortcut (Ctrl+Win+T)** | Turns the shortcut on or off |
| **Edit Exclusion List...** | Opens a list of apps that should never get a pin (for example games or video players) |
| **Reload Exclusions** | Applies changes to that list without restarting |
| **Check for Updates** | Checks right away instead of waiting for the next 15-minute check |
| **About WinPin** / **Exit** | Shows the version / quits |

<details>
<summary><b>The exclusion list</b></summary>

<br>

`winpin.exclude.txt` sits next to `WinPin.exe` and exists only once you open it from the tray
menu. Put one executable name per line (for example `notepad.exe`); case doesn't matter, and
lines starting with `#` or `;` are comments.

</details>

<details>
<summary><b>Updates in detail</b></summary>

<br>

WinPin checks for a new release a minute after it starts and then every 15 minutes. When there
is one it downloads it next to itself, verifies it against the SHA-256 published with the
release, swaps it in and restarts, silently and in about a second. Pinned windows stay
pinned. Copies under `Program Files` can't update themselves (the installer never puts it
there). Only one WinPin runs per user session.

</details>

## FAQ

<details>
<summary><b>Does it need administrator rights?</b></summary>

<br>

No. It installs and runs as you. The one exception: Windows doesn't let a normal app change
windows that run as administrator, so to pin those, run WinPin as administrator too. WinPin
tells you once if you try.

</details>

<details>
<summary><b>Windows SmartScreen warned me about the download. Is it safe?</b></summary>

<br>

The executable isn't code-signed, so SmartScreen may warn if you download it with a browser.
The one-line installer doesn't trigger this, and it checks the file against the SHA-256 that
GitHub publishes with every release. Every release is built from this repository by GitHub
Actions, and you can always [build it yourself](#for-developers).

</details>

<details>
<summary><b>Which apps does it work with?</b></summary>

<br>

Any window with a title bar: classic Win32 apps, File Explorer, browsers, Electron and
WebView2 apps, WPF, WinForms and Windows 10/11 apps. WinPin finds the real caption buttons with
UI Automation and the window's own hit-testing, so it lines up with custom title bars too, and
moves aside when an app has its own buttons next to minimize (VS Code, Firefox, Teams, Outlook).
Exclusive full-screen games and full-screen video are deliberately left alone.

</details>

<details>
<summary><b>Does it remember which windows I pinned?</b></summary>

<br>

No, on purpose: only you pin windows. A pinned window stays pinned while it's open (and across
WinPin updates), and every window that opens later starts unpinned, even if the app brings back
a window that was pinned before or makes it always-on-top by itself. The one exception is a
dialog of a pinned window: Windows keeps it above its window, so it is on top too.

</details>

<details>
<summary><b>Ctrl+Win+T does something else on my PC</b></summary>

<br>

Windows 11 reserves the Win+T combinations; WinPin takes Ctrl+Win+T back with a keyboard
hook, the way PowerToys does. If another tool (such as PowerToys' own Always On Top, which
uses the same shortcut) should have it, turn WinPin's off in the tray menu: **Keyboard
Shortcut (Ctrl+Win+T)**.

</details>

<details>
<summary><b>Does it run natively on ARM64 (Snapdragon) PCs?</b></summary>

<br>

Yes. Every release has a native ARM64 build, `WinPin-arm64.exe`, and the one-line installer
picks it automatically on an ARM64 PC. It updates itself with ARM64 builds from then on.

</details>

<details>
<summary><b>Does it slow anything down or phone home?</b></summary>

<br>

WinPin uses next to no CPU: it reacts to window events instead of polling, and does its
caption-button lookups on a background thread. Its only network traffic is the update check
against GitHub's releases API. It writes nothing to disk except its own updates (and the
exclusion list, if you create one). Its one setting (the shortcut switch) lives in the
registry under `HKCU\Software\WinPin`.

</details>

## Uninstall

Installed with winget: right-click the tray icon, choose **Exit**, then run
`winget uninstall granterogers.WinPin`.

Installed with the one-line installer:

1. Right-click the tray icon and choose **Exit**.
2. Delete the `%LOCALAPPDATA%\Programs\WinPin` folder.
3. If **Run at Startup** was on, turn it off before step 1, or remove the `WinPin` value under
   `HKCU\Software\Microsoft\Windows\CurrentVersion\Run`.
4. Optionally delete the `HKCU\Software\WinPin` registry key (its settings).

Or all at once, in PowerShell:

```powershell
Stop-Process -Name WinPin -ErrorAction SilentlyContinue
Remove-ItemProperty HKCU:\Software\Microsoft\Windows\CurrentVersion\Run -Name WinPin -ErrorAction SilentlyContinue
Remove-Item HKCU:\Software\WinPin -Recurse -ErrorAction SilentlyContinue
Remove-Item "$env:LOCALAPPDATA\Programs\WinPin" -Recurse -Force
```

## Known limitations

- **Custom title bars**: WinPin finds caption buttons through UI Automation, the window's own
  hit-testing and title-bar info, or a child window that hosts them (new Teams), or as the
  block of page content its hit-testing reports at the title bar's end (Obsidian). A title bar
  that exposes none of these gets the pin placed from the standard 46 px caption-button
  layout, which can be a few pixels off for non-standard bars.
- **Apps with their own buttons beside the caption buttons** (VS Code, Firefox, Teams,
  Outlook, Figma) get the pin moved left to the nearest empty stretch of title bar. WinPin
  learns where those buttons are from the app's hit-testing and UI Automation or, for title
  bars drawn as web content that report neither (new Outlook, new Teams), from the window's
  own pixels. Where no stretch within a few cells is wide enough, a narrower pin goes into
  the nearest gap at least 30 px wide; failing that, the pin stays next to minimize and
  covers the nearest app button (exclude the app if that matters). A busy picture behind the
  title bar (some Outlook themes) can hide where the buttons are.
- **Elevated targets** need WinPin to run elevated too.
- **Exclusive full-screen** apps and games are intentionally not decorated.
- **Pin state is not persisted**: every window that opens while WinPin runs starts unpinned,
  including one an app opens always-on-top by itself (that app setting is undone for a window
  with a pin; pin it again by hand). Only the exclusion list and the shortcut switch persist.
- **Icon font dependency**: the glyph comes from *Segoe Fluent Icons* (Windows 11) or *Segoe MDL2
  Assets* (Windows 10), which ship with Windows.

## For developers

<details>
<summary><b>Building</b></summary>

<br>

Requires MSVC (Visual Studio 2019/2022 or the standalone Build Tools, C++ x64 tools) and
CMake 3.20+.

```bat
scripts\build.bat
```

That locates Visual Studio with `vswhere`, configures a Release build with the NMake generator,
and produces `build\WinPin.exe`. `scripts\build.bat arm64` builds the native ARM64 exe,
`build-arm64\WinPin.exe` (needs the C++ ARM64 build tools; works on x64 and ARM64 PCs). Or, from a Developer prompt with the Visual Studio generator:

```bat
cmake -S . -B build -A x64
cmake --build build --config Release
```

The output is `build\Release\WinPin.exe`. The CRT is linked statically (`/MT`), so the result
runs on a clean machine.

</details>

<details>
<summary><b>How it works</b></summary>

<br>

| Component | Role |
| --- | --- |
| `WindowTracker` | `SetWinEventHook` discovery/lifecycle tracking of eligible windows, de-duplication of twin HWNDs, 500 ms resync timer and 2 s sweep for missed windows; reads the title-bar colour under all pins in one screen capture |
| `ButtonLocator` | Pruned UI Automation walk of the title bar's top-right corner, minimize identified by layout and verified with `WM_NCHITTEST`, on a background thread (a busy or hung app is skipped; a stuck lookup is abandoned), cached per window; DPI-aware geometric estimate until it answers |
| `PinOverlay` | Per-window layered (`WS_EX_LAYERED \| WS_EX_NOACTIVATE`) popup painted with GDI+ via `UpdateLayeredWindow`; native-matched hover/pressed/inactive looks; dark/light ink from the title-bar colour underneath |
| `ZOrder` | Keeps each pin and border directly above its own window in z-order |
| `BorderOverlay` | Click-through layered ring drawn on the window's visible DWM frame when pinned |
| `PinGlyph` | Pin / pinned glyph from the system icon font, centred on its true ink bounds; shared with the tray icon |
| `TopmostToggle` | `SetWindowPos(HWND_TOPMOST / HWND_NOTOPMOST)`, distinguishing UIPI failures from others |
| `TrayIcon`, `Config`, `dpi_utils` | Tray menu; exclusion list, startup toggle and `HKCU\Software\WinPin` (shortcut switch); DPI helpers |
| `GlobalHotkey` | Ctrl+Win+T via `RegisterHotKey`, or a low-level keyboard hook on its own thread where Windows has reserved the combination |
| `Updater`, `Json` | Self-update from GitHub Releases (WinHTTP, SHA-256 via CNG, in-place swap and restart); minimal JSON reader |

For design rationale, gotchas and the roadmap, see [docs/HANDOVER.md](docs/HANDOVER.md).

</details>

<details>
<summary><b>Testing</b></summary>

<br>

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

`tests/features/run-features.ps1` (the **Feature test** workflow) presses Ctrl+Win+T
(also on windows without a pin, and with the shortcut turned off) and checks that
right-clicking a pin does nothing. `tests/apps/run-app.ps1` (the **App repro** workflow)
installs 17 popular apps (Teams, ChatGPT, Slack, Discord, Zoom, Notion, Obsidian, Telegram,
Signal, Figma, VLC, Notepad++, WhatsApp, Outlook, To Do, Calculator...) and checks the pin in
each. The **ARM64** workflow builds and tests the native ARM64 exe on a Windows 11 ARM64 VM.

`tests/update/run-update-test.ps1` (the **Update test** workflow) checks the self-updater end to
end on a throwaway VM: an older build updating from a local fake release and from the real
GitHub release, tampered downloads being refused, the single-instance hand-over, and the
one-line install. It kills WinPin processes and edits the HKCU Run key, so never run it on your
own desktop.

</details>

<details>
<summary><b>Releasing</b></summary>

<br>

Bump `project(WinPin VERSION x.y.z)` in `CMakeLists.txt`, add a `## vx.y.z` section to
`CHANGELOG.md`, and merge to `main`. The **Release** workflow builds and checks `WinPin.exe` and
`WinPin-arm64.exe` and publishes release `vx.y.z` with both exes, their SHA-256 files and
`install.ps1`; installed copies pick it up within 15 minutes. Pushes to `main` that don't change the version publish nothing.

</details>

Issues and pull requests are welcome; please read [CONTRIBUTING.md](CONTRIBUTING.md) first.

## License

[MIT](LICENSE) © 2026 Grant Rogers
