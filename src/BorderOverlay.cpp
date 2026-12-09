#include "BorderOverlay.h"
#include "dpi_utils.h"
#include <objidl.h>
#include <gdiplus.h>
#include <dwmapi.h>

namespace {
constexpr wchar_t kClassName[] = L"WinPinBorderWnd";

void AddRoundRect(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float r) {
    float d = r * 2.0f;
    path.StartFigure();
    path.AddArc(x, y, d, d, 180, 90);
    path.AddArc(x + w - d, y, d, d, 270, 90);
    path.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    path.AddArc(x, y + h - d, d, d, 90, 90);
    path.CloseFigure();
}
} // namespace

const wchar_t* BorderOverlay::ClassName() {
    return kClassName;
}

void BorderOverlay::RegisterWindowClass(HINSTANCE hInstance) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = hInstance;
    wc.lpszClassName = kClassName;
    RegisterClassExW(&wc);
}

BorderOverlay::BorderOverlay(HINSTANCE hInstance) {
    // WS_EX_TRANSPARENT so clicks pass straight through to whatever is underneath —
    // this overlay is purely decorative.
    m_hwnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,
        kClassName, L"", WS_POPUP,
        0, 0, 1, 1,
        nullptr, nullptr, hInstance, nullptr);
}

BorderOverlay::~BorderOverlay() {
    if (m_hwnd) DestroyWindow(m_hwnd);
}

void BorderOverlay::Show() {
    if (!IsWindowVisible(m_hwnd)) ShowWindow(m_hwnd, SW_SHOWNOACTIVATE);
}

void BorderOverlay::Hide() {
    if (IsWindowVisible(m_hwnd)) ShowWindow(m_hwnd, SW_HIDE);
}

void BorderOverlay::UpdateForWindow(HWND target, UINT dpiValue) {
    // GetWindowRect includes the several px of invisible resize border most windows carry,
    // which would leave a visible gap between the frame and the border. The DWM extended
    // frame bounds match the window's actual visible edges, so the border hugs it tightly.
    RECT targetRect{};
    if (FAILED(DwmGetWindowAttribute(target, DWMWA_EXTENDED_FRAME_BOUNDS, &targetRect, sizeof(targetRect)))) {
        GetWindowRect(target, &targetRect);
    }

    const bool zoomed = IsZoomed(target) != FALSE;
    int thickness = (dpi::Scale(5, dpiValue) * 7) / 10; // 30% thinner than the original 5px

    // Windows 11 rounds the corners of normal (not maximized) windows with an 8 px radius;
    // follow them so the ring doesn't leave square blue corners floating off the window.
    float innerRadius = (dpi::IsWindows11OrGreater() && !zoomed) ? static_cast<float>(dpi::Scale(8, dpiValue)) : 0.0f;

    // A maximized window's edges are at the screen edges, so an outside ring would be
    // off-screen: draw it just inside the window instead.
    RECT ring = targetRect;
    if (!zoomed) InflateRect(&ring, thickness, thickness);

    int w = ring.right - ring.left;
    int h = ring.bottom - ring.top;
    if (w <= thickness * 2 || h <= thickness * 2) return;

    unsigned key = (zoomed ? 1u : 0u) | (dpiValue << 1);
    if (EqualRect(&ring, &m_paintedRect) && key == m_paintedKey) return; // unchanged
    bool sameSize = (m_paintedRect.right - m_paintedRect.left) == w && (m_paintedRect.bottom - m_paintedRect.top) == h;
    if (sameSize && key == m_paintedKey) {
        SetWindowPos(m_hwnd, nullptr, ring.left, ring.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        m_paintedRect = ring;
        return;
    }

    POINT topLeft{ring.left, ring.top};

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
        Gdiplus::Bitmap bmp(w, h, w * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(bits));
        Gdiplus::Graphics g(&bmp);
        g.Clear(Gdiplus::Color(0, 0, 0, 0));

        // Even-odd fill between the outer shape and an inset inner one (exactly where the
        // target window itself sits) leaves a hollow frame with a fully transparent center.
        Gdiplus::GraphicsPath path;
        path.SetFillMode(Gdiplus::FillModeAlternate);
        if (innerRadius > 0.0f) {
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            AddRoundRect(path, 0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h), innerRadius + thickness);
            AddRoundRect(path, static_cast<float>(thickness), static_cast<float>(thickness),
                         static_cast<float>(w - thickness * 2), static_cast<float>(h - thickness * 2), innerRadius);
        } else {
            path.AddRectangle(Gdiplus::Rect(0, 0, w, h));
            path.AddRectangle(Gdiplus::Rect(thickness, thickness, w - thickness * 2, h - thickness * 2));
        }

        Gdiplus::SolidBrush brush(Gdiplus::Color(255, 0, 120, 215));
        g.FillPath(&brush, &path);
    }

    HDC memDC = CreateCompatibleDC(nullptr);
    HGDIOBJ oldBmp = SelectObject(memDC, dib);

    SIZE sz{w, h};
    POINT srcPt{0, 0};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(m_hwnd, nullptr, &topLeft, &sz, memDC, &srcPt, 0, &blend, ULW_ALPHA);

    SelectObject(memDC, oldBmp);
    DeleteDC(memDC);
    DeleteObject(dib);

    m_paintedRect = ring;
    m_paintedKey = key;
}
