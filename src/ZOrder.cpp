#include "ZOrder.h"

namespace zorder {

namespace {
bool IsTopmost(HWND h) {
    return (GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
}
constexpr UINT kFlags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_NOSENDCHANGING;
} // namespace

void StackAbove(HWND overlay, HWND target, HWND sibling) {
    if (!overlay || !IsWindow(target)) return;

    // Window immediately above the target, ignoring the target's own overlays.
    HWND above = GetWindow(target, GW_HWNDPREV);
    while (above && (above == overlay || above == sibling)) {
        if (above == overlay) return; // already directly above the target (or above its sibling)
        above = GetWindow(above, GW_HWNDPREV);
    }

    const bool targetTopmost = IsTopmost(target);
    const bool overlayTopmost = IsTopmost(overlay);

    if (targetTopmost) {
        // Enter the topmost band first; inserting after a topmost window alone does not
        // reliably promote a non-topmost window.
        if (!overlayTopmost) SetWindowPos(overlay, HWND_TOPMOST, 0, 0, 0, 0, kFlags);
        SetWindowPos(overlay, above ? above : HWND_TOPMOST, 0, 0, 0, 0, kFlags);
        return;
    }

    // Target is in the normal band. If nothing non-topmost is above it, it is the top normal
    // window: HWND_NOTOPMOST puts the overlay at the top of the normal band (and clears our
    // topmost bit if we had it). Otherwise insert after the normal window above the target;
    // inserting after a non-topmost window also drops topmost status.
    if (!above || IsTopmost(above)) {
        SetWindowPos(overlay, HWND_NOTOPMOST, 0, 0, 0, 0, kFlags);
    } else {
        SetWindowPos(overlay, above, 0, 0, 0, 0, kFlags);
    }
}

} // namespace zorder
