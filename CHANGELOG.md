# Changelog

## v2.2.7

- **Ready for winget.** WinPin can now be installed with `winget install granterogers.WinPin`
  (once Microsoft approves the listing). When winget starts WinPin through its `winpin`
  command, WinPin now updates the real file in winget's folder rather than the shortcut winget
  creates.

## v2.2.6

- **New windows always open unpinned.** Only you pin windows. Some apps hide a window when you
  close it and show the same one again when you open "a new one", which brought back the pin
  from before; others make a window always-on-top by themselves. WinPin now takes that off any
  window that opens while it runs. Windows you pinned stay pinned, also through a WinPin update,
  and a dialog of a pinned window still opens above it (Windows requires that).

## v2.2.5

- **The pin no longer blinks when you click inside a window.** Some apps (WhatsApp, for one)
  bring their own window to the front again on every click without Windows
  switching windows, which hid the pin underneath for up to half a second. WinPin now notices
  the moment a window moves to the front and puts the pin back straight away.

## v2.2.4

- **New Teams:** the pin now lines up with Teams' own title-bar buttons instead of sitting
  above them. Where WinPin has to estimate a drawn title bar's buttons, it sizes the pin to
  the row the app draws its buttons in.

## v2.2.3

- **New Teams:** the pin no longer lands on your profile picture there either. Teams' accessibility
  interface can hang for minutes, and WinPin kept retrying it, so it never found Teams' buttons
  and the v2.2.2 fix never kicked in. Once a window's lookup hangs, WinPin now finds the buttons
  without it.
- When WinPin can't find a window's buttons and has to estimate where they are, the pin still
  moves off whatever the app draws in that spot.
- With `WINPIN_TRACE` set, the log now says how each window's buttons were found and what was
  in the pin's way.

## v2.2.2

- **New Outlook and new Teams:** the pin no longer lands on your profile picture. These apps
  draw their title bar as web content and don't say where their own buttons are, so WinPin
  now looks at what the window draws there (the profile picture, the bell, "...") and moves
  the pin to the nearest empty stretch of title bar. If no stretch is wide enough for a whole
  pin, a narrower one goes into the nearest gap between the app's buttons. Figma's menu
  button, which the pin used to cover, is uncovered too.

## v2.2.1

- **Right-clicking a pin does nothing again.** The pin menu and the **Always Pin** feature
  from v2.2.0 are gone, along with the tray menu's **Always on Top Apps**. The saved list
  (`AlwaysOnTopApps` under `HKCU\Software\WinPin`) is deleted when WinPin starts, and no
  window is pinned automatically any more. Ctrl+Win+T stays.

## v2.2.0

- **Keyboard shortcut:** <kbd>Ctrl</kbd>+<kbd>Win</kbd>+<kbd>T</kbd> pins or unpins the active
  window, including windows that get no pin (full-screen, borderless). On Windows 11, where
  Windows reserves the Win+T combinations, WinPin takes the shortcut with a keyboard hook, as
  PowerToys does. It can be turned off in the tray menu.
- **Always pin an app:** right-click a pin for a menu with **Pin on Top/Unpin** and
  **Always Pin *app*.exe**. An always-pinned app's windows are pinned as they open (a click
  still unpins one). The list is in the tray menu under **Always on Top Apps** (click an app
  to remove it) and is kept in `HKCU\Software\WinPin`.
- **Native ARM64 build:** releases now include `WinPin-arm64.exe`. The installer picks it on
  ARM64 PCs (Snapdragon laptops and others), and it updates itself with ARM64 builds.
- **Obsidian:** the pin now sits right beside Obsidian's minimize button. It used to be a
  button's width too far left, because Obsidian draws its buttons as page content that only
  its hit-testing reveals.
- Tested against 17 popular apps on every change (Teams, ChatGPT, ChatGPT Classic, Slack,
  Discord, Zoom, Notion, Obsidian, Telegram, Signal, Figma, VLC, Notepad++, WhatsApp, Outlook,
  Microsoft To Do, Calculator).

