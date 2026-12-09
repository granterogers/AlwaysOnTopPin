# Changelog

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
