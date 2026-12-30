#include "WindowTracker.h"
#include "Config.h"
#include "TopmostToggle.h"
#include "dpi_utils.h"
#include "ZOrder.h"
#include "Trace.h"
#include <dwmapi.h>
#include <algorithm>
#include <string>
#include <cstdlib>
#include <vector>
#include <vector>

WindowTracker* WindowTracker::s_instance = nullptr;

namespace {

// Apps with their own title bar on Chromium (the current ChatGPT app, among others) drop
// WS_CAPTION while maximized but keep their caption buttons: a maximized, resizable top-level
// window with minimize/maximize boxes is decorated as if it still had its caption.
bool CaptionlessMaximized(HWND hwnd, LONG_PTR style) {
    if (!IsZoomed(hwnd)) return false;
    if (style & WS_CHILD) return false;
    if (!(style & WS_THICKFRAME) || !(style & (WS_MINIMIZEBOX | WS_MAXIMIZEBOX))) return false;
    return !(GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOOLWINDOW);
}
// Sweep for missed windows every this many resync ticks (2 s at the 500 ms resync).
constexpr unsigned kSweepEveryTicks = 4;
// After a foreground change, re-check the pins' stacking this often, for this long.
constexpr UINT kBurstIntervalMs = 40;
constexpr ULONGLONG kBurstDurationMs = 1200;
// A window that raises itself whenever the z-order changes would fight a pin put back above
// it on every reorder; after this many immediate fixes in one second the rest wait for the
// resync timer.
constexpr unsigned kMaxReorderFixesPerSecond = 20;
// How long after a window appears WinPin keeps taking an always-on-top state it didn't give
// it back off (apps can restore their own a moment after showing the window).
constexpr ULONGLONG kNewWindowGraceMs = 3000;
// A window hidden and shown again within this long is the same window carrying on (apps hide
// and re-show a window to change some of its styles), not one opened again.
constexpr ULONGLONG kReshowIsSameWindowMs = 1000;
// A pin/unpin that didn't take is re-applied this often, at most this many times.
constexpr UINT kToggleRetryMs = 50;
constexpr unsigned kToggleRetries = 6;
// Largest screen area read back in one go when sampling title-bar colours (pixels).
constexpr LONGLONG kMaxSamplePixels = 4000000;

// The executable name ("notepad.exe") of the process that owns hwnd, or empty.
std::wstring ExeNameOf(HWND hwnd) {
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (!pid) return {};
    std::wstring exeName;
    if (HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        wchar_t exePath[MAX_PATH] = {};
        DWORD size = MAX_PATH;
        if (QueryFullProcessImageNameW(hProc, 0, exePath, &size)) {
            exeName = exePath;
            size_t pos = exeName.find_last_of(L"\\/");
            if (pos != std::wstring::npos) exeName = exeName.substr(pos + 1);
        }
        CloseHandle(hProc);
    }
    return exeName;
}

bool IsTopmost(HWND hwnd) { return (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0; }

// The window's title for the trace, without sending it a message (it may be hung).
std::wstring TitleForTrace(HWND hwnd) {
    wchar_t title[128] = {};
    InternalGetWindowText(hwnd, title, 128);
    return title;
}
} // namespace

WindowTracker::WindowTracker(HINSTANCE hInstance, Config& config) : m_hInstance(hInstance), m_config(config) {
    s_instance = this;
}

WindowTracker::~WindowTracker() {
    Stop();
    if (s_instance == this) s_instance = nullptr;
}

void WindowTracker::Start(HWND msgWnd) {
    m_locator.InitAsync(msgWnd, WM_WINPIN_LOCATED);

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
    m_hookReorder = SetWinEventHook(EVENT_OBJECT_REORDER, EVENT_OBJECT_REORDER, nullptr,
                                     &WindowTracker::WinEventProcThunk, 0, 0, WINEVENT_OUTOFCONTEXT);

    RescanAll();
}

void WindowTracker::Stop() {
    if (m_burstTimer) { KillTimer(nullptr, m_burstTimer); m_burstTimer = 0; }
    if (m_retryTimer) { KillTimer(nullptr, m_retryTimer); m_retryTimer = 0; }
    if (m_hookLifecycle) { UnhookWinEvent(m_hookLifecycle); m_hookLifecycle = nullptr; }
    if (m_hookMinimize) { UnhookWinEvent(m_hookMinimize); m_hookMinimize = nullptr; }
    if (m_hookLocation) { UnhookWinEvent(m_hookLocation); m_hookLocation = nullptr; }
    if (m_hookForeground) { UnhookWinEvent(m_hookForeground); m_hookForeground = nullptr; }
    if (m_hookCloak) { UnhookWinEvent(m_hookCloak); m_hookCloak = nullptr; }
    if (m_hookReorder) { UnhookWinEvent(m_hookReorder); m_hookReorder = nullptr; }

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
    ULONGLONG start = GetTickCount64();
    if (++m_tick % kSweepEveryTicks == 0) Sweep();
    for (auto& [hwnd, tracked] : m_tracked) {
        if (tracked.visible) RepositionOverlay(hwnd);
    }
    UnpinNewWindows();
    m_locator.CheckWorker();
    SampleBackgrounds(false);
    ULONGLONG took = GetTickCount64() - start;
    if (took >= 100) WP_TRACE(L"slow resync: %llu ms for %zu windows", took, m_tracked.size());
}

void WindowTracker::OnLocated(LPARAM result) {
    HWND hwnd = m_locator.OnResult(result);
    if (!hwnd || !m_enabled) return;
    auto it = m_tracked.find(hwnd);
    if (it != m_tracked.end() && it->second.visible) RepositionOverlay(hwnd);
}

void WindowTracker::SampleBackgrounds(bool force) {
    ULONGLONG now = GetTickCount64();
    struct Point {
        PinOverlay* overlay;
        POINT pt;
    };
    std::vector<Point> points;
    bool due = force;
    for (auto& [hwnd, t] : m_tracked) {
        if (!t.visible || !t.overlay->IsShown()) continue;
        due = due || t.overlay->BackgroundDue(now);
        POINT pt = t.overlay->BackgroundPoint();
        if (MonitorFromPoint(pt, MONITOR_DEFAULTTONULL)) points.push_back({t.overlay.get(), pt});
    }
    if (!due || points.empty()) return;

    // Each read waits for DWM, however small, so read every pin's point at once (they all get
    // a fresh colour), in as few captures as fit kMaxSamplePixels.
    LARGE_INTEGER t0, t1, freq;
    QueryPerformanceCounter(&t0);
    std::sort(points.begin(), points.end(), [](const Point& a, const Point& b) { return a.pt.y < b.pt.y; });
    HDC screen = GetDC(nullptr);
    HDC mem = CreateCompatibleDC(screen);
    int captures = 0;
    for (size_t i = 0; i < points.size();) {
        LONG left = points[i].pt.x, right = left + 1, top = points[i].pt.y, bottom = top + 1;
        size_t j = i;
        while (j + 1 < points.size()) {
            const POINT& p = points[j + 1].pt;
            LONG l = std::min(left, p.x), r = std::max(right, p.x + 1), b = p.y + 1;
            if (static_cast<LONGLONG>(r - l) * (b - top) > kMaxSamplePixels) break;
            left = l;
            right = r;
            bottom = b;
            ++j;
        }
        int w = right - left, h = bottom - top;
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = w;
        bmi.bmiHeader.biHeight = -h; // top-down
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        HBITMAP dib = CreateDIBSection(screen, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (dib && bits) {
            HGDIOBJ old = SelectObject(mem, dib);
            // No CAPTUREBLT: layered windows (our own pins) are left out of the copy.
            if (BitBlt(mem, 0, 0, w, h, screen, left, top, SRCCOPY)) {
                GdiFlush();
                const auto* px = static_cast<const BYTE*>(bits);
                for (size_t k = i; k <= j; ++k) {
                    const BYTE* p = px + (static_cast<size_t>(points[k].pt.y - top) * w + (points[k].pt.x - left)) * 4;
                    points[k].overlay->SetBackground(RGB(p[2], p[1], p[0]), now);
                }
            }
            SelectObject(mem, old);
            ++captures;
        }
        if (dib) DeleteObject(dib);
        i = j + 1;
    }
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);
    QueryPerformanceCounter(&t1);
    QueryPerformanceFrequency(&freq);
    double ms = (t1.QuadPart - t0.QuadPart) * 1000.0 / freq.QuadPart;
    if (ms >= 40) WP_TRACE(L"title-bar colours: %zu pins, %d captures, %.1f ms", points.size(), captures, ms);
}

void WindowTracker::OnDisplayChanged() {
    WP_TRACE(L"display changed: re-measuring %zu windows", m_tracked.size());
    m_locator.ForgetAll();
    for (auto& [hwnd, tracked] : m_tracked) {
        tracked.overlay->Invalidate();
        tracked.border->Invalidate();
    }
    if (!m_enabled) return;
    for (auto& [hwnd, tracked] : m_tracked) {
        if (tracked.visible) RepositionOverlay(hwnd);
    }
    SampleBackgrounds(true);
}

void WindowTracker::Sweep() {
    for (auto it = m_tracked.begin(); it != m_tracked.end();) {
        if (!IsWindow(it->first)) {
            WP_TRACE(L"sweep: %p is gone (no destroy event seen)", it->first);
            m_overlayHwnds.erase(it->second.overlay->Handle());
            m_overlayHwnds.erase(it->second.border->Handle());
            m_locator.Forget(it->first);
            it = m_tracked.erase(it);
        } else {
            ++it;
        }
    }
    EnumWindows(&WindowTracker::SweepProcThunk, reinterpret_cast<LPARAM>(this));
}

BOOL CALLBACK WindowTracker::SweepProcThunk(HWND hwnd, LPARAM lParam) {
    reinterpret_cast<WindowTracker*>(lParam)->SweepWindow(hwnd);
    return TRUE;
}

void WindowTracker::SweepWindow(HWND hwnd) {
    if (!IsWindowVisible(hwnd) || m_overlayHwnds.count(hwnd)) return;
    auto it = m_tracked.find(hwnd);
    if (it == m_tracked.end()) {
        if (!IsEligible(hwnd) || IsDuplicateOfTracked(hwnd)) return;
        WP_TRACE(L"sweep: picked up %p '%s'", hwnd, TitleForTrace(hwnd).c_str());
        AddWindow(hwnd);
        UpdateVisibility(hwnd, true);
    } else if (!it->second.visible && !IsIconic(hwnd)) {
        WP_TRACE(L"sweep: %p '%s' is visible again", hwnd, TitleForTrace(hwnd).c_str());
        UpdateVisibility(hwnd, true);
    }
}

void WindowTracker::StartRestackBurst() {
    m_burstStart = GetTickCount64();
    if (!m_burstTimer) m_burstTimer = SetTimer(nullptr, 0, kBurstIntervalMs, &WindowTracker::RestackBurstProc);
}

void CALLBACK WindowTracker::RestackBurstProc(HWND, UINT, UINT_PTR, DWORD) {
    if (s_instance) s_instance->OnRestackBurst();
}

void WindowTracker::StartToggleRetry(HWND hwnd, bool wantPinned) {
    m_retryHwnd = hwnd;
    m_retryWantPinned = wantPinned;
    m_retryCount = 0;
    if (!m_retryTimer) m_retryTimer = SetTimer(nullptr, 0, kToggleRetryMs, &WindowTracker::ToggleRetryProc);
}

void CALLBACK WindowTracker::ToggleRetryProc(HWND, UINT, UINT_PTR, DWORD) {
    if (s_instance) s_instance->OnToggleRetry();
}

void WindowTracker::OnToggleRetry() {
    HWND hwnd = m_retryHwnd;
    auto it = m_tracked.find(hwnd);
    bool done = it == m_tracked.end() || !IsWindow(hwnd);
    if (!done) {
        bool now = (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
        if (now == m_retryWantPinned) {
            WP_TRACE(L"toggle %p: applied after %u retries", hwnd, m_retryCount);
            done = true;
        } else if (m_retryCount >= kToggleRetries) {
            WP_TRACE(L"toggle %p: gave up, topmost still %d", hwnd, now ? 1 : 0);
            it->second.overlay->SetPinned(now);
            RepositionOverlay(hwnd);
            done = true;
        } else {
            ++m_retryCount;
            TopmostToggle::Toggle(hwnd, !m_retryWantPinned);
            RepositionOverlay(hwnd);
        }
    }
    if (done && m_retryTimer) {
        KillTimer(nullptr, m_retryTimer);
        m_retryTimer = 0;
        m_retryHwnd = nullptr;
    }
}

unsigned WindowTracker::FixStacking(const wchar_t* why, ULONGLONG elapsed) {
    unsigned moved = 0;
    for (auto& [hwnd, t] : m_tracked) {
        if (!t.visible || !t.overlay->IsShown()) continue;
        bool borderShown = t.border->IsShown();
        if (zorder::StackAbove(t.overlay->Handle(), hwnd, borderShown ? t.border->Handle() : nullptr)) {
            WP_TRACE(L"restack: pin of %p was not above its window %llu ms after %s", hwnd, elapsed, why);
            ++moved;
        }
        if (borderShown) zorder::StackAbove(t.border->Handle(), hwnd, t.overlay->Handle());
    }
    return moved;
}

void WindowTracker::OnRestackBurst() {
    ULONGLONG elapsed = GetTickCount64() - m_burstStart;
    if (m_enabled) FixStacking(L"the foreground change", elapsed);
    if (elapsed >= kBurstDurationMs && m_burstTimer) {
        KillTimer(nullptr, m_burstTimer);
        m_burstTimer = 0;
    }
}

void WindowTracker::OnReorder() {
    ULONGLONG now = GetTickCount64();
    if (now - m_reorderWindowStart >= 1000) {
        if (m_reorderFixes > kMaxReorderFixesPerSecond) {
            WP_TRACE(L"reorder: %u z-order fixes in a second, held back to the resync timer", m_reorderFixes);
        }
        m_reorderWindowStart = now;
        m_reorderFixes = 0;
    }
    if (m_reorderFixes >= kMaxReorderFixesPerSecond) {
        ++m_reorderFixes; // counted so the trace above can report it
        return;
    }
    m_reorderFixes += FixStacking(L"a z-order change", 0);
    UnpinNewWindows(); // being made topmost is a z-order change too
}

void WindowTracker::NoteShown(HWND hwnd) {
    if (GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_CHILD) return;
    ULONGLONG now = GetTickCount64();
    auto hidden = m_hiddenAt.find(hwnd);
    if (hidden != m_hiddenAt.end()) {
        bool sameWindow = now - hidden->second < kReshowIsSameWindowMs;
        m_hiddenAt.erase(hidden);
        if (sameWindow) return;
    }
    m_appeared[hwnd] = now;
}

void WindowTracker::UnpinIfNew(HWND hwnd) {
    auto it = m_appeared.find(hwnd);
    if (it == m_appeared.end()) return;
    if (GetTickCount64() - it->second > kNewWindowGraceMs || !IsWindow(hwnd)) {
        m_appeared.erase(it);
        return;
    }
    if (!m_tracked.count(hwnd) || !IsTopmost(hwnd)) return;
    // A window owned by one that is on top must stay above it (Windows makes it topmost for
    // that reason), and taking it off would take its owner off too.
    HWND owner = GetWindow(hwnd, GW_OWNER);
    if (owner && IsWindowVisible(owner) && IsTopmost(owner)) {
        WP_TRACE(L"new window %p is on top with its owner %p: left as it is", hwnd, owner);
        m_appeared.erase(it);
        return;
    }
    ToggleResult result = TopmostToggle::Toggle(hwnd, true);
    WP_TRACE(L"new window %p '%s' opened always-on-top: made normal, result %d, topmost now %d", hwnd,
             TitleForTrace(hwnd).c_str(), static_cast<int>(result), IsTopmost(hwnd) ? 1 : 0);
    // Keep watching until the grace period ends, in case the app puts it back on top.
    RepositionOverlay(hwnd);
}

void WindowTracker::UnpinNewWindows() {
    if (m_appeared.empty()) return;
    std::vector<HWND> windows;
    windows.reserve(m_appeared.size());
    for (const auto& [hwnd, when] : m_appeared) windows.push_back(hwnd);
    for (HWND hwnd : windows) UnpinIfNew(hwnd);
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
        if (IsDuplicateOfTracked(hwnd)) {
            WP_TRACE(L"skip %p '%s': same bounds as another window of its app", hwnd, TitleForTrace(hwnd).c_str());
            return;
        }
        WP_TRACE(L"track %p '%s'", hwnd, TitleForTrace(hwnd).c_str());
        AddWindow(hwnd);
    }
    UpdateVisibility(hwnd, true);
    UnpinIfNew(hwnd);
    RepositionOverlay(hwnd);
}

void CALLBACK WindowTracker::WinEventProcThunk(HWINEVENTHOOK, DWORD event, HWND hwnd, LONG idObject,
                                                LONG idChild, DWORD, DWORD) {
    if (s_instance) s_instance->HandleEvent(event, hwnd, idObject, idChild);
}

void WindowTracker::HandleEvent(DWORD event, HWND hwnd, LONG idObject, LONG idChild) {
    if (!m_enabled) return;
    if (event == EVENT_OBJECT_REORDER) {
        // Top-level z-order changes are reported against the desktop window; reorders of
        // child windows inside an app (reported against their parent) don't matter here.
        if (hwnd == GetDesktopWindow()) OnReorder();
        return;
    }
    if (idObject != OBJID_WINDOW || idChild != CHILDID_SELF || !hwnd) return;
    if (m_overlayHwnds.count(hwnd)) return; // ignore feedback from our own overlays moving

    switch (event) {
        case EVENT_OBJECT_SHOW:
            NoteShown(hwnd);
            ConsiderWindow(hwnd);
            break;

        case EVENT_OBJECT_CREATE:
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
            WP_TRACE(L"foreground %p '%s'", hwnd, TitleForTrace(hwnd).c_str());
            SetForeground(hwnd);
            ConsiderWindow(hwnd);
            RestackAll();
            StartRestackBurst();
            break;

        case EVENT_OBJECT_DESTROY:
            if (m_tracked.count(hwnd)) WP_TRACE(L"destroyed %p", hwnd);
            m_appeared.erase(hwnd);
            m_hiddenAt.erase(hwnd);
            RemoveWindow(hwnd);
            break;

        case EVENT_OBJECT_HIDE:
            if (m_tracked.count(hwnd)) {
                m_hiddenAt[hwnd] = GetTickCount64();
                UpdateVisibility(hwnd, false);
            }
            break;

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
    if (!(style & WS_CAPTION) && !CaptionlessMaximized(hwnd, style)) return false;

    BOOL cloaked = FALSE;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) return false;

    RECT wr{};
    if (!GetWindowRect(hwnd, &wr) || wr.right <= wr.left || wr.bottom <= wr.top) return false;

    HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{sizeof(MONITORINFO)};
    if (GetMonitorInfo(mon, &mi)) {
        bool matchesMonitor = wr.left == mi.rcMonitor.left && wr.top == mi.rcMonitor.top &&
                               wr.right == mi.rcMonitor.right && wr.bottom == mi.rcMonitor.bottom;
        if (matchesMonitor && !(style & WS_CAPTION) && !IsZoomed(hwnd)) return false;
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

    std::wstring exeName = ExeNameOf(hwnd);
    if (!exeName.empty() && m_config.IsExcluded(exeName)) return false;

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
    if ((style & WS_CAPTION) != WS_CAPTION && !CaptionlessMaximized(hwnd, style)) return false;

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
        if (it->second.overlay->IsShown()) WP_TRACE(L"hide pin of %p: not decoratable now", hwnd);
        it->second.overlay->Hide();
        it->second.border->Hide();
        return;
    }

    PinPosition pos = m_locator.Locate(hwnd);
    if (!pos.valid) {
        if (it->second.overlay->IsShown()) WP_TRACE(L"hide pin of %p: no position", hwnd);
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

    // The window's real state, not the overlay's last look at it: something else may have
    // changed it since (the app itself, another tool), and toggling from a stale state would
    // re-apply the state the window already has, so the click would seem to do nothing.
    bool wasPinned = IsTopmost(hwnd);
    m_appeared.erase(hwnd); // the owner decides from here on
    // A new click on this pin supersedes a retry of the last one.
    if (m_retryTimer && m_retryHwnd == hwnd) {
        KillTimer(nullptr, m_retryTimer);
        m_retryTimer = 0;
        m_retryHwnd = nullptr;
    }

    // Like the native caption buttons, a click on the pin activates its window. Windows also
    // ignores making a background app's window topmost (SetWindowPos needs the owning process
    // to have foreground rights), and WinPin, having just received the click, may hand them over.
    if (GetForegroundWindow() != hwnd && !SetForegroundWindow(hwnd)) {
        WP_TRACE(L"toggle %p: could not activate it", hwnd);
    }
    ToggleResult result = TopmostToggle::Toggle(hwnd, wasPinned);
    WP_TRACE(L"toggle %p '%s': was pinned %d, result %d, topmost now %d", hwnd, TitleForTrace(hwnd).c_str(),
             wasPinned ? 1 : 0, static_cast<int>(result), (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) ? 1 : 0);

    switch (result) {
        case ToggleResult::NowTopmost:
        case ToggleResult::NowNormal: {
            // SetWindowPos can report success without applying the change (seen on Windows 11
            // when another app had just taken the foreground); keep at it briefly.
            bool nowPinned = result == ToggleResult::NowTopmost;
            it->second.overlay->SetPinned(nowPinned);
            RepositionOverlay(hwnd);
            if (IsTopmost(hwnd) != nowPinned) StartToggleRetry(hwnd, nowPinned);
            break;
        }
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

void WindowTracker::ToggleForeground() {
    HWND fg = GetForegroundWindow();
    HWND hwnd = fg ? GetAncestor(fg, GA_ROOT) : nullptr;
    if (!hwnd) return;
    if (m_tracked.count(hwnd)) {
        WP_TRACE(L"shortcut: toggling %p", hwnd);
        ToggleWindow(hwnd);
        return;
    }
    // A window without a pin (full-screen, captionless, or while overlays are disabled) can be
    // pinned from the keyboard too, but never the desktop, the taskbar or WinPin's own windows.
    if (!IsWindowVisible(hwnd) || hwnd == GetShellWindow() || m_overlayHwnds.count(hwnd)) return;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == GetCurrentProcessId()) return;
    wchar_t cls[64] = {};
    GetClassNameW(hwnd, cls, 64);
    static const wchar_t* kShellClasses[] = {L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd", L"Progman", L"WorkerW"};
    for (auto* shellClass : kShellClasses) {
        if (wcscmp(cls, shellClass) == 0) return;
    }
    bool wasPinned = IsTopmost(hwnd);
    m_appeared.erase(hwnd);
    ToggleResult result = TopmostToggle::Toggle(hwnd, wasPinned);
    WP_TRACE(L"shortcut: toggled untracked %p '%s', result %d", hwnd, TitleForTrace(hwnd).c_str(),
             static_cast<int>(result));
    if (result == ToggleResult::FailedElevated && !m_elevationNoticeShown) {
        m_elevationNoticeShown = true;
        if (OnElevationFailure) OnElevationFailure();
    }
}
