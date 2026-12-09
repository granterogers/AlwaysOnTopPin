#include "ButtonLocator.h"
#include "dpi_utils.h"
#include <windows.h>
#include <dwmapi.h>
#include <objbase.h>
#include <oleauto.h>
#include <uiautomation.h>
#include <string>

ButtonLocator::ButtonLocator() = default;

ButtonLocator::~ButtonLocator() {
    if (m_uia) reinterpret_cast<IUIAutomation*>(m_uia)->Release();
}

bool ButtonLocator::Init() {
    IUIAutomation* uia = nullptr;
    HRESULT hr = CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER,
                                   __uuidof(IUIAutomation), reinterpret_cast<void**>(&uia));
    if (SUCCEEDED(hr)) {
        m_uia = uia;
        return true;
    }
    return false;
}

bool ButtonLocator::TryUIAutomation(HWND target, RECT& outRect) {
    if (!m_uia) return false;
    auto* uia = reinterpret_cast<IUIAutomation*>(m_uia);

    IUIAutomationElement* root = nullptr;
    if (FAILED(uia->ElementFromHandle(target, &root)) || !root) return false;

    VARIANT v;
    v.vt = VT_I4;
    v.lVal = UIA_ButtonControlTypeId;
    IUIAutomationCondition* cond = nullptr;
    if (FAILED(uia->CreatePropertyCondition(UIA_ControlTypePropertyId, v, &cond)) || !cond) {
        root->Release();
        return false;
    }

    IUIAutomationElementArray* found = nullptr;
    HRESULT hr = root->FindAll(TreeScope_Descendants, cond, &found);
    cond->Release();
    root->Release();
    if (FAILED(hr) || !found) return false;

    bool matched = false;
    int count = 0;
    found->get_Length(&count);
    for (int i = 0; i < count && !matched; ++i) {
        IUIAutomationElement* elem = nullptr;
        if (FAILED(found->GetElement(i, &elem)) || !elem) continue;

        BSTR name = nullptr;
        elem->get_CurrentName(&name);
        std::wstring nameStr = name ? name : L"";
        if (name) SysFreeString(name);

        if (nameStr.find(L"Minimize") != std::wstring::npos) {
            RECT r{};
            if (SUCCEEDED(elem->get_CurrentBoundingRectangle(&r)) && r.right > r.left && r.bottom > r.top) {
                outRect = r;
                matched = true;
            }
        }
        elem->Release();
    }

    found->Release();
    return matched;
}

RECT ButtonLocator::GeometricFallback(HWND target) {
    // Anchor on the *visible* frame (DWM extended bounds) rather than GetWindowRect, which
    // includes the invisible resize border. Caption buttons are flush with its right edge.
    RECT frame{};
    if (FAILED(DwmGetWindowAttribute(target, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof(frame)))) {
        GetWindowRect(target, &frame);
    }

    // Effective on-screen DPI (the monitor's, for DPI-unaware windows).
    UINT dpiValue = dpi::GetDpiForWindowSafe(target);

    // Standard Windows 10/11 caption buttons are 46 logical px wide and span the title bar
    // (caption + top frame, which is what SM_CYCAPTION + frame metrics add up to).
    int btnW = dpi::Scale(46, dpiValue);
    int btnH = GetSystemMetricsForDpi(SM_CYCAPTION, dpiValue) +
               GetSystemMetricsForDpi(SM_CYSIZEFRAME, dpiValue) +
               GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpiValue);

    // Close is always present; minimize + maximize are present (possibly disabled) when the
    // window has either box. The leftmost caption button is therefore 1 or 3 cells in.
    LONG style = GetWindowLongW(target, GWL_STYLE);
    int cellsFromRight = (style & (WS_MINIMIZEBOX | WS_MAXIMIZEBOX)) ? 3 : 1;

    RECT r{};
    r.right = frame.right - (cellsFromRight - 1) * btnW;
    r.left = r.right - btnW;
    r.top = frame.top;
    r.bottom = r.top + btnH;
    return r;
}

PinPosition ButtonLocator::Locate(HWND target) {
    PinPosition pos;
    RECT btnRect{};
    if (!TryUIAutomation(target, btnRect)) {
        btnRect = GeometricFallback(target);
    }

    // Make the pin a real button-cell: same width/height as minimize's own, sitting
    // immediately to its left with zero gap — exactly how the standard caption buttons
    // sit edge-to-edge against each other. This guarantees no overlap with minimize's
    // own hit zone and gives the pin the same click-target size as a real button.
    int buttonWidth = btnRect.right - btnRect.left;
    pos.rect.right = btnRect.left;
    pos.rect.left = btnRect.left - buttonWidth;
    pos.rect.top = btnRect.top;
    pos.rect.bottom = btnRect.bottom;
    pos.valid = true;
    return pos;
}
