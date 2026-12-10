#pragma once
#include <windows.h>
#include <shellapi.h>
#include <functional>
#include <string>
#include <vector>

#define WM_WINPIN_TRAYICON (WM_APP + 1)

enum class TrayCommand {
    ToggleEnabled,
    ToggleStartup,
    ToggleHotkey,
    EditExclusions,
    ReloadExclusions,
    CheckForUpdates,
    About,
    Exit,
};

class TrayIcon {
public:
    TrayIcon(HWND ownerWnd, HINSTANCE hInstance);
    ~TrayIcon();

    void Show();
    void Remove();
    // Explorer restarted (TaskbarCreated): the new taskbar has no icons, so add ours again.
    void Readd();

    // Call from the owner's WndProc when it receives WM_WINPIN_TRAYICON.
    void HandleTrayMessage(LPARAM lParam);

    struct MenuState {
        bool enabled = true;
        bool startupEnabled = false;
        bool hotkeyEnabled = true;
        bool hotkeyAvailable = true; // false: another app already uses Ctrl+Win+T
        std::vector<std::wstring> alwaysOnTopApps;
    };
    void ShowContextMenu(const MenuState& state);
    void NotifyBalloon(const std::wstring& title, const std::wstring& message);

    std::function<void()> OnRequestMenu;
    std::function<void(TrayCommand)> OnCommand;
    // An app was picked from the "Always on Top Apps" submenu: take it off the list.
    std::function<void(const std::wstring&)> OnRemoveAlwaysOnTopApp;

private:
    HICON CreateAppIcon(bool enabled);

    HWND m_owner;
    HINSTANCE m_hInstance;
    NOTIFYICONDATAW m_nid{};
    HICON m_iconEnabled = nullptr;
    HICON m_iconDisabled = nullptr;
    bool m_shown = false;
};
