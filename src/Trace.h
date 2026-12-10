#pragma once
#include <windows.h>

// Opt-in diagnostic log. Off unless the WINPIN_TRACE environment variable names a file when
// WinPin starts; then every line goes to that file with a millisecond timestamp. Used by the
// stress test to see what WinPin did with each click, window and display change.
namespace trace {

void Init();
bool Enabled();
void Log(const wchar_t* fmt, ...);

} // namespace trace

#define WP_TRACE(...) do { if (trace::Enabled()) trace::Log(__VA_ARGS__); } while (0)
