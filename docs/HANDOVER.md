# WinPin — Handover

Status as of **v2.2.7**. This document is for whoever (human or AI) picks the project up next.

## 1. What it is

WinPin overlays a pin button beside the minimize button of eligible top-level Windows windows.
Clicking it toggles `WS_EX_TOPMOST` on that window. Pinned windows get a blue pin and a blue
border. Single static C++17 Win32 executable, CMake + MSVC, no dependencies beyond Windows system DLLs.
Since v2.0 it updates itself from GitHub Releases and installs with a one-line PowerShell command.

Repo: <https://github.com/granterogers/AlwaysOnTopPin> · License: MIT · Releases: `WinPin.exe` + SHA-256.

## 2. Layout

```
src/main.cpp           entry, window classes, GDI+/COM init, hidden top-level window (gets broadcasts),
                       500 ms timer, tray wiring, display/theme/TaskbarCreated handling
src/WindowTracker.*    SetWinEventHook tracking, eligibility, de-dup, reposition/toggle, foreground reclaim
src/ButtonLocator.*    UIA minimize-button lookup + geometric fallback, on a background worker
                       thread; computes the pin cell
src/PinOverlay.*       per-window layered pin cell: paint, hover, hit-testing, click
src/BorderOverlay.*    click-through blue ring on the visible DWM frame when pinned
src/PinGlyph.*         icon-font pin glyph (shared with tray icon)
src/TopmostToggle.*    SetWindowPos TOPMOST/NOTOPMOST + elevation (UIPI) failure detection
src/TrayIcon.*         Shell_NotifyIcon + context menu (incl. the shortcut switch)
src/Config.*           winpin.exclude.txt (only if the user opens it), run-at-startup registry value,
                       HKCU\Software\WinPin: Hotkey (DWORD); deletes v2.2.0's AlwaysOnTopApps value
src/Hotkey.*           Ctrl+Win+T: RegisterHotKey, else a WH_KEYBOARD_LL hook on its own thread
src/Updater.*          self-update: GitHub latest-release check (1 min after start, then 15 min),
                       download + SHA-256 verify, in-place swap, restart; logs only to WINPIN_TRACE
src/Json.*             minimal JSON reader for the releases API
src/version.h.in       -> build/generated/version.h (version from CMakeLists project VERSION)
src/ZOrder.*           keeps a pin/border directly above its own target window in z-order
src/dpi_utils.*        effective DPI (monitor DPI for DPI-unaware and stale-DPI windows), Scale(), Win11 detect
src/Trace.*            opt-in diagnostic trace (WINPIN_TRACE=<file>); off and free by default
app.manifest, winpin.rc  Per-Monitor V2 DPI manifest, embedded via the .rc (linker manifest is off)
scripts/build.bat      one-command local build (vswhere -> vcvars -> CMake/NMake); `build.bat arm64` -> build-arm64\
scripts/install.ps1    one-line installer (published as a release asset): irm .../install.ps1 | iex
.github/workflows      build.yml: build on main/PRs. release.yml: publish vX from main when new.
                       ui-matrix.yml / update-test.yml: UI matrix and updater test on work branches
                       features.yml: shortcut + right-click test. arm64.yml: native ARM64
                       build, install and tests on the windows-11-arm runner
tests/ui               run-matrix.ps1 (+ Harness.cs, TestWindow.ps1): cross-app UI test, screenshots, report
tests/update           run-update-test.ps1: end-to-end updater + install test (throwaway VM only)
tests/stress           run-stress.ps1 (+ Stress.cs, WindowFarm.ps1, Sampler.ps1): stress test, workflow stress.yml
tests/probe            WinPinProbe.exe (-DWINPIN_BUILD_PROBE=ON): prints what ButtonLocator sees for an HWND
tests/apps             run-app.ps1: WinPin next to 17 real apps installed with winget (Teams, ChatGPT, Slack,
                       Discord, Obsidian, ...), verdict.json per app, workflow apps.yml
tests/features         run-features.ps1: Ctrl+Win+T, right-click on a pin does nothing (builds pinme.exe)
tests/demo             record-demo.ps1 (+ Recorder.cs, article/notes.html): records the README demo on a VM,
                       workflow demo.yml; make-gif.py draws the cursor in and encodes the GIF (Pillow + ffmpeg)
docs/images            README images: banner, demo GIFs, title-bar states, social preview card
```

