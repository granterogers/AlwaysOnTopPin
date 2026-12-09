#include "PinOverlay.h"
#include "PinGlyph.h"
#include "dpi_utils.h"
#include <objidl.h>
#include <gdiplus.h>

namespace {
constexpr wchar_t kClassName[] = L"WinPinOverlayWnd";
constexpr int kGlyphSize = 20; // logical px at 96 DPI — the glyph itself, independent of cell size
}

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

PinOverlay::PinOverlay(HINSTANCE hInstance, HWND target, std::function<void(HWND)> onClick)
    : m_target(target), m_onClick(std::move(onClick)) {
    m_hwnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST,
        kClassName, L"", WS_POPUP,
        0, 0, 1, 1,
        nullptr, nullptr, hInstance, nullptr);
    SetWindowLongPtrW(m_hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
}

PinOverlay::~PinOverlay() {
    if (m_hwnd) DestroyWindow(m_hwnd);
}

void PinOverlay::SetPinned(bool pinned) {
    if (m_pinned == pinned) return;
    m_pinned = pinned;
    Paint();
}

void PinOverlay::SetHovered(bool hovered) {
    if (m_hovered == hovered) return;
    m_hovered = hovered;
    Paint();
}

void PinOverlay::MoveTo(RECT cellRect, UINT dpiValue) {
    m_lastRect = cellRect;
    m_lastDpi = dpiValue;
    m_hasPosition = true;
    Paint();
}

void PinOverlay::Show() {
    ShowWindow(m_hwnd, SW_SHOWNOACTIVATE);
}

void PinOverlay::Hide() {
    ShowWindow(m_hwnd, SW_HIDE);
}

void PinOverlay::Paint() {
    if (!m_hasPosition) return;

    int w = m_lastRect.right - m_lastRect.left;
    int h = m_lastRect.bottom - m_lastRect.top;
    if (w < 1 || h < 1) return;
    POINT topLeft{m_lastRect.left, m_lastRect.top};

    // Pick ink colour from whatever title-bar colour is actually under the cell (works for
    // any app's theme, including custom-drawn title bars). The cell's top-left pixel sits
    // outside the rounded hover highlight, and our own alpha=1 fill is visually negligible.
    bool lightBackground = false;
    {
        HDC sdc = GetDC(nullptr);
        COLORREF px = GetPixel(sdc, topLeft.x + 1, topLeft.y + 1);
        ReleaseDC(nullptr, sdc);
        if (px != CLR_INVALID) {
            // Rec. 601 luma, 0..255
            int luma = (GetRValue(px) * 299 + GetGValue(px) * 587 + GetBValue(px) * 114) / 1000;
            lightBackground = luma > 150;
        }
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
        g.Clear(Gdiplus::Color(0, 0, 0, 0));

        // A layered window with per-pixel alpha is click-through wherever alpha is exactly
        // 0 — Windows treats fully transparent pixels as "not part of the window" for hit
        // testing. Since most of this cell is empty space around a thin glyph, that made
        // the real click target only the glyph's ink instead of the whole button cell.
        // Alpha=1 is visually indistinguishable from transparent but keeps the entire cell
        // hit-testable.
        Gdiplus::SolidBrush hitTestFill(Gdiplus::Color(1, 0, 0, 0));
        g.FillRectangle(&hitTestFill, 0, 0, w, h);

        if (m_hovered) {
            // Rounded to match the native caption buttons' own hover highlight shape —
            // a sharp rectangle butted against their rounded one looked like one malformed
            // blob instead of two distinct adjacent buttons.
            float d = static_cast<float>(dpi::Scale(8, m_lastDpi));
            Gdiplus::GraphicsPath hoverPath;
            hoverPath.AddArc(0.0f, 0.0f, d, d, 180, 90);
            hoverPath.AddArc(static_cast<float>(w) - d, 0.0f, d, d, 270, 90);
            hoverPath.AddArc(static_cast<float>(w) - d, static_cast<float>(h) - d, d, d, 0, 90);
            hoverPath.AddArc(0.0f, static_cast<float>(h) - d, d, d, 90, 90);
            hoverPath.CloseFigure();
            Gdiplus::SolidBrush hoverBrush(lightBackground ? Gdiplus::Color(28, 0, 0, 0)
                                                           : Gdiplus::Color(55, 255, 255, 255));
            g.FillPath(&hoverBrush, &hoverPath);
        }

        int glyphSize = dpi::Scale(kGlyphSize, m_lastDpi);
        Gdiplus::GraphicsState state = g.Save();
        g.TranslateTransform(static_cast<float>((w - glyphSize) / 2), static_cast<float>((h - glyphSize) / 2));
        DrawPinGlyph(g, glyphSize, m_pinned, lightBackground);
        g.Restore(state);
    }

    HDC memDC = CreateCompatibleDC(nullptr);
    HGDIOBJ oldBmp = SelectObject(memDC, dib);

    SIZE sz{w, h};
    POINT srcPt{0, 0};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(m_hwnd, nullptr, &topLeft, &sz, memDC, &srcPt, 0, &blend, ULW_ALPHA);

    // UpdateLayeredWindow only moves/resizes/repaints — it doesn't touch z-order. Other
    // windows (notably the target itself, when it's just been made topmost by our own
    // click handler) can jump above us in the topmost band, so re-assert it every paint.
    SetWindowPos(m_hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);

    SelectObject(memDC, oldBmp);
    DeleteDC(memDC);
    DeleteObject(dib);
}

LRESULT CALLBACK PinOverlay::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<PinOverlay*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    switch (msg) {
        case WM_LBUTTONUP:
            if (self && self->m_onClick) self->m_onClick(self->m_target);
            return 0;
        case WM_MOUSEMOVE: {
            if (self && !self->m_hovered) {
                self->SetHovered(true);
                TRACKMOUSEEVENT tme{sizeof(tme)};
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = hwnd;
                TrackMouseEvent(&tme);
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            if (self) self->SetHovered(false);
            return 0;
        case WM_NCHITTEST:
            return HTCLIENT;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}
