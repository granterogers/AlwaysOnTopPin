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

namespace {

constexpr wchar_t kMainClassName[] = L"WinPinMainWnd";
constexpr UINT_PTR kResyncTimerId = 1;
constexpr UINT kResyncIntervalMs = 500;
// One WinPin per user session; an updated instance waits here for the old one to exit.
constexpr wchar_t kSingleInstanceMutex[] = L"Local\\WinPin.SingleInstance.6f1c2d9e";
constexpr DWORD kUpdateHandoverWaitMs = 30000;

Config g_config;
std::unique_ptr<WindowTracker> g_tracker;
std::unique_ptr<TrayIcon> g_tray;
std::unique_ptr<Updater> g_updater;
UINT g_taskbarCreatedMsg = 0;

void ShowAbout(HWND owner) {
    MessageBoxW(owner,
                L"WinPin v" WINPIN_VERSION_WSTR L"\n\n"
                L"Adds a pin button next to every window's minimize button. Click it to keep "
                L"that window always on top; click again to release it.\n\n"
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

LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == g_taskbarCreatedMsg && g_taskbarCreatedMsg != 0) {
        if (g_tray) g_tray->Show();
        return 0;
    }

    switch (msg) {
        case WM_TIMER:
            if (wParam == kResyncTimerId && g_tracker) g_tracker->OnTimerTick();
            else if (g_updater) g_updater->OnTimer(wParam);
            return 0;

        case WM_WINPIN_UPDATER:
            // An installed update has started the new version: hand over by exiting.
            if (g_updater && g_updater->OnResult(lParam)) DestroyWindow(hwnd);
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

    HWND hiddenWnd = CreateWindowExW(0, kMainClassName, L"WinPin", 0, 0, 0, 0, 0,
                                      HWND_MESSAGE, nullptr, hInstance, nullptr);
    if (!hiddenWnd) return 1;

    g_config.Load();
    g_tracker = std::make_unique<WindowTracker>(hInstance, g_config);
    g_tray = std::make_unique<TrayIcon>(hiddenWnd, hInstance);

    g_tray->OnRequestMenu = [hiddenWnd]() {
        g_tray->ShowContextMenu(g_tracker->IsEnabled(), g_config.IsStartupEnabled());
    };
    g_tray->OnCommand = [hiddenWnd](TrayCommand cmd) { HandleTrayCommand(hiddenWnd, cmd); };

    g_tracker->OnElevationFailure = []() {
        g_tray->NotifyBalloon(L"WinPin", L"Run WinPin as administrator to pin elevated windows.");
    };

    g_tracker->Start();
    g_tray->Show();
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
