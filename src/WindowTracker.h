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

// Owns SetWinEventHook subscriptions, window eligibility checks, and the HWND -> PinOverlay map.
class WindowTracker {
public:
    WindowTracker(HINSTANCE hInstance, Config& config);
    ~WindowTracker();

    void Start();
    void Stop();

    void SetEnabled(bool enabled);
    bool IsEnabled() const { return m_enabled; }

    // Re-validates all tracked windows and re-enumerates the desktop for newly eligible ones.
    // Used at startup, after a config reload, and when re-enabling after being disabled.
    void RescanAll();

    // Re-locates and repositions the overlay for every currently visible tracked window.
    void OnTimerTick();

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

    HINSTANCE m_hInstance;
    Config& m_config;
    ButtonLocator m_locator;

    std::unordered_map<HWND, Tracked> m_tracked;
    std::unordered_set<HWND> m_overlayHwnds;

    HWINEVENTHOOK m_hookLifecycle = nullptr;
    HWINEVENTHOOK m_hookMinimize = nullptr;
    HWINEVENTHOOK m_hookLocation = nullptr;
    HWINEVENTHOOK m_hookForeground = nullptr;
    HWINEVENTHOOK m_hookCloak = nullptr;

    HWND m_foreground = nullptr;
    bool m_enabled = true;
    bool m_elevationNoticeShown = false;

    static WindowTracker* s_instance;
};
