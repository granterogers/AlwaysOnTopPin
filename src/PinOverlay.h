#pragma once
#include <windows.h>
#include <functional>

// A topmost, non-activating layered window shaped like a real caption-button cell,
// rendering a pin glyph plus a hover highlight next to a tracked window's minimize button.
class PinOverlay {
public:
    PinOverlay(HINSTANCE hInstance, HWND target, std::function<void(HWND)> onClick);
    ~PinOverlay();

    PinOverlay(const PinOverlay&) = delete;
    PinOverlay& operator=(const PinOverlay&) = delete;

    static void RegisterWindowClass(HINSTANCE hInstance);
    static const wchar_t* ClassName();

    void SetPinned(bool pinned);
    bool IsPinned() const { return m_pinned; }

    // cellRect is the full button-cell in screen coordinates — same size as the real
    // minimize button's own rect.
    void MoveTo(RECT cellRect, UINT dpiValue);
    void Show();
    void Hide();

    HWND Handle() const { return m_hwnd; }
    HWND TargetWindow() const { return m_target; }

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    void Paint();
    void SetHovered(bool hovered);

    HWND m_hwnd = nullptr;
    HWND m_target = nullptr;
    bool m_pinned = false;
    bool m_hovered = false;
    std::function<void(HWND)> m_onClick;

    RECT m_lastRect{0, 0, 0, 0};
    UINT m_lastDpi = 96;
    bool m_hasPosition = false;
};