## 3. Building

`scripts\build.bat` -> `build\WinPin.exe`, or
`cmake -S . -B build -A x64 && cmake --build build --config Release` -> `build\Release\WinPin.exe`.
Verify static linking after any CMake change: `dumpbin /dependents WinPin.exe` must list no
`VCRUNTIME140`/`MSVCP140`/`api-ms-win-crt-*`.

## 4. Behaviour in one paragraph

Win event hooks (create/destroy/show/hide/minimize/location/foreground) plus a 500 ms resync
timer keep a map of tracked windows. A window is eligible if visible, `WS_CAPTION` (or maximized,
resizable and with minimize/maximize boxes: Chromium apps with their own title bar drop
`WS_CAPTION` when maximized), not cloaked,
non-empty, not a shell/tray/overlay class and not on the exclusion list; windows of the same
process whose bounds match an already-tracked window (within 2 px) are treated as duplicates,
unless both are maximized. On every reposition the window must still be decoratable (caption,
not minimized/cloaked, not covering its monitor un-maximized = full-screen), else the pin hides.
The pin cell sits immediately left of minimize (or of close, for close-only windows), found by
`ButtonLocator`: a pruned UIA walk of the top-right corner, minimize picked by name hint or by
layout (rightmost run of equal cells), then checked with `WM_NCHITTEST` and corrected from the
window's own hit-testing if it disagrees. Without a UIA answer: the window's hit-testing (its
minimize replaced by `WM_GETTITLEBARINFOEX`'s when that is clearly wider: classic metrics), then
a child window flush with the frame's top-right corner sized like three caption buttons (new
Teams hosts its buttons in one; Teams answers `HTCLIENT` everywhere); geometric estimate as
last resort. The result is cached
relative to the frame's top-right and re-queried on size/DPI/maximize change (throttled to
300 ms while resizing), again 1 s and 3 s after the window appears or changes layout (custom
title bars finish laying out late), then every 10 s (2 s while on the geometric fallback), never
for hung apps. When the window reports its caption buttons through hit-testing, the cell is slid
left (at most 5 cells) to the nearest stretch that answers `HTCAPTION` and overlaps no
interactive UIA element the corner walk saw (the walk covers 9 cells for this), so it never
covers an app's own title-bar control (VS Code's layout toggles, Firefox's tab list answer
`HTCLIENT`; VS Code's hit-testing is briefly stale after a resize, hence the UIA check). UIA
controls are ignored when hit-testing had to override UIA's minimize (Firefox: its bounds are
wrong). When the window doesn't report its buttons through hit-testing and the default cell
answers `HTCLIENT` (or the buttons are in a host child), the title bar is the app's own
drawing (new Outlook, new Teams, Figma): `DrawnTitleBarContent` captures the window with
`PrintWindow(PW_RENDERFULLCONTENT)` (its own pixels, WebView2 included, nothing on top) and
turns columns of luma edges in the pin's row into blockers alongside UIA's controls. A cell
that answers `HTCAPTION` is left alone (standard frames, Explorer, Terminal), as are
DPI-virtualized windows. If no whole cell fits within 5 cells, the nearest gap of at least
30 logical px gets a narrower pin (`Slide::width`, stored as the cached cell width). The same
slide applies to the geometric estimate when nothing was found. After a lookup of a window
gets stuck, its later lookups skip UIA (`Query::skipUia`, while `m_stuckCount` has it) until
one finds nothing without it: signed-in Teams' UIA blocked every lookup on the owner's PC,
which left it on the estimate for good (v2.2.2's fix never ran). With `WINPIN_TRACE`, each
lookup also logs its decision lines (`locate ... details:`). An estimated cell is only a
standard caption tall and top-anchored, so on a drawn bar it is made tall enough
(`Slide::height`) to be centred on the rows the drawn items span (owner's Teams in v2.2.3:
pin above the avatar and "..."). Tracking also listens for `EVENT_OBJECT_UNCLOAKED`: cloaked windows are ineligible, and
Firefox / Store apps are shown cloaked and uncloaked later.
Each pin and border is stacked directly above its target (`ZOrder`), re-asserted on reposition
and on every foreground change, then every 40 ms for 1.2 s after it (apps that raise themselves
late). Pin state follows the window's real `WS_EX_TOPMOST` bit.

Since v2.1 nothing slow runs on the UI thread. `ButtonLocator` queues lookups to one worker
thread (own COM apartment and UIA client, UIA timeouts 500/1000 ms) and posts results back as
`WM_WINPIN_LOCATED`; until the first result a new window shows a pin at the geometric estimate.
Before a lookup the worker pings the window (`WM_NULL`, 50 ms, `SMTO_ABORTIFHUNG`); a busy app
keeps its last layout and is retried in 1 s. If the worker is stuck on one window for 2.5 s it is
abandoned, a fresh worker takes the queue and that window is skipped for 3 s (doubling each time
it sticks again, up to 30 s). Revalidations
are spread (10 s + per-window jitter up to 5 s). A lookup that finds nothing where an earlier one
found the buttons for the same size/DPI/state keeps the earlier answer and retries (500 ms, 3 times)
before using the estimate; one that finds nothing while the window moved is simply re-run. The
worker reads the frame itself right before and after each lookup (UIA answers in live screen
coordinates) and discards the answer if the window moved in between; a stale queued frame once
left a pin a cell off. Title-bar colour (for ink) is read for all pins
at once with one `BitBlt` per screen band, at most every 5 s per pin or 150 ms after activation
changes. Every 2 s a sweep drops destroyed windows and picks up eligible windows a hook missed.
Clicking a pin on a background window activates it first (needed for `HWND_TOPMOST`, below).
Explorer restarts re-add the tray icon; display, DPI, theme and metric changes re-measure all pins.

## 5. Hard-won gotchas (read before changing overlay/DPI code)

1. **Transparent layered pixels are click-through.** In a per-pixel-alpha layered window, pixels
   with alpha 0 pass clicks through. The pin cell is filled with alpha=1 black so the *whole* cell is
   hit-testable. Removing that fill shrinks the clickable area to the glyph's ink.
2. **Overlays are not topmost any more.** v1.0 made every pin `HWND_TOPMOST`, so a pin floated over
   any window covering its target. Now `zorder::StackAbove` inserts each overlay right after the
   window above its target (entering the topmost band first when the target is topmost, because
   inserting after a topmost window alone doesn't promote a window). Activating a window raises it
   over its pin until the foreground event restacks — an unavoidable few-ms flicker.
   `UpdateLayeredWindow` never changes z-order. Apps that raise their own window on a click
   (`SetWindowPos(HWND_TOP)`, no foreground change: WhatsApp, a 300-400 ms blink before
   v2.2.5) are caught by `EVENT_OBJECT_REORDER`, which Windows reports against the desktop
   window (`OBJID_CLIENT`) for every top-level z-order change: `OnReorder` runs
   `FixStacking` straight away. WinPin's own restacking fires that event too, but by then every
   pin is in place and `StackAbove` does nothing, so there's no loop; a window that re-raises
   itself on every reorder is capped at 20 fixes a second. The click check is
   `ClickWatch` in `tests/ui/Harness.cs` (feature test "clicks (plain|raise)", app test
   `clicks.txt` / `clickGapMs`).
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
    it adapts to any app's title-bar colour. Never use `GetPixel` on the screen DC for this: each call
    waits for DWM (~1 frame, 15-31 ms); with 30 windows that froze the UI thread for >1 s and pin clicks
    landed on the title bar underneath. Batch with one `BitBlt` (no `CAPTUREBLT`, so pins are excluded).
11. **Modern Notepad / WinUI custom title bars** were reported to expose only a "Close Tab" button to UIA.
    They now go through the hit-test path (WinUI title bars answer `WM_NCHITTEST` with `HTMINBUTTON`
    for snap layouts). Not verifiable on the CI images (no modern Notepad on Windows Server): check
    on a Windows 11 client.
12. **Never match caption buttons by English name alone.** "Minimize" is localized; the locator uses
    a name hint (`inimi`) and falls back to layout. Also never trust the first match of a whole-tree
    UIA search: web content can contain "Minimize" buttons, and walking a browser's whole tree
    turns on its full accessibility mode. The walk only descends into elements overlapping the
    title bar's top-right corner.
13. **Firefox's native UIA bounds for its caption buttons are wrong** (28x28 at the wrong x, vs the
    real 57x45 at 125 %); MSAA and `WM_NCHITTEST` are right. Hence the hit-test check.
14. **`WM_NCHITTEST` coordinates** are only trustworthy for per-monitor-aware targets (or at 96 DPI);
    DPI-virtualized targets skip the hit-test path and keep UIA's answer.
15. **Native caption metrics measured on the CI VMs** (Server 2025 = Windows 11 UI, Server 2022 =
    Windows 10 UI): glyphs 10 logical px with 1 px strokes; active ink pure black/white; inactive
    ink luma ~146 (light) / ~121 (dark); Win11 hover is a full-cell ~4-6 % black/white layer
    (Chromium uses ~10 %), Win10 hover 10 % and pressed 20 %. `PinOverlay.cpp`/`PinGlyph.cpp` hold the
    constants.
16. **Test-harness pitfalls:** PowerShell passes `$null` to a .NET `string` parameter as `""`;
    `Graphics.CopyFromScreen` rejects `CaptureBlt` (use `BitBlt` with `SRCCOPY|CAPTUREBLT`, or layered
    windows are missing from screenshots); `Measure` is an alias of `Measure-Object` and shadows a
    function of that name; GitHub's Windows images leave a runner console (and on Server 2022 a
    System Properties dialog) on the desktop — the harness minimizes them first. Never "activate"
    a window with an ALT tap when it is already foreground: that opens its keyboard menu mode and
    eats the next click (looked like a WinPin miss for a whole stress run).
