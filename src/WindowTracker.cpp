#include "WindowTracker.h"
#include "Config.h"
#include "TopmostToggle.h"
#include "dpi_utils.h"
#include "ZOrder.h"
#include <dwmapi.h>
#include <string>
#include <cstdlib>

WindowTracker* WindowTracker::s_instance = nullptr;

WindowTracker::WindowTracker(HINSTANCE hInstance, Config& config) : m_hInstance(hInstance), m_config(config) {
    s_instance = this;
}

WindowTracker::~WindowTracker() {
    Stop();
    if (s_instance == this) s_instance = nullptr;
}

void WindowTracker::Start() {
    m_locator.Init();

    m_hookLifecycle = SetWinEventHook(EVENT_OBJECT_CREATE, EVENT_OBJECT_HIDE, nullptr,
                                       &WindowTracker::WinEventProcThunk, 0, 0, WINEVENT_OUTOFCONTEXT);
    m_hookMinimize = SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND, nullptr,
                                      &WindowTracker::WinEventProcThunk, 0, 0, WINEVENT_OUTOFCONTEXT);
    m_hookLocation = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr,
                                      &WindowTracker::WinEventProcThunk, 0, 0, WINEVENT_OUTOFCONTEXT);
    m_hookForeground = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
                                        &WindowTracker::WinEventProcThunk, 0, 0, WINEVENT_OUTOFCONTEXT);
    m_hookCloak = SetWinEventHook(EVENT_OBJECT_CLOAKED, EVENT_OBJECT_UNCLOAKED, nullptr,
                                   &WindowTracker::WinEventProcThunk, 0, 0, WINEVENT_OUTOFCONTEXT);

    RescanAll();
}

void WindowTracker::Stop() {
    if (m_hookLifecycle) { UnhookWinEvent(m_hookLifecycle); m_hookLifecycle = nullptr; }
    if (m_hookMinimize) { UnhookWinEvent(m_hookMinimize); m_hookMinimize = nullptr; }
    if (m_hookLocation) { UnhookWinEvent(m_hookLocation); m_hookLocation = nullptr; }
    if (m_hookForeground) { UnhookWinEvent(m_hookForeground); m_hookForeground = nullptr; }
    if (m_hookCloak) { UnhookWinEvent(m_hookCloak); m_hookCloak = nullptr; }

    m_tracked.clear();
    m_overlayHwnds.clear();
}

void WindowTracker::SetEnabled(bool enabled) {
    if (m_enabled == enabled) return;
    m_enabled = enabled;

    if (!enabled) {
        for (auto& [hwnd, tracked] : m_tracked) tracked.overlay->Hide();
    } else {
        RescanAll();
    }
}

void WindowTracker::RescanAll() {
    // Drop anything that's no longer eligible (e.g. it was just added to the exclusion list).
    for (auto it = m_tracked.begin(); it != m_tracked.end();) {
        HWND hwnd = it->first;
        if (!IsEligible(hwnd)) {
            m_overlayHwnds.erase(it->second.overlay->Handle());
            m_overlayHwnds.erase(it->second.border->Handle());
            m_locator.Forget(hwnd);
            it = m_tracked.erase(it);
        } else {
            ++it;
        }
    }

    if (!m_enabled) return;

    EnumWindows(&WindowTracker::EnumWindowsProcThunk, reinterpret_cast<LPARAM>(this));
}

void WindowTracker::RestackAll() {
    for (auto& [hwnd, tracked] : m_tracked) {
        if (tracked.visible) RepositionOverlay(hwnd);
    }
}

void WindowTracker::SetForeground(HWND hwnd) {
    // Mirror the native caption: only the foreground window draws its caption glyphs at full
    // strength; every other window's are dimmed.
    m_foreground = hwnd;
    for (auto& [h, tracked] : m_tracked) tracked.overlay->SetActive(h == hwnd);
}

void WindowTracker::OnTimerTick() {
    if (!m_enabled) return;
    for (auto& [hwnd, tracked] : m_tracked) {
        if (tracked.visible) RepositionOverlay(hwnd);
    }
}

BOOL CALLBACK WindowTracker::EnumWindowsProcThunk(HWND hwnd, LPARAM lParam) {
    auto* self = reinterpret_cast<WindowTracker*>(lParam);
    self->ConsiderWindow(hwnd);
    return TRUE;
}

