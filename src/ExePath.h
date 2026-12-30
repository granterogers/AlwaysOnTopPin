#pragma once
#include <windows.h>
#include <string>

// The path of WinPin's own executable with symbolic links resolved. winget starts a portable
// app through a link in its Links folder, and GetModuleFileName then names the link; the
// updater (which swaps the file in place) and the exclusion list must use the real file.
inline std::wstring RealExePath() {
    std::wstring path(32768, L'\0');
    DWORD n = GetModuleFileNameW(nullptr, &path[0], static_cast<DWORD>(path.size()));
    path.resize(n);
    HANDLE h = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE) return path;
    std::wstring real(32768, L'\0');
    DWORD m = GetFinalPathNameByHandleW(h, &real[0], static_cast<DWORD>(real.size()), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    CloseHandle(h);
    if (m == 0 || m >= real.size()) return path;
    real.resize(m);
    if (real.compare(0, 8, L"\\\\?\\UNC\\") == 0) return L"\\\\" + real.substr(8);
    if (real.compare(0, 4, L"\\\\?\\") == 0) return real.substr(4);
    return real;
}