17. **Message-only windows (`HWND_MESSAGE`) get no broadcasts** — no `TaskbarCreated`,
    `WM_DISPLAYCHANGE`, `WM_SETTINGCHANGE`. The hidden window is a hidden top-level
    `WS_EX_TOOLWINDOW` popup for this reason (and `TaskbarCreated` is allowed through UIPI).
18. **`SetWindowPos(HWND_TOPMOST)` is silently ignored** for a window whose process doesn't have
    foreground rights (it returns TRUE). WinPin has them right after the user's click, so it calls
    `SetForegroundWindow(target)` first. Always read back `WS_EX_TOPMOST` rather than trusting the call:
    on Windows 11 even `HWND_NOTOPMOST` occasionally returned TRUE without applying (both times while a
    newly started Windows Terminal was taking the foreground), so `ToggleWindow` re-applies it every
    50 ms, up to 6 times.
19. **`HWND_NOTOPMOST` doesn't move an already non-topmost window**; `ZOrder` uses `HWND_TOP` then.
20. **Stale DPI after a scale change:** some Per-Monitor-V2 windows (WinForms tool windows seen)
    keep returning the old `GetDpiForWindow` while Windows draws their caption at the new DPI, and
    UIA reports the old-size buttons. `GetDpiForWindowSafe` prefers the monitor's DPI when they
    differ, and the locator trusts `WM_GETTITLEBARINFOEX` over UIA in that case.
