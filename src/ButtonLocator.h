#pragma once
#include <windows.h>

struct PinPosition {
    RECT rect{0, 0, 0, 0}; // full button-cell rect, same size as the minimize button's own
    bool valid = false;
};

// Finds where the pin overlay should sit next to a window's minimize button, preferring
// UI Automation and falling back to a geometric estimate when that fails.
class ButtonLocator {
public:
    ButtonLocator();
    ~ButtonLocator();

    bool Init();
    PinPosition Locate(HWND target);

private:
    bool TryUIAutomation(HWND target, RECT& outRect);
    RECT GeometricFallback(HWND target);

    void* m_uia = nullptr; // IUIAutomation*, kept as void* to avoid pulling uiautomation.h into callers
};
