#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <memory>
#include "Config.h"
#include "WindowTracker.h"
#include "TrayIcon.h"
#include "PinOverlay.h"
#include "BorderOverlay.h"
#include "Updater.h"
#include "version.h"
#include "Trace.h"

namespace {

constexpr wchar_t kMainClassName[] = L"WinPinMainWnd";
constexpr UINT_PTR kResyncTimerId = 1;
constexpr UINT kResyncIntervalMs = 500;
// A display, DPI or theme change arrives as several messages while the desktop settles:
// re-measure once things are quiet, and once more a little later.
constexpr UINT_PTR kDisplayTimerId = 2;
constexpr UINT_PTR kDisplayLateTimerId = 3;
constexpr UINT kDisplaySettleMs = 400;
constexpr UINT kDisplayLateMs = 2500;
// One WinPin per user session; an updated instance waits here for the old one to exit.
constexpr wchar_t kSingleInstanceMutex[] = L"Local\\WinPin.SingleInstance.6f1c2d9e";
constexpr DWORD kUpdateHandoverWaitMs = 30000;
// Ctrl+Win+T pins or unpins the active window.
constexpr int kHotkeyId = 1;

Config g_config;
std::unique_ptr<WindowTracker> g_tracker;
std::unique_ptr<TrayIcon> g_tray;
std::unique_ptr<Updater> g_updater;
UINT g_taskbarCreatedMsg = 0;
bool g_hotkeyRegistered = false;
bool g_hotkeyAvailable = true;

// Registers or releases Ctrl+Win+T to match the setting. Registration fails when another app
// (PowerToys' Always On Top, for one) already owns the combination.
void UpdateHotkey(HWND hwnd) {
    bool want = g_config.IsHotkeyEnabled();
    if (want && !g_hotkeyRegistered) {
        g_hotkeyRegistered = RegisterHotKey(hwnd, kHotkeyId, MOD_CONTROL | MOD_WIN | MOD_NOREPEAT, 'T') != FALSE;
        g_hotkeyAvailable = g_hotkeyRegistered;
        WP_TRACE(L"shortcut %s", g_hotkeyRegistered ? L"registered" : L"is in use by another app");
    } else if (!want && g_hotkeyRegistered) {
        UnregisterHotKey(hwnd, kHotkeyId);
        g_hotkeyRegistered = false;
        g_hotkeyAvailable = true;
    }
}

void ShowAbout(HWND owner) {
    MessageBoxW(owner,
                L"WinPin v" WINPIN_VERSION_WSTR L"\n\n"
                L"Adds a pin button next to every window's minimize button. Click it to keep "
                L"that window always on top; click again to release it.\n\n"
                L"Ctrl+Win+T pins or unpins the active window. Right-click a pin to have every "
                L"window of that app pinned when it opens.\n\n"
                L"WinPin updates itself from GitHub Releases: it checks every 15 minutes and "
                L"installs new versions silently (use \"Check for Updates\" to check now).\n\n"
                L"Known limitations:\n"
                L"- Title bars that expose neither UI Automation nor hit-testing get the pin "
                L"from the standard caption layout and may sit slightly off.\n"
                L"- Elevated windows require running WinPin as administrator.\n"
                L"- Full-screen windows get no pin while full-screen.\n\n"
                L"github.com/granterogers/AlwaysOnTopPin",
                L"About WinPin", MB_OK | MB_ICONINFORMATION);
}

void HandleTrayCommand(HWND hwnd, TrayCommand cmd) {
    switch (cmd) {
        case TrayCommand::ToggleEnabled:
            g_tracker->SetEnabled(!g_tracker->IsEnabled());
            break;
        case TrayCommand::ToggleStartup:
            g_config.SetStartupEnabled(!g_config.IsStartupEnabled());
            break;
        case TrayCommand::ToggleHotkey:
            g_config.SetHotkeyEnabled(!g_config.IsHotkeyEnabled());
            UpdateHotkey(hwnd);
            if (g_config.IsHotkeyEnabled() && !g_hotkeyAvailable && g_tray) {
                g_tray->NotifyBalloon(L"WinPin", L"Ctrl+Win+T is already used by another app.");
            }
            break;
        case TrayCommand::EditExclusions:
            g_config.OpenInEditor();
            break;
        case TrayCommand::ReloadExclusions:
            g_config.Reload();
            g_tracker->RescanAll();
            break;
        case TrayCommand::CheckForUpdates:
            if (g_updater) g_updater->CheckNow(true);
            break;
        case TrayCommand::About:
            ShowAbout(hwnd);
            break;
        case TrayCommand::Exit:
            DestroyWindow(hwnd);
            break;
    }
}

void OnDisplayChange(HWND hwnd, const wchar_t* what) {
    WP_TRACE(L"%s", what);
    SetTimer(hwnd, kDisplayTimerId, kDisplaySettleMs, nullptr);
    SetTimer(hwnd, kDisplayLateTimerId, kDisplayLateMs, nullptr);
}

LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == g_taskbarCreatedMsg && g_taskbarCreatedMsg != 0) {
        WP_TRACE(L"taskbar created");
        if (g_tray) g_tray->Readd();
        return 0;
    }

    switch (msg) {
        case WM_TIMER:
            if (wParam == kResyncTimerId && g_tracker) g_tracker->OnTimerTick();
            else if (wParam == kDisplayTimerId || wParam == kDisplayLateTimerId) {
                KillTimer(hwnd, wParam);
                if (g_tracker) g_tracker->OnDisplayChanged();
            } else if (g_updater) g_updater->OnTimer(wParam);
            return 0;

        // These reach only top-level windows, which is why the main window is not message-only.
        case WM_DISPLAYCHANGE:
            OnDisplayChange(hwnd, L"WM_DISPLAYCHANGE");
            break;
        case WM_DPICHANGED:
            OnDisplayChange(hwnd, L"WM_DPICHANGED");
            break;
        case WM_THEMECHANGED:
            OnDisplayChange(hwnd, L"WM_THEMECHANGED");
            break;
        case WM_DWMCOMPOSITIONCHANGED:
            OnDisplayChange(hwnd, L"WM_DWMCOMPOSITIONCHANGED");
            break;
        case WM_SETTINGCHANGE:
            // Only the changes that alter caption buttons or the title-bar colours.
            if (wParam == SPI_SETNONCLIENTMETRICS || wParam == SPI_SETWORKAREA ||
                (lParam && (lstrcmpiW(reinterpret_cast<const wchar_t*>(lParam), L"ImmersiveColorSet") == 0 ||
                            lstrcmpiW(reinterpret_cast<const wchar_t*>(lParam), L"WindowMetrics") == 0))) {
                OnDisplayChange(hwnd, L"WM_SETTINGCHANGE");
            }
            break;

        case WM_WINPIN_UPDATER:
            // An installed update has started the new version: hand over by exiting.
            if (g_updater && g_updater->OnResult(lParam)) DestroyWindow(hwnd);
            return 0;

        case WM_WINPIN_LOCATED:
            if (g_tracker) g_tracker->OnLocated(lParam);
            return 0;

        case WM_WINPIN_PINMENU:
            if (g_tracker) g_tracker->ShowPinMenu(reinterpret_cast<HWND>(wParam));
            return 0;

        case WM_HOTKEY:
            if (wParam == kHotkeyId && g_tracker) g_tracker->ToggleForeground();
            return 0;

        case WM_WINPIN_TRAYICON:
            if (g_tray) g_tray->HandleTrayMessage(lParam);
            return 0;

        case WM_QUERYENDSESSION:
            return TRUE;

        case WM_ENDSESSION:
            if (wParam) PostMessageW(hwnd, WM_CLOSE, 0, 0);
            return 0;

        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            KillTimer(hwnd, kResyncTimerId);
            KillTimer(hwnd, kDisplayTimerId);
            KillTimer(hwnd, kDisplayLateTimerId);
            if (g_hotkeyRegistered) UnregisterHotKey(hwnd, kHotkeyId);
            g_hotkeyRegistered = false;
            g_updater.reset();
            if (g_tray) g_tray->Remove();
            if (g_tracker) g_tracker->Stop();
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace

int APIENTRY wWinMain(HINSTANCE hInstance, HINSTANCE, LPWSTR, int) {
    // Single instance. After an update the new version starts while the old one is still
    // shutting down, so it waits for the old one to release the mutex (or die: abandoned).
    HANDLE instanceMutex = CreateMutexW(nullptr, FALSE, kSingleInstanceMutex);
    if (instanceMutex) {
        DWORD wait = WaitForSingleObject(instanceMutex, Updater::StartedByUpdate() ? kUpdateHandoverWaitMs : 0);
        if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) {
            CloseHandle(instanceMutex);
            return 0; // already running
        }
    }

    trace::Init();
    WP_TRACE(L"WinPin " WINPIN_VERSION_WSTR L" started, pid %lu", GetCurrentProcessId());

    CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    Gdiplus::GdiplusStartupInput gdiplusStartupInput;
    ULONG_PTR gdiplusToken = 0;
    Gdiplus::GdiplusStartup(&gdiplusToken, &gdiplusStartupInput, nullptr);

    g_taskbarCreatedMsg = RegisterWindowMessageW(L"TaskbarCreated");

    PinOverlay::RegisterWindowClass(hInstance);
    BorderOverlay::RegisterWindowClass(hInstance);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &MainWndProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = kMainClassName;
    RegisterClassExW(&wc);

    // A hidden top-level window rather than a message-only one: message-only windows get no
    // broadcasts, and WinPin needs TaskbarCreated (to restore its tray icon after Explorer
    // restarts) and the display / theme change notifications. Never shown.
    HWND hiddenWnd = CreateWindowExW(WS_EX_TOOLWINDOW, kMainClassName, L"WinPin", WS_POPUP, 0, 0, 0, 0,
                                      nullptr, nullptr, hInstance, nullptr);
    if (!hiddenWnd) return 1;

    // Let Explorer's TaskbarCreated broadcast through when WinPin runs elevated.
    if (g_taskbarCreatedMsg) ChangeWindowMessageFilterEx(hiddenWnd, g_taskbarCreatedMsg, MSGFLT_ALLOW, nullptr);

    g_config.RemoveLegacyFiles();
    g_config.Load();
    g_tracker = std::make_unique<WindowTracker>(hInstance, g_config);
    g_tray = std::make_unique<TrayIcon>(hiddenWnd, hInstance);

    g_tray->OnRequestMenu = []() {
        TrayIcon::MenuState state;
        state.enabled = g_tracker->IsEnabled();
        state.startupEnabled = g_config.IsStartupEnabled();
        state.hotkeyEnabled = g_config.IsHotkeyEnabled();
        state.hotkeyAvailable = g_hotkeyAvailable;
        state.alwaysOnTopApps = g_config.AlwaysOnTopApps();
        g_tray->ShowContextMenu(state);
    };
    g_tray->OnRemoveAlwaysOnTopApp = [](const std::wstring& app) { g_config.SetAlwaysOnTopApp(app, false); };
    g_tray->OnCommand = [hiddenWnd](TrayCommand cmd) { HandleTrayCommand(hiddenWnd, cmd); };

    g_tracker->OnElevationFailure = []() {
        g_tray->NotifyBalloon(L"WinPin", L"Run WinPin as administrator to pin elevated windows.");
    };

    g_tracker->Start(hiddenWnd);
    g_tray->Show();
    UpdateHotkey(hiddenWnd);
    SetTimer(hiddenWnd, kResyncTimerId, kResyncIntervalMs, nullptr);

    g_updater = std::make_unique<Updater>(hiddenWnd);
    g_updater->Notify = [](const std::wstring& title, const std::wstring& message) {
        if (g_tray) g_tray->NotifyBalloon(title, message);
    };
    g_updater->Start();

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    g_tray.reset();
    g_tracker.reset();

    Gdiplus::GdiplusShutdown(gdiplusToken);
    CoUninitialize();
    if (instanceMutex) {
        ReleaseMutex(instanceMutex);
        CloseHandle(instanceMutex);
    }
    return static_cast<int>(msg.wParam);
}
