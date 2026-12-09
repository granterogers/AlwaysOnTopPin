#include "BorderOverlay.h"
#include "dpi_utils.h"
#include <objidl.h>
#include <gdiplus.h>
#include <dwmapi.h>

namespace {
constexpr wchar_t kClassName[] = L"WinPinBorderWnd";
}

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
        WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT | WS_EX_TOPMOST,
        kClassName, L"", WS_POPUP,
        0, 0, 1, 1,
        nullptr, nullptr, hInstance, nullptr);
}

BorderOverlay::~BorderOverlay() {
    if (m_hwnd) DestroyWindow(m_hwnd);
}

void BorderOverlay::Show() {
    ShowWindow(m_hwnd, SW_SHOWNOACTIVATE);
}

void BorderOverlay::Hide() {
    ShowWindow(m_hwnd, SW_HIDE);
}

void BorderOverlay::UpdateForWindow(HWND target, UINT dpiValue) {
    // GetWindowRect includes the several px of invisible resize border most windows carry,
    // which would leave a visible gap between the frame and the border. The DWM extended
    // frame bounds match the window's actual visible edges, so the border hugs it tightly.
    RECT targetRect{};
    if (FAILED(DwmGetWindowAttribute(target, DWMWA_EXTENDED_FRAME_BOUNDS, &targetRect, sizeof(targetRect)))) {
        GetWindowRect(target, &targetRect);
    }

    int thickness = (dpi::Scale(5, dpiValue) * 7) / 10; // 30% thinner than the original 5px
    int w = (targetRect.right - targetRect.left) + thickness * 2;
    int h = (targetRect.bottom - targetRect.top) + thickness * 2;
    if (w < 1 || h < 1) return;

    POINT topLeft{targetRect.left - thickness, targetRect.top - thickness};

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

        // Even-odd fill between the outer rect and an inset inner rect (exactly where the
        // target window itself sits) leaves a hollow frame with a fully transparent center.
        Gdiplus::GraphicsPath path;
        path.SetFillMode(Gdiplus::FillModeAlternate);
        path.AddRectangle(Gdiplus::Rect(0, 0, w, h));
        path.AddRectangle(Gdiplus::Rect(thickness, thickness, w - thickness * 2, h - thickness * 2));

        Gdiplus::SolidBrush brush(Gdiplus::Color(255, 0, 120, 215));
        g.FillPath(&brush, &path);
    }

    HDC memDC = CreateCompatibleDC(nullptr);
    HGDIOBJ oldBmp = SelectObject(memDC, dib);

    SIZE sz{w, h};
    POINT srcPt{0, 0};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(m_hwnd, nullptr, &topLeft, &sz, memDC, &srcPt, 0, &blend, ULW_ALPHA);
    SetWindowPos(m_hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);

    SelectObject(memDC, oldBmp);
    DeleteDC(memDC);
    DeleteObject(dib);
}
