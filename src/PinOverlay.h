#pragma once
#include <windows.h>
#include <functional>

// A non-activating layered window shaped like a real caption-button cell, rendering a pin
// glyph with the native caption buttons' hover / pressed / inactive looks next to a tracked
// window's minimize button. The tracker keeps it stacked directly above its target window.
class PinOverlay {
public:
    PinOverlay(HINSTANCE hInstance, HWND target, std::function<void(HWND)> onClick,
               std::function<void(HWND)> onRightClick = nullptr);
    ~PinOverlay();

    PinOverlay(const PinOverlay&) = delete;
    PinOverlay& operator=(const PinOverlay&) = delete;

    static void RegisterWindowClass(HINSTANCE hInstance);
    static const wchar_t* ClassName();

    void SetPinned(bool pinned);
    bool IsPinned() const { return m_pinned; }

    // Whether the target is the foreground window (native caption glyphs dim when it isn't).
    void SetActive(bool active);

    // cellRect is the full button-cell in screen coordinates — same size as the real
    // minimize button's own rect. Repaints only if something visible changed.
    void MoveTo(RECT cellRect, UINT dpiValue);
    void Show();
    void Hide();
    bool IsShown() const { return m_visible; }

    // Forget what was drawn so the next MoveTo repaints, and read the title-bar colour again
    // (after a display, DPI or theme change, which can also discard layered windows' content).
    void Invalidate();

    // The glyph's ink follows the title-bar colour under the cell. Reading the screen makes
    // DWM copy the composed desktop back (about a frame each time), so the tracker reads the
    // points of all pins in one go and hands each its colour.
    bool BackgroundDue(ULONGLONG now) const { return m_visible && m_hasPosition && now >= m_backgroundDueAt; }
    POINT BackgroundPoint() const { return POINT{m_lastRect.left + 1, m_lastRect.top + 1}; }
    void SetBackground(COLORREF color, ULONGLONG now);

    HWND Handle() const { return m_hwnd; }
    HWND TargetWindow() const { return m_target; }

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    void Paint(bool force);
    void SetHovered(bool hovered);
    void SetPressed(bool pressed);
    void UpdateTooltip();
    bool CursorInside() const;

    HWND m_hwnd = nullptr;
    HWND m_tooltip = nullptr;
    HWND m_target = nullptr;
    bool m_pinned = false;
    bool m_hovered = false;
    bool m_pressed = false;
    bool m_active = true;
    bool m_visible = false;
    std::function<void(HWND)> m_onClick;
    std::function<void(HWND)> m_onRightClick;

    RECT m_lastRect{0, 0, 0, 0};
    UINT m_lastDpi = 96;
    bool m_hasPosition = false;

    // What the last Paint() drew, to skip identical repaints from the resync timer.
    RECT m_paintedRect{0, 0, 0, 0};
    unsigned m_paintedState = ~0u;

    // Whether the title bar under the cell is light (a guess from the window's dark-mode
    // setting until the first reading), and when to read it again.
    bool m_lightBackground = true;
    ULONGLONG m_backgroundDueAt = 0;
};
