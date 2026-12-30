#pragma once
#include <windows.h>
#include <unordered_map>
#include <unordered_set>
#include <memory>
#include <functional>
#include "PinOverlay.h"
#include "BorderOverlay.h"
#include "ButtonLocator.h"

class Config;

// Posted to the tracker's message window when a background caption-button lookup finishes.
#define WM_WINPIN_LOCATED (WM_APP + 3)

// Owns SetWinEventHook subscriptions, window eligibility checks, and the HWND -> PinOverlay map.
class WindowTracker {
public:
    WindowTracker(HINSTANCE hInstance, Config& config);
    ~WindowTracker();

    // msgWnd receives WM_WINPIN_LOCATED; pass it to OnLocated.
    void Start(HWND msgWnd);
    void Stop();
    void OnLocated(LPARAM result);

    void SetEnabled(bool enabled);
    bool IsEnabled() const { return m_enabled; }

    // Re-validates all tracked windows and re-enumerates the desktop for newly eligible ones.
    // Used at startup, after a config reload, and when re-enabling after being disabled.
    void RescanAll();

    // Re-locates and repositions the overlay for every currently visible tracked window, and
    // every few ticks sweeps for windows whose events were missed (see Sweep).
    void OnTimerTick();

    // The display configuration, DPI or theme changed: re-measure every window's caption
    // buttons and repaint every overlay.
    void OnDisplayChanged();

    // Ctrl+Win+T: pins or unpins the active window.
    void ToggleForeground();

    std::function<void()> OnElevationFailure;

private:
    struct Tracked {
        std::unique_ptr<PinOverlay> overlay;
        std::unique_ptr<BorderOverlay> border;
        bool visible = false;
    };

    static void CALLBACK WinEventProcThunk(HWINEVENTHOOK hook, DWORD event, HWND hwnd,
                                            LONG idObject, LONG idChild, DWORD threadId, DWORD eventTime);
    static BOOL CALLBACK EnumWindowsProcThunk(HWND hwnd, LPARAM lParam);

    void HandleEvent(DWORD event, HWND hwnd, LONG idObject, LONG idChild);
    void ConsiderWindow(HWND hwnd);
    void RestackAll();
    void SetForeground(HWND hwnd);
    bool IsDuplicateOfTracked(HWND hwnd) const;

    bool IsEligible(HWND hwnd) const;
    bool IsDecoratableNow(HWND hwnd) const;
    void AddWindow(HWND hwnd);
    void RemoveWindow(HWND hwnd);
    void UpdateVisibility(HWND hwnd, bool visible);
    void RepositionOverlay(HWND hwnd);
    void ToggleWindow(HWND hwnd);

    // Only the owner pins windows. A window that opens while WinPin runs starts out normal,
    // even if it comes up always-on-top: apps that hide a window on close and show the same
    // one again later bring back its old topmost state, and some apps restore their own. For
    // a few seconds after a window appears, WinPin takes that state off again, unless the
    // owner pinned it meanwhile or it belongs to a window that is itself on top (a dialog of a
    // pinned window has to stay above it). Windows open when WinPin starts are left alone, so
    // an update or restart unpins nothing.
    void NoteShown(HWND hwnd);
    void UnpinIfNew(HWND hwnd);
    void UnpinNewWindows();

    // Safety net for missed WinEvents (they are dropped when a burst outruns the queue, and
    // apps can show or destroy windows in ways that don't raise them): forgets windows that
    // no longer exist, picks up visible eligible windows that aren't tracked, and shows pins
    // for tracked windows that are visible again.
    void Sweep();
    static BOOL CALLBACK SweepProcThunk(HWND hwnd, LPARAM lParam);
    void SweepWindow(HWND hwnd);

    // For a moment after a foreground change, keep checking that every pin is still directly
    // above its window: the newly activated window can be raised after the change is
    // announced, which would leave its own pin underneath it until the next resync.
    // Reads the title-bar colour under every visible pin in one screen capture, when any is
    // due (see PinOverlay::BackgroundDue) or force is set.
    void SampleBackgrounds(bool force);

    void StartRestackBurst();
    void OnRestackBurst();
    // Puts every shown pin (and border) directly above its window again if something came
    // between them; returns how many pins had to move. why names the cause in the trace.
    unsigned FixStacking(const wchar_t* why, ULONGLONG elapsed);
    // A top-level window changed place in the z-order (EVENT_OBJECT_REORDER on the desktop):
    // apps such as WhatsApp raise their own window when it is clicked, which buries its pin
    // without any foreground change, so the pin is put back on top at once.
    void OnReorder();
    static void CALLBACK RestackBurstProc(HWND, UINT, UINT_PTR, DWORD);

    // Re-applies a pin/unpin that Windows reported done but didn't apply (seen while another
    // app was taking the foreground): checked again every few tens of ms, a few times.
    void StartToggleRetry(HWND hwnd, bool wantPinned);
    void OnToggleRetry();
    static void CALLBACK ToggleRetryProc(HWND, UINT, UINT_PTR, DWORD);

    HINSTANCE m_hInstance;
    Config& m_config;
    ButtonLocator m_locator;

    std::unordered_map<HWND, Tracked> m_tracked;
    std::unordered_set<HWND> m_overlayHwnds;
    std::unordered_map<HWND, ULONGLONG> m_appeared; // top-level windows shown since start -> when
    std::unordered_map<HWND, ULONGLONG> m_hiddenAt; // tracked windows hidden -> when

    HWINEVENTHOOK m_hookLifecycle = nullptr;
    HWINEVENTHOOK m_hookMinimize = nullptr;
    HWINEVENTHOOK m_hookLocation = nullptr;
    HWINEVENTHOOK m_hookForeground = nullptr;
    HWINEVENTHOOK m_hookCloak = nullptr;
    HWINEVENTHOOK m_hookReorder = nullptr;

    HWND m_foreground = nullptr;
    UINT_PTR m_burstTimer = 0;
    ULONGLONG m_burstStart = 0;
    ULONGLONG m_reorderWindowStart = 0;
    unsigned m_reorderFixes = 0;
    UINT_PTR m_retryTimer = 0;
    HWND m_retryHwnd = nullptr;
    bool m_retryWantPinned = false;
    unsigned m_retryCount = 0;
    unsigned m_tick = 0;
    bool m_enabled = true;
    bool m_elevationNoticeShown = false;

    static WindowTracker* s_instance;
};
