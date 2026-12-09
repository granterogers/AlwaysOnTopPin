#pragma once
#include <windows.h>

namespace dpi {

// GetDpiForWindow is available on Windows 10 1607+, which covers this app's target range.
UINT GetDpiForWindowSafe(HWND hwnd);

// Scales a value expressed at the 96-DPI baseline up to dpiValue.
int Scale(int value, UINT dpiValue);

DWORD GetBuildNumber();
bool IsWindows11OrGreater();

} // namespace dpi