## v2.1.2

- **Microsoft Teams (new Teams):** the pin now sits beside Teams' own minimize button, at the
  same height, and left of the profile picture. It used to be drawn too high and on top of the
  avatar, because Teams hosts its window buttons in a child window that reports itself neither
  through UI Automation nor through hit-testing.
- **ChatGPT:** maximized ChatGPT windows now get a pin. The app drops the standard caption
  style while maximized, and WinPin used to skip such windows.
- **ChatGPT Classic:** the pin no longer covers the minimize button. The app reports its
  buttons with the narrower classic metrics; WinPin now uses the buttons Windows actually draws.
- New README with a recorded demo, light and dark artwork, FAQ and uninstall steps.

## v2.1.1

- **WinPin is just `WinPin.exe`.** Nothing else is written next to it any more:
  - no `winpin-update.log` (update activity goes only to the opt-in `WINPIN_TRACE` diagnostic file);
  - no `winpin.exclude.txt` until you open it from the tray menu (**Edit Exclusion List...**).
  - Files older versions left behind (the update log, an exclusion list with no entries) are
    removed when WinPin starts. An exclusion list you have added entries to is kept.
- A caption-button lookup that raced a window move (the window moved while it was being
  measured) is now discarded and repeated; before, it could leave that window's pin one cell
  off until the next lookup.

## v2.1.0

Reliability release from a stress test of v2.0 (50-window floods, ~1,400-window churn,
move/resize/state storms, display and theme changes, a frozen app, an Explorer restart and a
random-use soak, on Windows 11 and Windows 10).

- **Pin clicks register reliably.** WinPin's main thread no longer stalls (up to a second at
  a time with many windows open, once for a full minute), so a pin is back on top of its window
  right after the window is activated and every click is handled at once:
  - Finding the caption buttons (UI Automation and hit-testing) runs on a background thread,
    with a quick check first that the app is responding; a lookup that gets stuck is
    abandoned. The pin uses its last known or estimated position meanwhile.
  - The title-bar colour under the pins is read for all pins in one screen capture every
    few seconds instead of once per pin and repaint (each read waits a screen refresh).
  - Windows that opened together no longer re-check their caption buttons all at once.
  - After a window comes to the front, its pin is re-stacked above it for a moment, as the
    window can be raised after the change is announced.
  - A click toggles from the window's real state, even if something else changed it.
  - A pin or unpin that Windows reports done but doesn't apply (seen while another app
    was taking the foreground) is re-applied until it sticks.
- **Pinning a window in the background works.** Clicking its pin now activates the window,
  as the native caption buttons do; before, Windows silently ignored making another app's
  background window topmost.
- **Windows that open while their app is busy get their pin**, from an estimate at first,
  corrected once the app answers. A sweep every 2 seconds also picks up windows whose events
  were missed and removes pins of windows that are gone.
- **A frozen app no longer stops other windows' pins** from following them.
- **Pins stay put when a caption-button lookup briefly finds nothing** (for example while the
  window is being moved): the last position found is kept and the lookup retried, instead of
  falling back to an estimate.
- **The tray icon comes back after Explorer restarts.**
- **Display, scale and theme changes** re-measure every window's caption buttons and
  repaint every pin. Windows that keep reporting their old DPI after a scale change (seen with
  WinForms tool windows) get a pin sized to the caption buttons actually drawn.

## v2.0.0

WinPin now installs with one command and keeps itself up to date, and the pin looks and
behaves like a native caption button in every app tested.

**Install and updates**
- One-line install (PowerShell, no admin): `irm https://github.com/granterogers/AlwaysOnTopPin/releases/latest/download/install.ps1 | iex`.
  Installs to `%LOCALAPPDATA%\Programs\WinPin`, turns on Run at Startup and starts WinPin.
- Automatic updates: WinPin checks GitHub Releases a minute after starting and every 15
  minutes, downloads new versions silently, verifies their SHA-256 against the digest GitHub
  publishes, swaps itself and restarts (pinned windows stay pinned; no reboot needed).