21. **Never query a window synchronously from the UI thread.** UIA calls into a hung or closing
    app blocked v2.0 for up to 60 s (a closing console window). Use the worker; probe with `WM_NULL` first.
22. **Diagnosing:** set `WINPIN_TRACE=C:\path\trace.log` before starting WinPin to log pin clicks,
    topmost results, foreground changes, lookups (with timings), hides and slow timer ticks.
23. **Web-content title bars (measured with `tests/apps`, Dec 2026):**
    - *New Teams* (`TeamsWebView`): the caption buttons live in a `Chrome_WidgetWin_0` child,
      flush top-right, 3 x 50 x 48 logical px. UIA's TitleBar buttons have empty bounds;
      `WM_NCHITTEST` is `HTCLIENT` everywhere; `DWMWA_CAPTION_BUTTON_BOUNDS` describes hidden
      37 px DWM buttons. The profile avatar sits right next to minimize; signed out (CI), UIA
      reports it, but signed in (owner's PC, v2.2.1) the pin still landed on it and on new
      Outlook's, which is why v2.2.2 reads the drawn pixels. CI can't sign in to either app, so
      `tests/ui` has look-alikes: `web-captionhost` (Teams) and `web-uiabuttons` (Outlook), a
      bell, "..." and avatar drawn left of the caption buttons; the pin must land left of the bell.
      The UIA walk of Teams can block for up to a minute while it loads, so the stuck-lookup
      back-off matters here.
    - *ChatGPT* (current app, package `OpenAI.Codex`, Chromium): reports its buttons through
      hit-testing, but removes `WS_CAPTION` while maximized.
    - *ChatGPT Classic* (`OpenAI.ChatGPT-Desktop`): no UIA caption buttons; hit-testing gives
      classic-metric buttons (43 px at 125 %), `WM_GETTITLEBARINFOEX` the drawn ones (60 px).
    - The Store apps install on the windows-2025 image with
      `winget install --id <StoreId> --source msstore` (9PLM9XGG6VKS = ChatGPT,
      9NT1R1C2HH7J = ChatGPT Classic); windows-2022 has no winget.
    - *Obsidian*: no UIA at all; its buttons (min + close, no maximize) are page content that
      answers `HTCLIENT` between `HTCAPTION` title bar, 1 px of `HTCAPTION` between them.
      `ClientButtonBlock` takes such a block of button-sized `HTCLIENT` islands flush right.
    - Discord's installer starts Discord; apps.yml closes what an installer started. Spotify's
      installer refuses to run elevated, so it isn't in the matrix.
24. **Ctrl+Win+T on Windows 11 24H2** (build 26100): Explorer registers every Win+T variant
    (Ctrl+Win+T, Alt+Win+T, Ctrl+Shift+Win+T all fail in `RegisterHotKey`; Windows 10 leaves
    them free). `GlobalHotkey` then uses a low-level keyboard hook on a dedicated thread (so it
    never waits on the UI thread), swallows the T down/up and sends a filler key (VK 0xFF,
    tagged in `dwExtraInfo`) so the Win release doesn't open Start. The hook posts `WM_HOTKEY`,
    which, unlike a real hotkey, gives WinPin no foreground rights; the target is the foreground
    window already, so the topmost change works anyway.
25. **Right-click on a pin does nothing** (owner's requirement since v2.2.1): `PinOverlay`
    swallows the right-button messages. v2.2.0's pin menu and "Always Pin" rule were removed.
26. **New windows open unpinned** (owner's requirement since v2.2.6: "it always has to be
    manually set by me"). Apps that hide a window on close and show the same HWND again keep
    its `WS_EX_TOPMOST`, and some apps restore their own topmost state. `NoteShown` records
    each top-level `EVENT_OBJECT_SHOW` (a re-show within 1 s of a hide is the same window
    carrying on, e.g. a style change); for 3 s after that `UnpinIfNew` (from `ConsiderWindow`,
    `OnReorder` and the resync tick) sets `HWND_NOTOPMOST` on a tracked window that is topmost.
    Exceptions: a pin click or the shortcut ends the watch; windows open when WinPin starts are
    never in the list (updates and restarts unpin nothing); a window whose visible owner is
    topmost is left alone (Windows makes owned windows of a topmost owner topmost, and
    `HWND_NOTOPMOST` on an owned window also drops its owner). Feature test: "new window",
    "reopen" and "dialog" checks.
27. **ARM64:** `app.manifest` must not name `amd64` (now `*`), or the ARM64 exe fails with a
    side-by-side error. The updater picks its asset at compile time (`_M_ARM64` ->
    `WinPin-arm64.exe`); install.ps1 reads the native architecture from the registry because
    PowerShell itself may be running emulated.

## 6. How it was verified (and what wasn't)

v1.1 was verified with the UI matrix (`tests/ui`, workflow `ui-matrix.yml`) on GitHub-hosted
throwaway VMs — Windows Server 2025 (Windows 11 shell/DWM, build 26100) and Server 2022
(Windows 10 shell/DWM, build 20348), each at 100 % and 125 % (1920x1080), plus a v1.0.0 baseline
on the same harness for before/after screenshots. Per app it records the pin rect vs the native
minimize rect (UIA via the managed client, `WM_GETTITLEBARINFOEX`), real mouse clicks toggling
`WS_EX_TOPMOST` on and off, and zoomed screenshots of unpinned / hover / native hover / pinned /
inactive / maximized states.

Passing in all four configurations: WinForms (light, dark title bar, long title, DPI-unaware,
no-maximize, close-only dialog, tool window), WPF, Notepad (classic), console (conhost), Explorer,
Regedit, Task Manager, Edge, Chrome, Firefox, VS Code, Windows Terminal (Server 2025 only: it
won't launch on the 2022 image). Pin is edge to edge with minimize, same top and height, normal
and maximized. Also: covered window's pin is hidden under the covering window and returns on
activation; Edge F11 hides the pin; minimize/restore; two maximized windows both get pins; idle
CPU 0-16 ms per 5 s (v1.0: 140-270 ms); static CRT checked with `dumpbin /dependents` in CI.

Not verified / known soft spots:
- Windows 11 *client* specifics: modern (WinUI) Notepad, Teams, Office, Settings, and the Win11
  snap-layout flyout interplay. The Server images have no WinUI Notepad.
- Multi-monitor and mixed-DPI moves between monitors (the VM has one display); 150 %+ scaling.
- High-contrast themes; RTL (mirrored) title bars; elevated targets (CI runs everything elevated).
- Long-running behaviour over hours and sleep/resume (the stress test covers minutes, Explorer
  restarts and DPI changes, see below).
- Live-desktop click automation is unreliable and disruptive; use Windows Sandbox (`WindowsSandbox.exe`
  with a `.wsb` mapping the exe read-only and an output folder writable; one instance at a time) or
  the CI matrix. Windows PowerShell 5.1 (`powershell.exe`), not `pwsh`, for inline `Add-Type` C#
  that uses System.Drawing.

v2.1 added the stress test (`tests/stress`, workflow `stress.yml`, both CI images): 30-window
flood, pin-all, rapid toggling, click timing (incl. clicks on background windows), a hung app,
drag, z-order storm, 400-window churn, a timed soak, Explorer restart and a live 100 %/125 %
scale change. It writes a report, screenshots and a WinPin trace. Since v2.1 all phases pass on
both images; see the CHANGELOG for what v2.0 failed.

## 7. Releasing and updates

- **The version lives in `CMakeLists.txt`** (`project(WinPin VERSION x.y.z)`); CMake generates
  `version.h` from it, which feeds the VERSIONINFO resource, the tray tooltip, About and the updater.
- **`release.yml`** runs on every push to `main`: if release `v<version>` doesn't exist yet it
  builds with `scripts\build.bat`, checks static CRT and the embedded version, and publishes the
  release (tag created at that commit) with `WinPin.exe`, `WinPin.exe.sha256`,
  `WinPin-arm64.exe`, `WinPin-arm64.exe.sha256`, `install.ps1` and the version's CHANGELOG
  section (the ARM64 exe is cross-compiled on the x64 runner and machine-checked with dumpbin). So: bump the version + CHANGELOG in the PR, merge, done.
- The user-level hook that auto-tags pushes to `main` (minor bumps) predates this and is not
  needed any more; its tags don't affect the updater, which only looks at the latest *release*.
  Disable it to avoid stray tags. **Don't tag manually.**
- **Updater** (`src/Updater.*`): GET `api.github.com/repos/granterogers/AlwaysOnTopPin/releases/latest`
  (HTTPS only, TLS 1.2+); newer `tag_name` -> download asset `WinPin.exe` to `WinPin.exe.new`
  next to the exe, verify SHA-256 against the asset's API `digest` (fallback: the
  `WinPin.exe.sha256` asset; no hash = no install), check `MZ`; then on the UI thread rename the
  running exe to `.old`, move `.new` into place, start it with `--after-update` and exit. The new
  instance waits on the single-instance mutex (`Local\WinPin.SingleInstance.6f1c2d9e`) for the old
  one, then deletes `.old`. Rolls back if the new exe can't be started. 60 req/h unauthenticated
  API limit per IP is far above 4 checks/h. Logs only to the opt-in `WINPIN_TRACE` file.
- **The install folder holds `WinPin.exe` alone** (owner's requirement since v2.1.1). Don't add
  files next to it: no log, no settings file unless the user opens the exclusion list, and
  `Config::RemoveLegacyFiles` deletes what older versions left (`winpin-update.log`, an
  exclusion list with no entries).
- Test builds (`-DWINPIN_UPDATE_TEST=ON`, `-DWINPIN_VERSION_OVERRIDE=0.9.0`) honour
  `WINPIN_UPDATE_URL`, `WINPIN_UPDATE_FIRST_MS`, `WINPIN_UPDATE_INTERVAL_MS` and allow plain HTTP;
  release builds compile that out. `update-test.yml` uses them with a local fake release.
- Users on v1.x have no updater: they need the install command once.
- Update `CHANGELOG.md` with each release.
- **winget** (`granterogers.WinPin`, portable, x64 + ARM64, command `winpin`): the manifests live
  in `winget/manifests/...` in the same layout as `microsoft/winget-pkgs`; `winget.yml` updates
  winget on a VM, runs `winget validate`, installs from them, starts `winpin` (with
  CreateProcess: ShellExecute can block on a hidden "run this file?" prompt for a downloaded
  file) and uninstalls. The first version (2.2.7) was submitted from the owner's fork
  `granterogers/winget-pkgs` (branch `granterogers.WinPin-2.2.7`); the PR itself must be opened
  from the owner's account. Once the package is accepted and a classic token with `public_repo`
  scope is saved as the `WINGET_TOKEN` secret, `release.yml`'s last step submits each new
  version (winget-releaser); without the secret it is skipped. A winget-installed WinPin still
  updates itself in its winget folder; `winget upgrade` replaces it too, which is harmless.

## 8. Roadmap / suggested next steps

1. Code-sign the exe (SmartScreen) and verify the signature in the updater as well as the SHA-256.
2. Run `tests/ui/run-matrix.ps1` in Windows Sandbox on a Windows 11 client for the apps the Server
   images lack (modern Notepad, Teams, Office, Settings) and at 150 %/mixed DPI.
3. Done in v2.2: Ctrl+Win+T (a configurable shortcut is a possible follow-up). v2.2.0 also had
   a pin right-click menu with a per-app "Always Pin" rule; the owner had it removed in
   v2.2.1: **right-clicking a pin must do nothing.** Don't bring it back without asking.
4. A setting to turn automatic updates off (and a beta channel), if ever wanted.
5. Placement when an app's own title-bar buttons leave no empty cell within 5 cells of minimize
   (the pin then covers the nearest one), and for apps whose hit-testing doesn't distinguish
   buttons from empty title bar.
6. Done in v2.2: native ARM64. Still open: a winget manifest (needs a PR to
   microsoft/winget-pkgs) and code signing.

## 9. Environment notes (author's machine)

Windows 11 Pro 26300 (125 % scaling), VS 2022 Build Tools, CMake bundled with VS, `gh` CLI authenticated as
`granterogers`. Untracked local file `image-*.png` is a third-party reference pushpin image used during design;
it is git-ignored and must not be redistributed.
