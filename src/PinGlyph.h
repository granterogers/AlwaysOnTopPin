#pragma once
#include <objidl.h>
#include <gdiplus.h>

enum class PinInk {
    Normal,   // unpinned, window active: the same ink as the native caption glyphs
    Inactive, // unpinned, window inactive: dimmed like the native caption glyphs
    Accent,   // pinned
};

// Shared glyph drawing so the title-bar overlay and the tray icon render identically.
// The glyph's ink is scaled to fill a size x size box. onLightBackground picks dark ink (and a
// deeper accent) for light title bars, light ink for dark ones.
void DrawPinGlyph(Gdiplus::Graphics& g, int size, bool pinned, bool onLightBackground = false,
                  PinInk ink = PinInk::Normal);

// Same glyph in an explicit colour (the tray icon keeps its own fixed colours).
void DrawPinGlyphColor(Gdiplus::Graphics& g, int size, bool pinned, const Gdiplus::Color& color);
