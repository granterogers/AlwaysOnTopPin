#pragma once
#include <windows.h>

enum class ToggleResult {
    NowTopmost,
    NowNormal,
    FailedElevated,
    FailedOther,
};

namespace TopmostToggle {

// Flips target's topmost state (currentlyPinned describes the state before the call).
ToggleResult Toggle(HWND target, bool currentlyPinned);

} // namespace TopmostToggle
