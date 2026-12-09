# Contributing to WinPin

Thanks for helping out. WinPin is a small C++17 Win32 project — keep changes focused.

## Build

```bat
scripts\build.bat
```

See the [README](README.md#building) for the Visual Studio generator alternative.

## Guidelines

- **No new runtime dependencies.** The goal is a single, statically linked `.exe`.
- **Mind the shared-desktop hazards.** WinPin draws windows over other apps. Test against a
  throwaway window (or Windows Sandbox), not your working desktop.
- **Verify visually** when you change drawing or positioning: capture a title bar before/after at
  more than one DPI (100% and 125%+) and on both light and dark title bars.
- Read the "gotchas" section of [docs/HANDOVER.md](docs/HANDOVER.md) before touching overlay,
  hit-testing, or DPI code — several non-obvious Win32 behaviours are documented there.
- Releases and version tags are cut by the maintainer; please don't tag in pull requests.

## Reporting bugs

Include your Windows version/build, display scaling, the app whose title bar is affected (and
whether it has a custom title bar), and a screenshot of the title bar.
