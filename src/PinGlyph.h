#pragma once
#include <objidl.h>
#include <gdiplus.h>

// Shared glyph drawing so the title-bar overlay and the tray icon render identically.
// onLightBackground selects dark ink for the unpinned state so the glyph stays visible on
// light title bars; pinned is always the accent blue.
void DrawPinGlyph(Gdiplus::Graphics& g, int size, bool pinned, bool onLightBackground = false);