bool WindowTracker::IsDuplicateOfTracked(HWND hwnd) const {
    // Some apps (WebView2-hosted panels in particular) spin up a second top-level HWND
    // with the exact same bounds as the one the user actually sees, which would otherwise
    // earn its own, visually overlapping pin. Treat near-identical bounds within the same
    // process as one window — but never two maximized windows, which legitimately share
    // the same bounds (two maximized apps, or two maximized browser windows), and never a
    // minimized one: minimized windows all share the same parking bounds, and one process
    // can host many top-level windows (Windows Terminal), so bounds say nothing there.
    RECT r{};
    if (IsIconic(hwnd) || !GetWindowRect(hwnd, &r)) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    bool zoomed = IsZoomed(hwnd) != FALSE;
    for (const auto& [trackedHwnd, tracked] : m_tracked) {
        if (trackedHwnd == hwnd) continue;
        DWORD trackedPid = 0;
        GetWindowThreadProcessId(trackedHwnd, &trackedPid);
        if (trackedPid != pid) continue;
        if (zoomed && IsZoomed(trackedHwnd)) continue;
        if (IsIconic(trackedHwnd)) continue;
        RECT tr{};
        if (!GetWindowRect(trackedHwnd, &tr)) continue;
        if (std::abs(r.left - tr.left) <= 2 && std::abs(r.top - tr.top) <= 2 &&
            std::abs(r.right - tr.right) <= 2 && std::abs(r.bottom - tr.bottom) <= 2) {
            return true;
        }
    }
    return false;
}

void WindowTracker::ConsiderWindow(HWND hwnd) {
    if (!IsEligible(hwnd)) return;
    if (!m_tracked.count(hwnd)) {
        if (IsDuplicateOfTracked(hwnd)) return;
        AddWindow(hwnd);
    }
    UpdateVisibility(hwnd, true);
    RepositionOverlay(hwnd);
}

void CALLBACK WindowTracker::WinEventProcThunk(HWINEVENTHOOK, DWORD event, HWND hwnd, LONG idObject,
                                                LONG idChild, DWORD, DWORD) {
    if (s_instance) s_instance->HandleEvent(event, hwnd, idObject, idChild);
}

void WindowTracker::HandleEvent(DWORD event, HWND hwnd, LONG idObject, LONG idChild) {
    if (!m_enabled) return;
    if (idObject != OBJID_WINDOW || idChild != CHILDID_SELF || !hwnd) return;
    if (m_overlayHwnds.count(hwnd)) return; // ignore feedback from our own overlays moving

    switch (event) {
        case EVENT_OBJECT_CREATE:
        case EVENT_OBJECT_SHOW:
        case EVENT_SYSTEM_MINIMIZEEND:
        case EVENT_OBJECT_UNCLOAKED:
            // Some windows (Firefox, UWP apps, windows on another virtual desktop) are shown
            // while cloaked and only uncloaked once they have painted, so they are ineligible
            // when shown and need another look when they actually appear.
            ConsiderWindow(hwnd);
            break;

        case EVENT_OBJECT_CLOAKED:
            if (m_tracked.count(hwnd) && m_tracked[hwnd].visible) RepositionOverlay(hwnd); // hides it
            break;

        case EVENT_SYSTEM_FOREGROUND:
            // Whatever just came to the foreground may have jumped above our overlays in
            // the topmost band (this is exactly how a pin's click target can end up buried
            // under an unrelated window) — reclaim topmost for everything visible right now,
            // not just the newly-foregrounded window's own overlay.
            SetForeground(hwnd);
            ConsiderWindow(hwnd);
            RestackAll();
            break;

        case EVENT_OBJECT_DESTROY:
            RemoveWindow(hwnd);
            break;

        case EVENT_OBJECT_HIDE:
        case EVENT_SYSTEM_MINIMIZESTART:
            if (m_tracked.count(hwnd)) UpdateVisibility(hwnd, false);
            break;

        case EVENT_OBJECT_LOCATIONCHANGE:
            if (m_tracked.count(hwnd) && m_tracked[hwnd].visible) RepositionOverlay(hwnd);
            break;
    }
}

bool WindowTracker::IsEligible(HWND hwnd) const {
    if (!IsWindow(hwnd) || !IsWindowVisible(hwnd)) return false;
    if (hwnd == GetShellWindow()) return false;

    LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    if (!(style & WS_CAPTION)) return false;

    BOOL cloaked = FALSE;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) return false;

    RECT wr{};
    if (!GetWindowRect(hwnd, &wr) || wr.right <= wr.left || wr.bottom <= wr.top) return false;

    HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{sizeof(MONITORINFO)};
    if (GetMonitorInfo(mon, &mi)) {
        bool matchesMonitor = wr.left == mi.rcMonitor.left && wr.top == mi.rcMonitor.top &&
                               wr.right == mi.rcMonitor.right && wr.bottom == mi.rcMonitor.bottom;
        if (matchesMonitor && !(style & WS_CAPTION)) return false;
    }

    wchar_t cls[256] = {};
    GetClassNameW(hwnd, cls, 256);
    static const wchar_t* kExcludedClasses[] = {
        L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd", L"Progman", L"WorkerW",
        PinOverlay::ClassName(), BorderOverlay::ClassName(),
    };
    for (auto* excluded : kExcludedClasses) {
        if (wcscmp(cls, excluded) == 0) return false;
    }

    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid) {
        HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (hProc) {
            wchar_t exePath[MAX_PATH] = {};
            DWORD size = MAX_PATH;
            if (QueryFullProcessImageNameW(hProc, 0, exePath, &size)) {
                std::wstring exeName = exePath;
                size_t pos = exeName.find_last_of(L"\\/");
                if (pos != std::wstring::npos) exeName = exeName.substr(pos + 1);
                if (m_config.IsExcluded(exeName)) {
                    CloseHandle(hProc);
                    return false;
                }
            }
            CloseHandle(hProc);
        }
    }

    return true;
}

