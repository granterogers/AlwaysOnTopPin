#pragma once
#include <windows.h>

// The global Ctrl+Win+T shortcut. Posts WM_HOTKEY (wParam = id) to the notify window when it
// is pressed. Uses RegisterHotKey where it can; where the combination is already reserved
// (Windows 11 24H2's Explorer registers every Win+T variant), it watches the keyboard with a
// low-level hook on a thread of its own instead, as PowerToys does, and consumes the T so the
// reserved action doesn't also run.
class GlobalHotkey {
public:
    GlobalHotkey() = default;
    ~GlobalHotkey() { Stop(); }
    GlobalHotkey(const GlobalHotkey&) = delete;
    GlobalHotkey& operator=(const GlobalHotkey&) = delete;

    // Returns false if neither way works.
    bool Start(HWND notifyWnd, int id);
    void Stop();
    bool IsActive() const { return m_registered || m_hookThread != nullptr; }
    bool UsesHook() const { return m_hookThread != nullptr; }

private:
    static DWORD WINAPI HookThread(LPVOID param);
    static LRESULT CALLBACK HookProc(int code, WPARAM wParam, LPARAM lParam);

    HWND m_notify = nullptr;
    int m_id = 0;
    bool m_registered = false;
    HANDLE m_hookThread = nullptr;
    DWORD m_hookThreadId = 0;
    HANDLE m_hookReady = nullptr;
    bool m_hookOk = false;
};
