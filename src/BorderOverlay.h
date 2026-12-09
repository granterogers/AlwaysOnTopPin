#pragma once
#include <windows.h>

// A click-through, per-pixel-alpha frame drawn just outside a pinned window's edges.
class BorderOverlay {
public:
    explicit BorderOverlay(HINSTANCE hInstance);
    ~BorderOverlay();

    BorderOverlay(const BorderOverlay&) = delete;
    BorderOverlay& operator=(const BorderOverlay&) = delete;

    static void RegisterWindowClass(HINSTANCE hInstance);
    static const wchar_t* ClassName();

    void UpdateForWindow(HWND target, UINT dpiValue);
    void Show();
    void Hide();
    HWND Handle() const { return m_hwnd; }

private:
    HWND m_hwnd = nullptr;
    RECT m_paintedRect{0, 0, 0, 0};
    unsigned m_paintedKey = ~0u;
};
