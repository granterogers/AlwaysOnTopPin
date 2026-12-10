#include "Hotkey.h"
#include "Trace.h"

namespace {
// Marks the filler key event WinPin sends itself, so the hook lets it through.
constexpr ULONG_PTR kSelfInjected = 0x57504B31; // "WPK1"
// An unassigned virtual key: sent between the consumed T and the release of Win, so Windows
// doesn't take the Win release for a lone Win press and open Start.
constexpr WORD kFillerKey = 0xFF;

HWND g_hookNotify = nullptr;
int g_hookId = 0;
bool g_consumingT = false;

bool Down(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }

void SendFillerKey() {
    INPUT in[2] = {};
    in[0].type = INPUT_KEYBOARD;
    in[0].ki.wVk = kFillerKey;
    in[0].ki.dwExtraInfo = kSelfInjected;
    in[1] = in[0];
    in[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(2, in, sizeof(INPUT));
}
} // namespace

bool GlobalHotkey::Start(HWND notifyWnd, int id) {
    Stop();
    m_notify = notifyWnd;
    m_id = id;
    m_registered = RegisterHotKey(notifyWnd, id, MOD_CONTROL | MOD_WIN | MOD_NOREPEAT, 'T') != FALSE;
    if (m_registered) {
        WP_TRACE(L"shortcut registered");
        return true;
    }
    // Reserved by someone else: watch the keyboard instead.
    g_hookNotify = notifyWnd;
    g_hookId = id;
    m_hookReady = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    m_hookThread = CreateThread(nullptr, 0, &GlobalHotkey::HookThread, this, 0, &m_hookThreadId);
    if (!m_hookThread) {
        CloseHandle(m_hookReady);
        m_hookReady = nullptr;
        return false;
    }
    WaitForSingleObject(m_hookReady, 5000);
    CloseHandle(m_hookReady);
    m_hookReady = nullptr;
    if (!m_hookOk) {
        WaitForSingleObject(m_hookThread, 5000);
        CloseHandle(m_hookThread);
        m_hookThread = nullptr;
        WP_TRACE(L"shortcut unavailable: reserved, and the keyboard hook failed");
        return false;
    }
    WP_TRACE(L"shortcut reserved by another app: using a keyboard hook");
    return true;
}

void GlobalHotkey::Stop() {
    if (m_registered) {
        UnregisterHotKey(m_notify, m_id);
        m_registered = false;
    }
    if (m_hookThread) {
        PostThreadMessageW(m_hookThreadId, WM_QUIT, 0, 0);
        WaitForSingleObject(m_hookThread, 5000);
        CloseHandle(m_hookThread);
        m_hookThread = nullptr;
        m_hookThreadId = 0;
    }
}

DWORD WINAPI GlobalHotkey::HookThread(LPVOID param) {
    auto* self = static_cast<GlobalHotkey*>(param);
    MSG msg;
    PeekMessageW(&msg, nullptr, WM_USER, WM_USER, PM_NOREMOVE); // create the message queue
    HHOOK hook = SetWindowsHookExW(WH_KEYBOARD_LL, &GlobalHotkey::HookProc, GetModuleHandleW(nullptr), 0);
    self->m_hookOk = hook != nullptr;
    SetEvent(self->m_hookReady);
    if (!hook) return 1;
    // Nothing else runs on this thread, so the hook always answers at once.
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        DispatchMessageW(&msg);
    }
    UnhookWindowsHookEx(hook);
    g_consumingT = false;
    return 0;
}

LRESULT CALLBACK GlobalHotkey::HookProc(int code, WPARAM wParam, LPARAM lParam) {
    if (code == HC_ACTION) {
        const auto* k = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lParam);
        if (k->dwExtraInfo != kSelfInjected && k->vkCode == 'T') {
            bool keyDown = wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN;
            if (keyDown) {
                bool combo = Down(VK_CONTROL) && (Down(VK_LWIN) || Down(VK_RWIN)) && !Down(VK_MENU) && !Down(VK_SHIFT);
                if (combo) {
                    if (!g_consumingT) { // not the key's auto-repeat
                        g_consumingT = true;
                        PostMessageW(g_hookNotify, WM_HOTKEY, static_cast<WPARAM>(g_hookId), 0);
                        SendFillerKey();
                    }
                    return 1;
                }
            } else if (g_consumingT) {
                g_consumingT = false;
                return 1;
            }
        }
    }
    return CallNextHookEx(nullptr, code, wParam, lParam);
}
