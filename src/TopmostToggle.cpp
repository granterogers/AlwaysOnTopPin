#include "TopmostToggle.h"

namespace {

bool ProcessIsElevated(HANDLE hProcess) {
    if (!hProcess) return false;
    HANDLE hToken = nullptr;
    if (!OpenProcessToken(hProcess, TOKEN_QUERY, &hToken)) return false;

    TOKEN_ELEVATION elevation{};
    DWORD size = sizeof(elevation);
    bool elevated = false;
    if (GetTokenInformation(hToken, TokenElevation, &elevation, sizeof(elevation), &size)) {
        elevated = elevation.TokenIsElevated != 0;
    }
    CloseHandle(hToken);
    return elevated;
}

bool IsElevationMismatch(HWND target) {
    DWORD pid = 0;
    GetWindowThreadProcessId(target, &pid);
    if (pid == 0) return false;

    HANDLE hTarget = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    bool targetElevated = ProcessIsElevated(hTarget);
    if (hTarget) CloseHandle(hTarget);
    if (!targetElevated) return false;

    bool selfElevated = ProcessIsElevated(GetCurrentProcess());
    return !selfElevated;
}

} // namespace

namespace TopmostToggle {

ToggleResult Toggle(HWND target, bool currentlyPinned) {
    HWND insertAfter = currentlyPinned ? HWND_NOTOPMOST : HWND_TOPMOST;
    SetLastError(0);
    BOOL ok = SetWindowPos(target, insertAfter, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    if (!ok) {
        return IsElevationMismatch(target) ? ToggleResult::FailedElevated : ToggleResult::FailedOther;
    }
    return currentlyPinned ? ToggleResult::NowNormal : ToggleResult::NowTopmost;
}

} // namespace TopmostToggle