- **Check for Updates** in the tray menu; the version is shown in About, the tray tooltip and
  the exe's file properties.
- Only one WinPin runs per user session.
- Releases are built and published by GitHub Actions when the version changes on `main`.

**Placement**
- Pins and the pinned border are stacked directly above their own window instead of being
  always-on-top, so a window covering another also covers its pin (pins no longer float over
  other apps).
- Caption buttons are found by layout, not by the English name "Minimize", so non-English
  Windows works; UI Automation results are checked against the window's own hit-testing and
  corrected when they disagree (fixes the pin landing on Firefox's maximize button).
- In apps that put their own buttons beside the caption buttons (VS Code's layout toggles,
  Firefox's tab list) the pin moves left to the nearest empty stretch of title bar instead of
  covering one of them (using the app's own hit-testing and its UI Automation controls to tell
  the two apart, re-checked 1 s and 3 s after the window appears or changes size, since such
  title bars finish laying out a moment later).
- The pin is drawn as a built-in vector pushpin when Windows has neither icon font
  (Segoe Fluent Icons / Segoe MDL2 Assets), as on some Windows Server images; it was blank.
- High-contrast mode: the pin sits beside minimize on standard windows (it landed on the
  maximize button, misled by the much smaller classic button hit areas).
- Close-only dialogs and tool windows get the pin right beside their (narrower) close button
  instead of a guessed position.
- The pin hides while a window is full-screen (browser F11, video players) or has dropped its
  title bar, and comes back afterwards.
- A window that opens maximized while another app is maximized now gets its pin (it was
  mistaken for a duplicate); minimized windows are likewise never treated as duplicates.
- Windows that are shown while cloaked and only uncloaked once painted (Firefox at startup,
  Store apps, windows on another virtual desktop) now get their pin when they appear; they
  could previously be skipped until they were next activated.

**Look**
- Glyph sized to the native minimize / maximize / close glyphs (it was about twice as big and
  clipped on maximized windows).
- Full-cell hover and pressed fills measured from the native Windows 10 / 11 buttons; press
  and release behave like a real button; "Pin on top" / "Unpin" tooltip.
- Unpinned glyph dims when its window is inactive, like the native glyphs.
- Pinned blue uses the Windows 11 light-accent tint on dark title bars for contrast.
- The pinned border follows Windows 11's rounded corners and is drawn inside maximized windows
  (it was off-screen).
- The pin follows the window's real always-on-top state, including when an app sets it itself.

**Efficiency**
- Caption-button positions are cached per window; moving a window costs no UI Automation calls,
  and lookups walk only the title bar's corner (never browser page content). Hung apps are
  never queried. Idle CPU went from ~4 % of a core to ~0.
- Unchanged pins and borders are no longer repainted twice a second.

**Testing**
- `tests/ui`: a cross-app UI matrix (Notepad, Explorer, Regedit, Task Manager, console,
  Edge, Chrome, Firefox, VS Code, Windows Terminal, WinForms/WPF variants, dialogs, tool
  windows; normal / hover / pinned / inactive / maximized; overlap, full-screen,
  minimize/restore, two maximized windows, idle CPU) run on throwaway GitHub-hosted Windows
  VMs by `.github/workflows/ui-matrix.yml` at 100 % and 125 %, with a v1.0.0 baseline.

## v1.0.0

First release.

- Pin button overlaid beside the minimize button of eligible top-level windows; click toggles
  always-on-top.
- Blue pin + blue border on pinned windows; hover highlight; DPI-aware sizing as a standard
  caption-button cell.
- Tray menu: enable/disable, run at startup, edit/reload exclusion list, about, exit.
- Exclusion list (`winpin.exclude.txt`) by executable name.
- UI Automation minimize-button lookup with a geometric fallback anchored on DWM frame bounds
  and monitor DPI (correct for DPI-unaware apps on scaled displays).
- Dark pin ink on light title bars, white on dark.
- Statically linked CRT; single ~270 KB executable.
