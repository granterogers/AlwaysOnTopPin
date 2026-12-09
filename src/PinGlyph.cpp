#include "PinGlyph.h"

namespace {

// Segoe Fluent/MDL2 Assets icon-font codepoints: "Pin" and "Pinned".
constexpr wchar_t kUnpinnedGlyph = static_cast<wchar_t>(0xE718);
constexpr wchar_t kPinnedGlyph = static_cast<wchar_t>(0xE840);

const Gdiplus::FontFamily& IconFontFamily() {
    static Gdiplus::FontFamily fluent(L"Segoe Fluent Icons");
    if (fluent.GetLastStatus() == Gdiplus::Ok) return fluent;
    static Gdiplus::FontFamily mdl2(L"Segoe MDL2 Assets");
    return mdl2;
}

Gdiplus::Color InkColor(PinInk ink, bool onLight) {
    using Gdiplus::Color;
    switch (ink) {
        case PinInk::Accent:
            // Windows accent blue; the lighter tint on dark title bars, as Windows 11 does,
            // keeps the contrast up.
            return onLight ? Color(255, 0, 103, 192) : Color(255, 76, 194, 255);
        case PinInk::Inactive:
            // The dimmed glyph colour native caption buttons use in an inactive window.
            return onLight ? Color(255, 146, 146, 146) : Color(255, 121, 121, 121);
        case PinInk::Normal:
        default:
            return onLight ? Color(255, 0, 0, 0) : Color(255, 255, 255, 255);
    }
}

} // namespace

void DrawPinGlyph(Gdiplus::Graphics& g, int size, bool pinned, bool onLightBackground, PinInk ink) {
    DrawPinGlyphColor(g, size, pinned, InkColor(pinned ? PinInk::Accent : ink, onLightBackground));
}

void DrawPinGlyphColor(Gdiplus::Graphics& g, int size, bool pinned, const Gdiplus::Color& color) {
    using namespace Gdiplus;

    wchar_t glyph[2] = {pinned ? kPinnedGlyph : kUnpinnedGlyph, L'\0'};

    float target = static_cast<float>(size);
    float emSize = target * 1.6f; // oversized em box; cropped to true ink bounds below

    GraphicsPath path;
    path.AddString(glyph, 1, &IconFontFamily(), FontStyleRegular, emSize, PointF(0, 0),
                    StringFormat::GenericTypographic());

    RectF bounds;
    path.GetBounds(&bounds);
    if (bounds.Width <= 0 || bounds.Height <= 0) return;

    float longSide = bounds.Width > bounds.Height ? bounds.Width : bounds.Height;
    float scale = target / longSide;
    float scaledW = bounds.Width * scale;
    float scaledH = bounds.Height * scale;

    // Center on the true ink bounds (not DrawString's line-box metrics, which don't match
    // for this glyph), then nudge down slightly: the eye anchors on the solid head, which
    // sits above the ink box's geometric centre because the thin tail stretches the box
    // downward. 5 % lines the head up with the native maximize/close glyphs at caption size.
    float targetCx = target / 2.0f;
    float targetCy = target / 2.0f + target * 0.05f;

    Matrix transform;
    transform.Translate(-bounds.X, -bounds.Y);
    transform.Scale(scale, scale, MatrixOrderAppend);
    transform.Translate(targetCx - scaledW / 2.0f, targetCy - scaledH / 2.0f, MatrixOrderAppend);
    path.Transform(&transform);

    SolidBrush brush(color);
    g.FillPath(&brush, &path);
}
