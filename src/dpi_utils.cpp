#include "dpi_utils.h"
#include <shellscalingapi.h>
#include <cstdlib>

namespace dpi {

UINT GetDpiForWindowSafe(HWND hwnd) {
    // A DPI-unaware window reports 96 no matter what, yet DWM bitmap-stretches it to the
    // monitor's real scale — so its caption buttons are physically bigger than 96-DPI metrics
    // suggest. For those windows the monitor's effective DPI is the true on-screen scale.
    DPI_AWARENESS_CONTEXT ctx = GetWindowDpiAwarenessContext(hwnd);
    if (ctx && GetAwarenessFromDpiAwarenessContext(ctx) == DPI_AWARENESS_UNAWARE) {
        HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        UINT dpiX = 0, dpiY = 0;
        if (mon && SUCCEEDED(GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &dpiX, &dpiY)) && dpiX) {
            return dpiX;
        }
    }
    UINT value = GetDpiForWindow(hwnd);
    return value ? value : 96;
}

int Scale(int value, UINT dpiValue) {
    return MulDiv(value, static_cast<int>(dpiValue), 96);
}

DWORD GetBuildNumber() {
    HKEY hKey;
    DWORD build = 0;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", 0,
                       KEY_READ, &hKey) == ERROR_SUCCESS) {
        wchar_t buf[32] = {};
        DWORD size = sizeof(buf);
        DWORD type = 0;
        if (RegQueryValueExW(hKey, L"CurrentBuildNumber", nullptr, &type,
                              reinterpret_cast<LPBYTE>(buf), &size) == ERROR_SUCCESS) {
            build = static_cast<DWORD>(_wtoi(buf));
        }
        RegCloseKey(hKey);
    }
    return build;
}

bool IsWindows11OrGreater() {
    static const DWORD build = GetBuildNumber();
    return build >= 22000;
}

} // namespace dpi
