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

// Vector pushpin for systems where neither icon font has the glyph (some Windows Server
// images ship without Segoe MDL2 Assets): an upright pin in a 16-unit box, tilted 45 degrees
// like the icon-font glyph (head top-right, point bottom-left). Outline only; the needle is an
// open figure, so the result is meant to be stroked (and the head filled when pinned).
void AddFallbackPin(Gdiplus::GraphicsPath& outline, Gdiplus::GraphicsPath& needle) {
    using namespace Gdiplus;
    const PointF head[] = {
        {5.0f, 1.0f}, {11.0f, 1.0f}, {11.0f, 2.4f}, {10.0f, 2.4f}, {10.0f, 6.8f}, {12.6f, 9.4f},
        {12.6f, 10.6f}, {3.4f, 10.6f}, {3.4f, 9.4f}, {6.0f, 6.8f}, {6.0f, 2.4f}, {5.0f, 2.4f},
    };
    outline.AddPolygon(head, static_cast<INT>(sizeof(head) / sizeof(head[0])));
    needle.AddLine(8.0f, 10.6f, 8.0f, 15.2f);
    Matrix tilt;
    tilt.RotateAt(45.0f, PointF(8.0f, 8.0f));
    outline.Transform(&tilt);
    needle.Transform(&tilt);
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

    // No icon font with this glyph: draw the vector pin instead, stroked at the native
    // caption glyphs' ~1 px weight (per 13 px of glyph).
    GraphicsPath needle;
    bool fallback = bounds.Width <= 0 || bounds.Height <= 0;
    float penWidth = 0;
    if (fallback) {
        path.Reset();
        AddFallbackPin(path, needle);
        path.AddPath(&needle, FALSE);
        penWidth = target / 13.0f;
        if (penWidth < 1.0f) penWidth = 1.0f;
        target -= penWidth; // the stroke reaches half a pen beyond the outline on each side
        path.GetBounds(&bounds);
        if (bounds.Width <= 0 || bounds.Height <= 0) return;
    }

    float longSide = bounds.Width > bounds.Height ? bounds.Width : bounds.Height;
    float scale = target / longSide;
    float scaledW = bounds.Width * scale;
    float scaledH = bounds.Height * scale;

    // Center on the true ink bounds (not DrawString's line-box metrics, which don't match
    // for this glyph), then nudge down slightly: the eye anchors on the solid head, which
    // sits above the ink box's geometric centre because the thin tail stretches the box
    // downward. 5 % lines the head up with the native maximize/close glyphs at caption size.
    float targetCx = static_cast<float>(size) / 2.0f;
    float targetCy = static_cast<float>(size) / 2.0f + static_cast<float>(size) * 0.05f;

    Matrix transform;
    transform.Translate(-bounds.X, -bounds.Y);
    transform.Scale(scale, scale, MatrixOrderAppend);
    transform.Translate(targetCx - scaledW / 2.0f, targetCy - scaledH / 2.0f, MatrixOrderAppend);
    path.Transform(&transform);

    SolidBrush brush(color);
    if (!fallback) {
        g.FillPath(&brush, &path);
        return;
    }
    if (pinned) {
        // Filled head, like the icon font's "Pinned" glyph.
        GraphicsPath head;
        GraphicsPath unusedNeedle;
        AddFallbackPin(head, unusedNeedle);
        head.Transform(&transform);
        g.FillPath(&brush, &head);
    }
    Pen pen(color, penWidth);
    pen.SetLineJoin(LineJoinRound);
    pen.SetStartCap(LineCapRound);
    pen.SetEndCap(LineCapRound);
    g.DrawPath(&pen, &path);
}