void WindowTracker::AddWindow(HWND hwnd) {
    Tracked tracked;
    tracked.overlay = std::make_unique<PinOverlay>(m_hInstance, hwnd, [this](HWND t) { ToggleWindow(t); });
    tracked.border = std::make_unique<BorderOverlay>(m_hInstance);

    LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    tracked.overlay->SetPinned((exStyle & WS_EX_TOPMOST) != 0);
    tracked.overlay->SetActive(hwnd == GetForegroundWindow());

    m_overlayHwnds.insert(tracked.overlay->Handle());
    m_overlayHwnds.insert(tracked.border->Handle());
    m_tracked.emplace(hwnd, std::move(tracked));
}

void WindowTracker::RemoveWindow(HWND hwnd) {
    auto it = m_tracked.find(hwnd);
    if (it == m_tracked.end()) return;
    m_overlayHwnds.erase(it->second.overlay->Handle());
    m_overlayHwnds.erase(it->second.border->Handle());
    m_locator.Forget(hwnd);
    m_tracked.erase(it);
}

void WindowTracker::UpdateVisibility(HWND hwnd, bool visible) {
    auto it = m_tracked.find(hwnd);
    if (it == m_tracked.end()) return;
    it->second.visible = visible;
    if (visible) {
        RepositionOverlay(hwnd); // shows the overlay unless the window can't be decorated now
    } else {
        it->second.overlay->Hide();
        it->second.border->Hide();
    }
}

bool WindowTracker::IsDecoratableNow(HWND hwnd) const {
    // The cheap, state-dependent part of eligibility, re-checked on every reposition: a
    // window can drop its caption or go full-screen (browser F11, video players) long after
    // it was first tracked.
    if (!IsWindowVisible(hwnd) || IsIconic(hwnd)) return false;
    LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    if ((style & WS_CAPTION) != WS_CAPTION) return false;

    BOOL cloaked = FALSE;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) return false;

    if (!IsZoomed(hwnd)) {
        // Covering the whole monitor without being maximized = full-screen.
        RECT wr{};
        GetWindowRect(hwnd, &wr);
        MONITORINFO mi{sizeof(MONITORINFO)};
        if (GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi) &&
            wr.left <= mi.rcMonitor.left && wr.top <= mi.rcMonitor.top &&
            wr.right >= mi.rcMonitor.right && wr.bottom >= mi.rcMonitor.bottom) {
            return false;
        }
    }
    return true;
}

void WindowTracker::RepositionOverlay(HWND hwnd) {
    auto it = m_tracked.find(hwnd);
    if (it == m_tracked.end()) return;

    if (!IsDecoratableNow(hwnd)) {
        it->second.overlay->Hide();
        it->second.border->Hide();
        return;
    }

    PinPosition pos = m_locator.Locate(hwnd);
    if (!pos.valid) {
        it->second.overlay->Hide();
        it->second.border->Hide();
        return;
    }

    UINT dpiValue = dpi::GetDpiForWindowSafe(hwnd);
    Tracked& t = it->second;
    // Follow the window's real state, so a window made topmost some other way (the app's own
    // "always on top" option, another tool) shows as pinned, and vice versa.
    t.overlay->SetPinned((GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0);
    t.overlay->MoveTo(pos.rect, dpiValue);

    bool showBorder = t.visible && t.overlay->IsPinned();
    if (showBorder) t.border->UpdateForWindow(hwnd, dpiValue);

    // Keep both overlays directly above their own window rather than above everything, so a
    // window covering this one also covers its pin, exactly as it covers the real buttons.
    zorder::StackAbove(t.overlay->Handle(), hwnd, t.border->Handle());
    if (showBorder) zorder::StackAbove(t.border->Handle(), hwnd, t.overlay->Handle());

    if (t.visible) t.overlay->Show();
    if (showBorder) t.border->Show();
    else t.border->Hide();
}

void WindowTracker::ToggleWindow(HWND hwnd) {
    auto it = m_tracked.find(hwnd);
    if (it == m_tracked.end()) return;

    bool wasPinned = it->second.overlay->IsPinned();
    ToggleResult result = TopmostToggle::Toggle(hwnd, wasPinned);

    switch (result) {
        case ToggleResult::NowTopmost:
            it->second.overlay->SetPinned(true);
            RepositionOverlay(hwnd);
            break;
        case ToggleResult::NowNormal:
            it->second.overlay->SetPinned(false);
            RepositionOverlay(hwnd);
            break;
        case ToggleResult::FailedElevated:
            if (!m_elevationNoticeShown) {
                m_elevationNoticeShown = true;
                if (OnElevationFailure) OnElevationFailure();
            }
            break;
        case ToggleResult::FailedOther:
            break;
    }
}
