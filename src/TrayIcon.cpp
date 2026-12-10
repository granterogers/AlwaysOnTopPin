#include "TrayIcon.h"
#include "PinGlyph.h"
#include "version.h"
#include "Trace.h"
#include <objidl.h>
#include <gdiplus.h>

namespace {
constexpr UINT_PTR kTrayIconId = 1;

enum MenuId {
    kMenuToggleEnabled = 1001,
    kMenuToggleStartup,
    kMenuToggleHotkey,
    kMenuEditExclusions,
    kMenuReloadExclusions,
    kMenuCheckForUpdates,
    kMenuAbout,
    kMenuExit,
    kMenuAlwaysOnTopFirst = 2001, // one per app in the "Always on Top Apps" submenu
    kMenuAlwaysOnTopLast = 2999,
};
}

TrayIcon::TrayIcon(HWND ownerWnd, HINSTANCE hInstance) : m_owner(ownerWnd), m_hInstance(hInstance) {
    m_iconEnabled = CreateAppIcon(true);
    m_iconDisabled = CreateAppIcon(false);

    m_nid.cbSize = sizeof(m_nid);
    m_nid.hWnd = m_owner;
    m_nid.uID = kTrayIconId;
    m_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    m_nid.uCallbackMessage = WM_WINPIN_TRAYICON;
    m_nid.hIcon = m_iconEnabled;
    wcsncpy_s(m_nid.szTip, L"WinPin v" WINPIN_VERSION_WSTR, _TRUNCATE);
}

TrayIcon::~TrayIcon() {
    Remove();
    if (m_iconEnabled) DestroyIcon(m_iconEnabled);
    if (m_iconDisabled) DestroyIcon(m_iconDisabled);
}

HICON TrayIcon::CreateAppIcon(bool enabled) {
    using namespace Gdiplus;
    const int size = 32;
    Bitmap bmp(size, size, PixelFormat32bppPARGB);
    Graphics g(&bmp);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.Clear(Color(0, 0, 0, 0));
    DrawPinGlyphColor(g, size, enabled, enabled ? Color(255, 0, 120, 215) : Color(255, 255, 255, 255));

    HICON icon = nullptr;
    bmp.GetHICON(&icon);
    return icon;
}

void TrayIcon::Show() {
    // NIM_MODIFY fails if the taskbar no longer has the icon (it was restarted), so fall back
    // to adding it.
    BOOL ok = m_shown && Shell_NotifyIconW(NIM_MODIFY, &m_nid);
    if (!ok) ok = Shell_NotifyIconW(NIM_ADD, &m_nid);
    WP_TRACE(L"tray icon %s", ok ? L"shown" : L"could not be shown");
    m_shown = true;
}

void TrayIcon::Readd() {
    m_shown = false;
    Show();
}

void TrayIcon::Remove() {
    if (m_shown) {
        Shell_NotifyIconW(NIM_DELETE, &m_nid);
        m_shown = false;
    }
}

void TrayIcon::HandleTrayMessage(LPARAM lParam) {
    UINT mouseMsg = LOWORD(lParam);
    if ((mouseMsg == WM_RBUTTONUP || mouseMsg == WM_LBUTTONUP || mouseMsg == WM_CONTEXTMENU) && OnRequestMenu) {
        OnRequestMenu();
    }
}

void TrayIcon::ShowContextMenu(const MenuState& state) {
    POINT pt{};
    GetCursorPos(&pt);

    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING | (state.enabled ? MF_CHECKED : 0), kMenuToggleEnabled,
                state.enabled ? L"Disable Pin Overlays" : L"Enable Pin Overlays");
    AppendMenuW(menu, MF_STRING | (state.startupEnabled ? MF_CHECKED : 0), kMenuToggleStartup, L"Run at Startup");
    AppendMenuW(menu, MF_STRING | (state.hotkeyEnabled ? MF_CHECKED : 0), kMenuToggleHotkey,
                state.hotkeyEnabled && !state.hotkeyAvailable ? L"Keyboard Shortcut (Ctrl+Win+T: in use by another app)"
                                                              : L"Keyboard Shortcut (Ctrl+Win+T)");

    HMENU apps = CreatePopupMenu();
    if (state.alwaysOnTopApps.empty()) {
        AppendMenuW(apps, MF_STRING | MF_GRAYED, 0, L"None yet: right-click a pin to add its app");
    } else {
        AppendMenuW(apps, MF_STRING | MF_GRAYED, 0, L"Click an app to remove it:");
        UINT id = kMenuAlwaysOnTopFirst;
        for (const std::wstring& app : state.alwaysOnTopApps) {
            if (id > kMenuAlwaysOnTopLast) break;
            AppendMenuW(apps, MF_STRING | MF_CHECKED, id++, app.c_str());
        }
    }
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(apps), L"Always on Top Apps");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kMenuEditExclusions, L"Edit Exclusion List...");
    AppendMenuW(menu, MF_STRING, kMenuReloadExclusions, L"Reload Exclusions");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kMenuCheckForUpdates, L"Check for Updates");
    AppendMenuW(menu, MF_STRING, kMenuAbout, L"About WinPin");
    AppendMenuW(menu, MF_STRING, kMenuExit, L"Exit");

    // Required so the menu dismisses correctly when the user clicks away (MSDN NOTIFYICON sample).
    SetForegroundWindow(m_owner);
    int cmd = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, m_owner, nullptr);
    PostMessageW(m_owner, WM_NULL, 0, 0);
    DestroyMenu(menu); // and its submenu

    if (cmd >= kMenuAlwaysOnTopFirst && cmd <= kMenuAlwaysOnTopLast) {
        size_t index = static_cast<size_t>(cmd - kMenuAlwaysOnTopFirst);
        if (index < state.alwaysOnTopApps.size() && OnRemoveAlwaysOnTopApp) {
            OnRemoveAlwaysOnTopApp(state.alwaysOnTopApps[index]);
        }
        return;
    }
    if (!cmd || !OnCommand) return;
    switch (cmd) {
        case kMenuToggleEnabled: OnCommand(TrayCommand::ToggleEnabled); break;
        case kMenuToggleStartup: OnCommand(TrayCommand::ToggleStartup); break;
        case kMenuToggleHotkey: OnCommand(TrayCommand::ToggleHotkey); break;
        case kMenuEditExclusions: OnCommand(TrayCommand::EditExclusions); break;
        case kMenuReloadExclusions: OnCommand(TrayCommand::ReloadExclusions); break;
        case kMenuCheckForUpdates: OnCommand(TrayCommand::CheckForUpdates); break;
        case kMenuAbout: OnCommand(TrayCommand::About); break;
        case kMenuExit: OnCommand(TrayCommand::Exit); break;
    }
}

void TrayIcon::NotifyBalloon(const std::wstring& title, const std::wstring& message) {
    NOTIFYICONDATAW nid = m_nid;
    nid.uFlags = NIF_INFO;
    wcsncpy_s(nid.szInfoTitle, title.c_str(), _TRUNCATE);
    wcsncpy_s(nid.szInfo, message.c_str(), _TRUNCATE);
    nid.dwInfoFlags = NIIF_INFO;
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}
