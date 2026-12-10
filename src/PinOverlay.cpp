#include "PinOverlay.h"
#include "PinGlyph.h"
#include "dpi_utils.h"
#include "Trace.h"
#include <commctrl.h>
#include <dwmapi.h>
#include <objidl.h>
#include <gdiplus.h>

#define GET_X_LPARAM_(lp) static_cast<int>(static_cast<short>(LOWORD(lp)))
#define GET_Y_LPARAM_(lp) static_cast<int>(static_cast<short>(HIWORD(lp)))

namespace {
constexpr wchar_t kClassName[] = L"WinPinOverlayWnd";

// How often the title-bar colour under a pin is read again while nothing else changes (an
// app switching between light and dark), and how long after an activation change (the title
// bar repaints in its active / inactive colour a moment after the change is announced).
constexpr ULONGLONG kBackgroundRecheckMs = 5000;
constexpr ULONGLONG kBackgroundAfterActivationMs = 150;

// Glyph ink size in logical px (longest side). The native minimize / maximize / close glyphs
// are 10 px with 1 px strokes; a 13 px diagonal pin carries about the same visual weight.
constexpr int kGlyphInk = 13;

// Caption-button fills, measured from the native buttons: a translucent black (light title
// bars) or white (dark title bars) layer over the title-bar colour, so the same values work
// for any app's theme. Windows 11 uses a much subtler hover than Windows 10, and its pressed
// state is lighter than its hover; Windows 10's pressed state is darker.
struct Fill {
    BYTE alpha;
    BYTE grey; // 0 = black layer, 255 = white layer
};
struct Fills {
    Fill hover, pressed;
};
constexpr Fills kWin11Light{{15, 0}, {9, 0}};
constexpr Fills kWin11Dark{{18, 255}, {11, 255}};
constexpr Fills kWin10Light{{26, 0}, {51, 0}};
constexpr Fills kWin10Dark{{26, 255}, {51, 255}};

// Rec. 601 luma, 0..255.
int Luma(COLORREF c) {
    return (GetRValue(c) * 299 + GetGValue(c) * 587 + GetBValue(c) * 114) / 1000;
}
} // namespace

const wchar_t* PinOverlay::ClassName() {
    return kClassName;
}

void PinOverlay::RegisterWindowClass(HINSTANCE hInstance) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &PinOverlay::WndProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = kClassName;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassExW(&wc);
}

PinOverlay::PinOverlay(HINSTANCE hInstance, HWND target, std::function<void(HWND)> onClick,
                       std::function<void(HWND)> onRightClick)
    : m_target(target), m_onClick(std::move(onClick)), m_onRightClick(std::move(onRightClick)) {
    // Not WS_EX_TOPMOST: the tracker stacks the overlay directly above its own target window.
    m_hwnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        kClassName, L"", WS_POPUP,
        0, 0, 1, 1,
        nullptr, nullptr, hInstance, nullptr);
    SetWindowLongPtrW(m_hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));

    // First guess at the title bar's colour, until the tracker reads it from the screen.
    BOOL dark = FALSE;
    if (SUCCEEDED(DwmGetWindowAttribute(target, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark)))) {
        m_lightBackground = !dark;
    }

    // Tooltip, like the native caption buttons have.
    m_tooltip = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, TOOLTIPS_CLASSW, nullptr,
                                WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP,
                                CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
                                m_hwnd, nullptr, hInstance, nullptr);
    if (m_tooltip) {
        TOOLINFOW ti{};
        ti.cbSize = sizeof(ti);
        ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
        ti.hwnd = m_hwnd;
        ti.uId = reinterpret_cast<UINT_PTR>(m_hwnd);
        ti.lpszText = const_cast<wchar_t*>(L"Pin on top");
        SendMessageW(m_tooltip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&ti));
    }
}

PinOverlay::~PinOverlay() {
    if (m_tooltip) DestroyWindow(m_tooltip);
    if (m_hwnd) DestroyWindow(m_hwnd);
}

void PinOverlay::UpdateTooltip() {
    if (!m_tooltip) return;
    TOOLINFOW ti{};
    ti.cbSize = sizeof(ti);
    ti.hwnd = m_hwnd;
    ti.uId = reinterpret_cast<UINT_PTR>(m_hwnd);
    ti.lpszText = const_cast<wchar_t*>(m_pinned ? L"Unpin" : L"Pin on top");
    SendMessageW(m_tooltip, TTM_UPDATETIPTEXTW, 0, reinterpret_cast<LPARAM>(&ti));
}

