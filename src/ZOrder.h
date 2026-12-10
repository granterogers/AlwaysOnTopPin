#pragma once
#include <windows.h>

namespace zorder {

// Places 'overlay' directly above 'target' in z-order, in the same band (topmost or not) as
// the target. Overlays therefore sit on their own window and are covered, like the window's
// real title bar, by anything stacked above it — instead of floating over every app.
// 'sibling' is the target's other overlay (may be null); it is treated as already part of the
// stack so the two overlays don't keep leap-frogging each other.
// Returns true if it had to move the overlay.
bool StackAbove(HWND overlay, HWND target, HWND sibling);

} // namespace zorder
