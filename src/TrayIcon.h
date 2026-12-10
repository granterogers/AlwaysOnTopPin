#pragma once
#include <windows.h>
#include <shellapi.h>
#include <functional>
#include <string>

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
        bool hotkeyAvailable = true; // false: Ctrl+Win+T could not be set up
    };
    void ShowContextMenu(const MenuState& state);
    void NotifyBalloon(const std::wstring& title, const std::wstring& message);

    std::function<void()> OnRequestMenu;
    std::function<void(TrayCommand)> OnCommand;

private:
    HICON CreateAppIcon(bool enabled);

    HWND m_owner;
    HINSTANCE m_hInstance;
    NOTIFYICONDATAW m_nid{};
    HICON m_iconEnabled = nullptr;
    HICON m_iconDisabled = nullptr;
    bool m_shown = false;
};