void PinOverlay::SetPinned(bool pinned) {
    if (m_pinned == pinned) return;
    m_pinned = pinned;
    UpdateTooltip();
    Paint(false);
}

void PinOverlay::SetActive(bool active) {
    if (m_active == active) return;
    m_active = active;
    m_backgroundDueAt = GetTickCount64() + kBackgroundAfterActivationMs;
    Paint(false);
}

void PinOverlay::SetBackground(COLORREF color, ULONGLONG now) {
    m_backgroundDueAt = now + kBackgroundRecheckMs;
    bool light = Luma(color) > 150;
    if (light == m_lightBackground) return;
    m_lightBackground = light;
    Paint(false);
}

void PinOverlay::Invalidate() {
    m_paintedState = ~0u;
    m_paintedRect = RECT{0, 0, 0, 0};
    m_backgroundDueAt = 0;
}

void PinOverlay::SetHovered(bool hovered) {
    if (m_hovered == hovered) return;
    m_hovered = hovered;
    Paint(false);
}

void PinOverlay::SetPressed(bool pressed) {
    if (m_pressed == pressed) return;
    m_pressed = pressed;
    Paint(false);
}

void PinOverlay::MoveTo(RECT cellRect, UINT dpiValue) {
    m_lastRect = cellRect;
    m_lastDpi = dpiValue;
    m_hasPosition = true;
    Paint(false);
}

void PinOverlay::Show() {
    if (m_visible && IsWindowVisible(m_hwnd)) return;
    m_visible = true;
    ShowWindow(m_hwnd, SW_SHOWNOACTIVATE);
}

void PinOverlay::Hide() {
    if (!m_visible && !IsWindowVisible(m_hwnd)) return;
    m_visible = false;
    if (GetCapture() == m_hwnd) ReleaseCapture();
    m_hovered = m_pressed = false;
    ShowWindow(m_hwnd, SW_HIDE);
}

bool PinOverlay::CursorInside() const {
    POINT pt;
    if (!GetCursorPos(&pt)) return false;
    RECT r;
    GetWindowRect(m_hwnd, &r);
    return PtInRect(&r, pt) != FALSE;
}

