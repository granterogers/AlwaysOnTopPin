#include "Trace.h"
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cwchar>

namespace trace {

namespace {
HANDLE g_file = INVALID_HANDLE_VALUE;
}

void Init() {
    wchar_t path[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(L"WINPIN_TRACE", path, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return;
    g_file = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
}

bool Enabled() {
    return g_file != INVALID_HANDLE_VALUE;
}

void Log(const wchar_t* fmt, ...) {
    if (g_file == INVALID_HANDLE_VALUE) return;
    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t line[1024];
    int head = swprintf_s(line, L"%02u:%02u:%02u.%03u ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    if (head < 0) head = 0;
    va_list args;
    va_start(args, fmt);
    int body = _vsnwprintf_s(line + head, _countof(line) - head - 2, _TRUNCATE, fmt, args);
    va_end(args);
    size_t len = head + (body < 0 ? wcslen(line + head) : static_cast<size_t>(body));
    line[len++] = L'\r';
    line[len++] = L'\n';
    char utf8[3 * _countof(line)];
    int bytes = WideCharToMultiByte(CP_UTF8, 0, line, static_cast<int>(len), utf8, sizeof(utf8), nullptr, nullptr);
    DWORD written = 0;
    if (bytes > 0) WriteFile(g_file, utf8, static_cast<DWORD>(bytes), &written, nullptr);
}

} // namespace trace
