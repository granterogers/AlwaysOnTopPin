#pragma once
#include <windows.h>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

struct PinPosition {
    RECT rect{0, 0, 0, 0}; // full button-cell rect, same size as the minimize button's own
    bool valid = false;
};

namespace locator_detail {
struct Finder;
struct Worker;
struct Result;
} // namespace locator_detail

// Finds where the pin overlay should sit next to a window's minimize button.
//
// The caption buttons are found with a pruned UI Automation walk of just the window's
// top-right corner (never the whole tree, which for browsers would include page content),
// identified by layout rather than by their localized names, checked against the window's own
// hit-testing, and the result is cached relative to the window's top-right corner. Moving a
// window therefore costs nothing; the buttons are looked up again only when the size, DPI or
// maximized state changes, shortly after a window appears, or occasionally to revalidate. A
// DPI-aware geometric estimate stands in until a lookup has answered, or when it finds nothing.
//
// Lookups ask the window's app (UI Automation, WM_NCHITTEST), so an app that is busy or has
// stopped responding can make them wait. In WinPin they therefore run on a background thread
// (InitAsync): Locate never waits, and the owner gets a message when a lookup has finished.
class ButtonLocator {
public:
    ButtonLocator();
    ~ButtonLocator();

    // Lookups run inline, on the calling thread (diagnostics tools).
    bool Init();
    // Lookups run on a background thread; each finished one is posted to notifyWnd as message
    // msg, whose lParam the owner passes to OnResult.
    bool InitAsync(HWND notifyWnd, UINT msg);

    PinPosition Locate(HWND target);
    // Takes a posted lookup result. Returns the window whose pin position it changed, if any.
    HWND OnResult(LPARAM result);
    // Call regularly (the resync timer): a lookup stuck on an app that stopped answering is
    // abandoned, and that window is left with its last known or estimated layout for a while.
    void CheckWorker();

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
        bool fromUia = false;     // found via UIA / hit-testing rather than estimated
        bool provisional = false; // an estimate shown while the first lookup is under way
        ULONGLONG queriedAt = 0;
        int settleStep = 0;    // settle re-checks done since the window appeared or changed layout
        ULONGLONG retryAt = 0; // a lookup is due but the app was busy: not before this
        int misses = 0;        // lookups in a row that found nothing where an earlier one found the buttons
    };

    void Store(HWND target, const RECT& frame, UINT dpi, bool zoomed, bool found, bool responsive,
               const RECT& minRect, LONG shift, LONG width, LONG height, ULONGLONG now);
    void StartWorker();

    std::unique_ptr<locator_detail::Finder> m_finder; // inline mode
    std::shared_ptr<locator_detail::Worker> m_worker; // background mode
    HWND m_notifyWnd = nullptr;
    UINT m_notifyMsg = 0;

    std::unordered_map<HWND, Cached> m_cache;
    std::unordered_map<HWND, ULONGLONG> m_pending;    // lookups queued or running: when asked
    std::unordered_map<HWND, ULONGLONG> m_avoidUntil; // windows a lookup got stuck on
    std::unordered_map<HWND, int> m_stuckCount;       // how often, for the back-off
};