void PinOverlay::Paint(bool force) {
    if (!m_hasPosition) return;

    int w = m_lastRect.right - m_lastRect.left;
    int h = m_lastRect.bottom - m_lastRect.top;
    if (w < 1 || h < 1) return;
    POINT topLeft{m_lastRect.left, m_lastRect.top};

    // A cell that changed size may now sit over a different title bar: read its colour again
    // with the next batch (BackgroundDue). Until then, draw with the last known colour.
    bool resized = (m_paintedRect.right - m_paintedRect.left) != w || (m_paintedRect.bottom - m_paintedRect.top) != h;
    if (resized) m_backgroundDueAt = 0;
    bool lightBackground = m_lightBackground;

    unsigned state = (m_pinned ? 1u : 0u) | (m_hovered ? 2u : 0u) | (m_pressed ? 4u : 0u) |
                     (m_active ? 8u : 0u) | (lightBackground ? 16u : 0u) | (m_lastDpi << 8);
    if (!force && state == m_paintedState && EqualRect(&m_paintedRect, &m_lastRect)) {
        return; // nothing visible changed (the resync timer calls this twice a second)
    }
    bool sameSize = (m_paintedRect.right - m_paintedRect.left) == w &&
                    (m_paintedRect.bottom - m_paintedRect.top) == h;
    if (!force && state == m_paintedState && sameSize) {
        // Pure move: no need to re-render the bitmap.
        SetWindowPos(m_hwnd, nullptr, topLeft.x, topLeft.y, 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        m_paintedRect = m_lastRect;
        return;
    }

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h; // top-down DIB
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HDC screenDC = GetDC(nullptr);
    HBITMAP dib = CreateDIBSection(screenDC, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screenDC);
    if (!dib || !bits) return;

    {
        // Bind a GDI+ bitmap directly onto the DIB bits; PArgb keeps alpha premultiplied,
        // which is what UpdateLayeredWindow's ULW_ALPHA blend expects.
        Gdiplus::Bitmap bmp(w, h, w * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(bits));
        Gdiplus::Graphics g(&bmp);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        g.Clear(Gdiplus::Color(0, 0, 0, 0));

        // A layered window with per-pixel alpha is click-through wherever alpha is exactly
        // 0. Alpha=1 is visually indistinguishable from transparent but keeps the entire
        // cell hit-testable, like a real caption button.
        Gdiplus::SolidBrush hitTestFill(Gdiplus::Color(1, 0, 0, 0));
        g.FillRectangle(&hitTestFill, 0, 0, w, h);

        if (m_hovered || m_pressed) {
            // A plain full-cell rectangle, exactly like the native minimize/maximize hover.
            bool showPressed = m_pressed && m_hovered;
            const Fills& fills = dpi::IsWindows11OrGreater() ? (lightBackground ? kWin11Light : kWin11Dark)
                                                             : (lightBackground ? kWin10Light : kWin10Dark);
            Fill f = showPressed ? fills.pressed : fills.hover;
            Gdiplus::SolidBrush brush(Gdiplus::Color(f.alpha, f.grey, f.grey, f.grey));
            g.FillRectangle(&brush, 0, 0, w, h);
        }

        PinInk ink = m_pinned ? PinInk::Accent
                              : (m_active || m_hovered ? PinInk::Normal : PinInk::Inactive);
        int glyphSize = dpi::Scale(kGlyphInk, m_lastDpi);
        Gdiplus::GraphicsState gs = g.Save();
        g.TranslateTransform(static_cast<float>(w - glyphSize) / 2.0f,
                             static_cast<float>(h - glyphSize) / 2.0f);
        DrawPinGlyph(g, glyphSize, m_pinned, lightBackground, ink);
        g.Restore(gs);
    }

    HDC memDC = CreateCompatibleDC(nullptr);
    HGDIOBJ oldBmp = SelectObject(memDC, dib);

    SIZE sz{w, h};
    POINT srcPt{0, 0};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    if (!UpdateLayeredWindow(m_hwnd, nullptr, &topLeft, &sz, memDC, &srcPt, 0, &blend, ULW_ALPHA)) {
        WP_TRACE(L"UpdateLayeredWindow failed, error %lu (overlay %p)", GetLastError(), m_hwnd);
    }

    SelectObject(memDC, oldBmp);
    DeleteDC(memDC);
    DeleteObject(dib);

    m_paintedRect = m_lastRect;
    m_paintedState = state;
}

LRESULT CALLBACK PinOverlay::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<PinOverlay*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    switch (msg) {
        case WM_LBUTTONDOWN:
            // Button semantics: press shows the pressed look and captures the mouse; the
            // click only counts if released over the button, as with the native ones.
            WP_TRACE(L"overlay %p (target %p) LBUTTONDOWN at %d,%d", hwnd, self ? self->m_target : nullptr,
                     GET_X_LPARAM_(lParam), GET_Y_LPARAM_(lParam));
            if (self) {
                SetCapture(hwnd);
                self->SetPressed(true);
            }
            return 0;
        case WM_LBUTTONUP:
            if (self) {
                bool inside = self->CursorInside();
                WP_TRACE(L"overlay %p (target %p) LBUTTONUP pressed=%d inside=%d capture=%p", hwnd, self->m_target,
                         self->m_pressed ? 1 : 0, inside ? 1 : 0, GetCapture());
                if (self->m_pressed) {
                    ReleaseCapture(); // WM_CAPTURECHANGED clears the pressed state
                    if (inside && self->m_onClick) self->m_onClick(self->m_target);
                }
            }
            return 0;
        case WM_RBUTTONDOWN:
            return 0;
        case WM_RBUTTONUP:
            // The pin's own menu (pin/unpin, always pin this app).
            if (self && self->m_onRightClick) self->m_onRightClick(self->m_target);
            return 0;
        case WM_CAPTURECHANGED:
            WP_TRACE(L"overlay %p CAPTURECHANGED to %p", hwnd, reinterpret_cast<HWND>(lParam));
            if (self) self->SetPressed(false);
            return 0;
        case WM_MOUSEMOVE: {
            if (!self) return 0;
            if (self->m_pressed) {
                // While captured, hover tracks whether the pointer is still over the button.
                self->SetHovered(self->CursorInside());
            } else if (!self->m_hovered) {
                self->SetHovered(true);
                TRACKMOUSEEVENT tme{sizeof(tme)};
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = hwnd;
                TrackMouseEvent(&tme);
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            if (self && !self->m_pressed) self->SetHovered(false);
            return 0;
        case WM_MOUSEACTIVATE:
            WP_TRACE(L"overlay %p MOUSEACTIVATE hit %d msg 0x%x", hwnd, static_cast<int>(LOWORD(lParam)),
                     static_cast<unsigned>(HIWORD(lParam)));
            return MA_NOACTIVATE;
        case WM_NCHITTEST:
            return HTCLIENT;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}
