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

} // namespace

void DrawPinGlyph(Gdiplus::Graphics& g, int size, bool pinned, bool onLightBackground) {
    using namespace Gdiplus;

    wchar_t glyph[2] = {pinned ? kPinnedGlyph : kUnpinnedGlyph, L'\0'};
    Color unpinnedInk = onLightBackground ? Color(255, 32, 32, 32) : Color(255, 255, 255, 255);
    Color color = pinned ? Color(255, 0, 120, 215) : unpinnedInk;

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
    // for this glyph), then nudge down a bit: the eye anchors on the solid head, which
    // sits above the ink box's geometric center because the glyph's thin tail carries
    // little visual weight but stretches the box downward — verified against a mock
    // minimize dash before landing on the 12% figure.
    float targetCx = target / 2.0f;
    float targetCy = target / 2.0f + target * 0.12f;

    Matrix transform;
    transform.Translate(-bounds.X, -bounds.Y);
    transform.Scale(scale, scale, MatrixOrderAppend);
    transform.Translate(targetCx - scaledW / 2.0f, targetCy - scaledH / 2.0f, MatrixOrderAppend);
    path.Transform(&transform);

    SolidBrush brush(color);
    g.FillPath(&brush, &path);
}
