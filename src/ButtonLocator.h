#pragma once
#include <windows.h>
#include <string>
#include <unordered_map>
#include <vector>

struct PinPosition {
    RECT rect{0, 0, 0, 0}; // full button-cell rect, same size as the minimize button's own
    bool valid = false;
};

// Finds where the pin overlay should sit next to a window's minimize button.
//
// The caption buttons are found with a pruned UI Automation walk of just the window's
// top-right corner (never the whole tree, which for browsers would include page content),
// identified by layout rather than by their localized names, and the result is cached
// relative to the window's top-right corner. Moving a window therefore costs no UIA calls;
// UIA is re-queried only when the size, DPI or maximized state changes, or occasionally to
// revalidate. A DPI-aware geometric estimate is used when UIA has nothing usable.
class ButtonLocator {
public:
    ButtonLocator();
    ~ButtonLocator();

    bool Init();
    PinPosition Locate(HWND target);
    void Forget(HWND target);
    // Drop every cached layout (after a display, DPI or theme change).
    void ForgetAll();

    // Diagnostics (used by the test probe, not by WinPin itself): every element the UIA walk
    // visits for this window, with what it decided.
    std::wstring Describe(HWND target);

private:
    struct Cached {
        // Pin cell relative to the visible frame: left/right measured back from frame.right,
        // top/bottom down from frame.top (caption buttons are anchored top-right).
        LONG fromRightL = 0, fromRightR = 0, fromTopT = 0, fromTopB = 0;
        LONG frameW = 0, frameH = 0;
        UINT dpi = 0;
        bool zoomed = false;
        bool fromUia = false; // found via UIA / hit-testing rather than estimated
        ULONGLONG queriedAt = 0;
        int settleStep = 0;   // settle re-checks done since the window appeared or changed layout
        ULONGLONG retryAt = 0; // a query is due but the app was busy: not before this
    };

    // Whether target's UI thread answers at once. A busy or hung app would otherwise stall
    // WinPin inside UI Automation or hit-testing until it recovers. A thread that doesn't
    // answer is not asked again for a while, so one busy app with many windows costs one wait.
    bool Responsive(HWND target, ULONGLONG now);

    // controls (optional): bounds of the app's own interactive elements seen in the strip.
    bool FindMinimizeViaUia(HWND target, const RECT& frame, UINT dpi, RECT& outMin,
                            std::vector<RECT>* controls, std::wstring* trace = nullptr);
    // UIA, checked (and if needed corrected) by hit-testing; false if neither finds the buttons.
    // reportsButtons: the window answers WM_NCHITTEST with caption-button codes, so its
    // hit-testing can also tell empty title bar (HTCAPTION) from its own controls (HTCLIENT).
    // controls: the app's own title-bar controls according to UIA (empty when UIA's bounds
    // for this window can't be trusted).
    bool FindButton(HWND target, const RECT& frame, UINT dpi, RECT& outMin, bool& reportsButtons,
                    std::vector<RECT>& controls, std::wstring* trace = nullptr);
    RECT GeometricMinimize(HWND target, const RECT& frame, UINT dpi);

    void* m_uia = nullptr;          // IUIAutomation*
    void* m_cacheRequest = nullptr; // IUIAutomationCacheRequest*
    void* m_walker = nullptr;       // IUIAutomationTreeWalker*
    std::unordered_map<HWND, Cached> m_cache;
    std::unordered_map<DWORD, ULONGLONG> m_busyThreadUntil; // thread id -> don't ask before
};
