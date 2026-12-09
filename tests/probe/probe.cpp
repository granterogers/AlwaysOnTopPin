// WinPinProbe: prints what WinPin's ButtonLocator sees for one window (UIA walk, chosen
// minimize button, pin cell). Built only with -DWINPIN_BUILD_PROBE=ON; used by the UI matrix.
//   WinPinProbe.exe <hwnd in hex>
#include <windows.h>
#include <objbase.h>
#include <cstdio>
#include <cwchar>
#include <string>
#include "ButtonLocator.h"

int wmain(int argc, wchar_t** argv) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (argc < 2) {
        fwprintf(stderr, L"usage: WinPinProbe <hwnd-hex>\n");
        return 2;
    }
    HWND hwnd = reinterpret_cast<HWND>(static_cast<INT_PTR>(wcstoll(argv[1], nullptr, 16)));
    if (!IsWindow(hwnd)) {
        fwprintf(stderr, L"not a window\n");
        return 1;
    }
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    {
        ButtonLocator locator;
        if (!locator.Init()) {
            fwprintf(stderr, L"UIA init failed\n");
            return 1;
        }
        std::wstring text = locator.Describe(hwnd);
        DWORD written = 0;
        // Plain UTF-16 -> console code page conversion is enough for diagnostics.
        int n = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
        std::string utf8(static_cast<size_t>(n), '\0');
        WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), utf8.data(), n, nullptr, nullptr);
        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr);
    }
    CoUninitialize();
    return 0;
}
