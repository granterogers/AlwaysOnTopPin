#include "ButtonLocator.h"
#include "dpi_utils.h"
#include "Trace.h"
#include <windows.h>
#include <dwmapi.h>
#include <objbase.h>
#include <oleauto.h>
#include <uiautomation.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

// How long a UIA result is trusted before it is re-checked even if nothing changed, and how
// soon a window that fell back to geometry is retried (UIA trees are often built lazily
// after the window first appears).
constexpr ULONGLONG kRevalidateMs = 10000;
constexpr ULONGLONG kRetryFallbackMs = 2000;
// While a window is being resized, re-query at most this often (the cached top-right-anchored
// offsets stay correct during a resize, so the pin keeps tracking in between).
constexpr ULONGLONG kResizeRequeryMs = 300;
// After a window appears or changes layout, look again this long after the change: custom
// title bars (Electron, Chromium) lay out their own controls and drag regions a moment later.
constexpr ULONGLONG kSettleMs[] = {1000, 3000};
constexpr int kSettleSteps = 2;
// A window's UI thread must answer a no-op message within this long to be queried; one that
// doesn't is left alone for kBusyBackoffMs (the pin keeps its last or estimated position).
constexpr UINT kResponsiveTimeoutMs = 50;
constexpr ULONGLONG kBusyBackoffMs = 1000;
// UI Automation's own limits for one cross-process call (defaults: 2 s to connect, 20 s per
// call), so an app that stops answering mid-walk costs at most about this long.
constexpr DWORD kUiaConnectionTimeoutMs = 500;
constexpr DWORD kUiaTransactionTimeoutMs = 1000;
// Upper bound on UIA elements visited per lookup.
constexpr int kVisitBudget = 400;
// Width of the top-right strip the UIA walk covers, in caption-button cells: the caption
// buttons themselves plus room for the pin to slide a few cells left of them.
constexpr int kStripCells = 9;
// How far the pin may slide left off an app's own title-bar controls, in cells.
constexpr int kMaxShiftCells = 5;

bool IsInteractiveControl(CONTROLTYPEID type) {
    switch (type) {
    case UIA_ButtonControlTypeId:
    case UIA_SplitButtonControlTypeId:
    case UIA_MenuItemControlTypeId:
    case UIA_HyperlinkControlTypeId:
    case UIA_CheckBoxControlTypeId:
    case UIA_RadioButtonControlTypeId:
    case UIA_ComboBoxControlTypeId:
    case UIA_EditControlTypeId:
    case UIA_TabItemControlTypeId:
        return true;
    default:
        return false;
    }
}

struct Candidate {
    RECT r;
    bool namedMinimize;
};

bool Intersects(const RECT& a, const RECT& b) {
    RECT tmp;
    return IntersectRect(&tmp, &a, &b) != FALSE;
}

bool LooksLikeMinimizeName(const wchar_t* s) {
    if (!s) return false;
    // English "Minimize" plus the common Latin-script forms (Minimieren, Minimizar, Minimiser,
    // Minimizza...) and the "Minimize" automation ids some frameworks use. Anything else is
    // handled by the layout rule below, which needs no names at all.
    return wcsstr(s, L"inimi") != nullptr || wcsstr(s, L"INIMI") != nullptr;
}

// ---- WM_NCHITTEST probing ---------------------------------------------------------------
// Apps that draw their own title bar still tell Windows where their caption buttons are by
// answering WM_NCHITTEST with HTMINBUTTON / HTMAXBUTTON / HTCLOSE (that is what snap layouts
// rely on). It is the app's own, locale-independent answer, so it is used to check, and when
// needed correct, what UI Automation reports (Firefox's UIA bounds for its caption buttons
// are wrong, for example).

// Hit-test code at a physical screen point, or -1 if the window didn't answer promptly.
int HitTest(HWND target, int x, int y) {
    DWORD_PTR result = 0;
    LPARAM lp = MAKELPARAM(static_cast<WORD>(static_cast<SHORT>(x)), static_cast<WORD>(static_cast<SHORT>(y)));
    if (!SendMessageTimeoutW(target, WM_NCHITTEST, 0, lp, SMTO_ABORTIFHUNG, 100, &result)) return -1;
    return static_cast<int>(static_cast<LRESULT>(result));
}

// Hit-test coordinates are only meaningful without DPI virtualization in between, i.e. for
// windows that see physical pixels (per-monitor aware, or anything at 96 DPI).
bool CanHitTest(HWND target) {
    DPI_AWARENESS_CONTEXT ctx = GetWindowDpiAwarenessContext(target);
    DPI_AWARENESS awareness = ctx ? GetAwarenessFromDpiAwarenessContext(ctx) : DPI_AWARENESS_INVALID;
    if (awareness == DPI_AWARENESS_PER_MONITOR_AWARE) return true;
    return dpi::GetDpiForWindowSafe(target) == 96;
}

// Scans the caption row for the run of 'code' nearest the right edge and measures its full
// extent. Returns false if the window never answers with that code there.
bool HitTestButton(HWND target, const RECT& frame, UINT dpi, int code, RECT& out) {
    const int y = frame.top + dpi::Scale(10, dpi);
    const int xEnd = frame.right - dpi::Scale(46 * 4 + 8, dpi);
    int right = -1, left = -1;
    for (int x = frame.right - 1; x >= xEnd; --x) {
        int ht = HitTest(target, x, y);
        if (ht == -1) return false;
        if (ht == code) {
            if (right < 0) right = x + 1;
            left = x;
        } else if (right >= 0) {
            break; // end of the run
        }
    }
    if (right < 0) return false;

    // Vertical extent at the run's centre. The very top rows usually answer HTTOP (resize
    // edge) even though the button is drawn from the frame's top, so snap to the top there.
    const int cx = (left + right) / 2;
    int top = -1, bottom = -1;
    for (int yy = frame.top; yy < frame.top + dpi::Scale(72, dpi); ++yy) {
        int ht = HitTest(target, cx, yy);
        if (ht == -1) return false;
        if (ht == code) {
            if (top < 0) top = yy;
            bottom = yy + 1;
        } else if (top >= 0) {
            break;
        }
    }
    if (top < 0) return false;
    if (top - frame.top <= dpi::Scale(6, dpi)) top = frame.top;

    int w = right - left, h = bottom - top;
    if (w < dpi::Scale(16, dpi) || w > dpi::Scale(90, dpi) || h < dpi::Scale(14, dpi) || h > dpi::Scale(72, dpi)) return false;
    out = RECT{left, top, right, bottom};
    return true;
}

// Custom title bars put their own controls next to the caption buttons (VS Code's layout
// toggles, Firefox's tab list). Such apps answer HTCLIENT over those controls and HTCAPTION
// over empty title bar, and usually expose the controls through UIA as well. Slide the pin
// cell left to the nearest stretch of title bar that is empty by both accounts, at most a few
// cells, so it never sits on top of one of the app's own buttons.
// Returns how far the cell moved (0 if it was already clear or nothing clear was found).
int ShiftOffAppControls(HWND target, const RECT& cell, UINT dpi, const std::vector<RECT>& controls) {
    const int w = cell.right - cell.left;
    const int y = (cell.top + cell.bottom) / 2;
    const int maxShift = dpi::Scale(46 * kMaxShiftCells, dpi);
    const int xMin = cell.left - maxShift;

    // App controls sharing the pin's row and lying left of the caption buttons.
    const int slack = dpi::Scale(4, dpi);
    std::vector<RECT> blockers;
    for (const RECT& c : controls) {
        if (c.left >= cell.right - dpi::Scale(2, dpi)) continue; // the caption buttons themselves
        if (c.top >= cell.bottom - slack || c.bottom <= cell.top + slack) continue;
        if (c.right <= xMin) continue;
        blockers.push_back(c);
    }
    auto blocked = [&](int x) {
        for (const RECT& c : blockers) {
            if (x >= c.left && x < c.right) return true;
        }
        return false;
    };

    // Codes from cell.right-1 leftwards; true where the title bar is empty (draggable).
    std::vector<char> free;
    free.reserve(static_cast<size_t>(cell.right - xMin));
    for (int x = cell.right - 1; x >= xMin; --x) {
        bool isFree = false;
        if (!blocked(x)) {
            int ht = HitTest(target, x, y);
            if (ht == -1) return 0;
            isFree = ht == HTCAPTION;
        }
        free.push_back(isFree ? 1 : 0);
        if (x == cell.left && free.size() == static_cast<size_t>(w)) {
            bool allFree = true;
            for (char f : free) allFree = allFree && f;
            if (allFree) return 0; // default position is clear
        }
    }
    // First (rightmost) run of w consecutive free pixels.
    int run = 0;
    for (size_t i = 0; i < free.size(); ++i) {
        run = free[i] ? run + 1 : 0;
        if (run >= w) {
            int newRight = cell.right - static_cast<int>(i) + w - 1;
            return cell.right - newRight;
        }
    }
    return 0;
}

RECT VisibleFrame(HWND target) {
    RECT frame{};
    if (FAILED(DwmGetWindowAttribute(target, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof(frame)))) {
        GetWindowRect(target, &frame);
    }
    return frame;
}

} // namespace

ButtonLocator::ButtonLocator() = default;

ButtonLocator::~ButtonLocator() {
    if (m_walker) reinterpret_cast<IUIAutomationTreeWalker*>(m_walker)->Release();
    if (m_cacheRequest) reinterpret_cast<IUIAutomationCacheRequest*>(m_cacheRequest)->Release();
    if (m_uia) reinterpret_cast<IUIAutomation*>(m_uia)->Release();
}

bool ButtonLocator::Init() {
    IUIAutomation* uia = nullptr;
    HRESULT hr = CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER,
                                   __uuidof(IUIAutomation), reinterpret_cast<void**>(&uia));
    if (FAILED(hr) || !uia) return false;
    m_uia = uia;

    IUIAutomation2* uia2 = nullptr;
    if (SUCCEEDED(uia->QueryInterface(__uuidof(IUIAutomation2), reinterpret_cast<void**>(&uia2))) && uia2) {
        uia2->put_ConnectionTimeout(kUiaConnectionTimeoutMs);
        uia2->put_TransactionTimeout(kUiaTransactionTimeoutMs);
        uia2->Release();
    }

    // Fetch everything we look at in the same cross-process round trip as the element itself.
    IUIAutomationCacheRequest* cr = nullptr;
    if (SUCCEEDED(uia->CreateCacheRequest(&cr)) && cr) {
        cr->AddProperty(UIA_BoundingRectanglePropertyId);
        cr->AddProperty(UIA_ControlTypePropertyId);
        cr->AddProperty(UIA_NamePropertyId);
        cr->AddProperty(UIA_AutomationIdPropertyId);
        m_cacheRequest = cr;
    }

    IUIAutomationTreeWalker* walker = nullptr;
    if (SUCCEEDED(uia->get_ControlViewWalker(&walker)) && walker) m_walker = walker;

    return m_cacheRequest && m_walker;
}

void ButtonLocator::Forget(HWND target) {
    m_cache.erase(target);
}

void ButtonLocator::ForgetAll() {
    m_cache.clear();
    m_busyThreadUntil.clear();
}

bool ButtonLocator::Responsive(HWND target, ULONGLONG now) {
    DWORD thread = GetWindowThreadProcessId(target, nullptr);
    auto busy = m_busyThreadUntil.find(thread);
    if (busy != m_busyThreadUntil.end()) {
        if (now < busy->second) return false;
        m_busyThreadUntil.erase(busy);
    }
    if (IsHungAppWindow(target)) {
        m_busyThreadUntil[thread] = now + kBusyBackoffMs;
        return false;
    }
    DWORD_PTR result = 0;
    if (SendMessageTimeoutW(target, WM_NULL, 0, 0, SMTO_ABORTIFHUNG | SMTO_ERRORONEXIT, kResponsiveTimeoutMs, &result)) {
        return true;
    }
    m_busyThreadUntil[thread] = GetTickCount64() + kBusyBackoffMs;
    return false;
}

bool ButtonLocator::FindMinimizeViaUia(HWND target, const RECT& frame, UINT dpi, RECT& outMin,
                                       std::vector<RECT>* controls, std::wstring* trace) {
    auto* uia = reinterpret_cast<IUIAutomation*>(m_uia);
    auto* cr = reinterpret_cast<IUIAutomationCacheRequest*>(m_cacheRequest);
    auto* walker = reinterpret_cast<IUIAutomationTreeWalker*>(m_walker);
    if (!uia || !cr || !walker) return false;

    // Only the top-right corner matters: room for close/maximize/minimize plus the cells the
    // pin may slide across, and a bit more than the tallest caption.
    RECT strip{frame.right - dpi::Scale(46 * kStripCells, dpi), frame.top - dpi::Scale(4, dpi),
               frame.right + dpi::Scale(4, dpi), frame.top + dpi::Scale(64, dpi)};

    IUIAutomationElement* root = nullptr;
    if (FAILED(uia->ElementFromHandleBuildCache(target, cr, &root)) || !root) return false;

    std::vector<Candidate> candidates;
    int budget = kVisitBudget;

    // Depth-first walk that only descends into elements overlapping the strip, so page
    // content, editors and side panels are never touched.
    struct Walker {
        IUIAutomationTreeWalker* walker;
        IUIAutomationCacheRequest* cr;
        const RECT& strip;
        const RECT& frame;
        UINT dpi;
        std::vector<Candidate>& out;
        std::vector<RECT>* controls;
        int& budget;
        std::wstring* trace;

        void Trace(IUIAutomationElement* e, const RECT& r, CONTROLTYPEID type, int depth, const wchar_t* what) {
            if (!trace) return;
            BSTR name = nullptr, id = nullptr;
            e->get_CachedName(&name);
            e->get_CachedAutomationId(&id);
            wchar_t line[512];
            swprintf_s(line, L"%*s%d [%ld,%ld %ldx%ld] '%s' id='%s' -> %s\n", depth * 2, L"", static_cast<int>(type),
                       r.left, r.top, r.right - r.left, r.bottom - r.top, name ? name : L"", id ? id : L"", what);
            if (name) SysFreeString(name);
            if (id) SysFreeString(id);
            *trace += line;
        }

        void Consider(IUIAutomationElement* e, const RECT& r) {
            int w = r.right - r.left, h = r.bottom - r.top;
            if (h < dpi::Scale(16, dpi) || h > dpi::Scale(64, dpi)) return;
            if (w < dpi::Scale(20, dpi) || w > dpi::Scale(90, dpi)) return;
            if (r.top > frame.top + dpi::Scale(14, dpi)) return;
            if (r.right > frame.right + dpi::Scale(4, dpi)) return;

            bool named = false;
            BSTR name = nullptr;
            if (SUCCEEDED(e->get_CachedName(&name)) && name) {
                named = LooksLikeMinimizeName(name);
                SysFreeString(name);
            }
            if (!named) {
                BSTR id = nullptr;
                if (SUCCEEDED(e->get_CachedAutomationId(&id)) && id) {
                    named = LooksLikeMinimizeName(id);
                    SysFreeString(id);
                }
            }
            out.push_back({r, named});
        }

        void Walk(IUIAutomationElement* parent, int depth) {
            IUIAutomationElement* child = nullptr;
            walker->GetFirstChildElementBuildCache(parent, cr, &child);
            while (child && budget-- > 0) {
                RECT r{};
                child->get_CachedBoundingRectangle(&r);
                bool empty = r.right <= r.left || r.bottom <= r.top;
                CONTROLTYPEID type = 0;
                child->get_CachedControlType(&type);
                if (!empty && Intersects(r, strip)) {
                    if (controls && IsInteractiveControl(type) && r.bottom - r.top <= dpi::Scale(64, dpi)) {
                        controls->push_back(r);
                    }
                    if (type == UIA_ButtonControlTypeId) {
                        size_t before = out.size();
                        Consider(child, r);
                        Trace(child, r, type, depth, out.size() > before ? (out.back().namedMinimize ? L"candidate (named minimize)" : L"candidate") : L"button rejected");
                    } else if (depth < 16) {
                        Trace(child, r, type, depth, L"descend");
                        Walk(child, depth + 1);
                    }
                } else if (empty && depth < 3) {
                    Trace(child, r, type, depth, L"descend (empty bounds)");
                    // Some frameworks report empty bounds for structural containers near the root.
                    Walk(child, depth + 1);
                }
                IUIAutomationElement* next = nullptr;
                walker->GetNextSiblingElementBuildCache(child, cr, &next);
                child->Release();
                child = next;
            }
            if (child) child->Release();
        }
    } w{walker, cr, strip, frame, dpi, candidates, controls, budget, trace};

    w.Walk(root, 0);
    root->Release();
    if (candidates.empty()) return false;

    // 1) A button that says it is minimize (rightmost if several).
    const Candidate* best = nullptr;
    for (const auto& c : candidates) {
        if (c.namedMinimize && (!best || c.r.right > best->r.right)) best = &c;
    }
    if (best) {
        outMin = best->r;
        return true;
    }

    // 2) Layout: the caption buttons are a run of equal cells flush with the right edge
    //    (close, maximize, minimize from the right). Take the run's third cell, or its last if
    //    shorter — a close-only window then gets the pin beside close.
    std::sort(candidates.begin(), candidates.end(),
              [](const Candidate& a, const Candidate& b) { return a.r.right > b.r.right; });
    const RECT& first = candidates.front().r;
    if (first.right < frame.right - dpi::Scale(8, dpi)) return false;

    const int tol = dpi::Scale(3, dpi);
    RECT run = first;
    int runLen = 1;
    for (size_t i = 1; i < candidates.size() && runLen < 3; ++i) {
        const RECT& c = candidates[i].r;
        bool adjacent = std::abs(c.right - run.left) <= tol;
        bool sameSize = std::abs((c.bottom - c.top) - (first.bottom - first.top)) <= tol &&
                        std::abs((c.right - c.left) - (first.right - first.left)) <= tol * 2;
        if (adjacent && sameSize) {
            run = c;
            ++runLen;
        }
    }
    outMin = run;
    return true;
}

bool ButtonLocator::FindButton(HWND target, const RECT& frame, UINT dpi, RECT& outMin, bool& reportsButtons,
                               std::vector<RECT>& controls, std::wstring* trace) {
    reportsButtons = false;
    controls.clear();
    RECT uiaRect{};
    bool uiaOk = FindMinimizeViaUia(target, frame, dpi, uiaRect, &controls, trace);
    if (!uiaOk) controls.clear();
    bool hitTestable = CanHitTest(target);

    if (uiaOk) {
        if (!hitTestable) {
            outMin = uiaRect;
            return true;
        }
        // Accept UIA's answer when the window agrees it is the minimize button (or doesn't
        // answer). Otherwise look for the window's own minimize button along the caption row.
        int cx = (uiaRect.left + uiaRect.right) / 2, cy = (uiaRect.top + uiaRect.bottom) / 2;
        int ht = HitTest(target, cx, cy);
        if (ht == HTMINBUTTON || ht == -1) {
            if (trace) *trace += L"hit-test confirms uia\n";
            reportsButtons = ht == HTMINBUTTON;
            outMin = uiaRect;
            return true;
        }
        // Only override when the two don't overlap at all and agree on the button's size.
        // Standard DWM-drawn frames answer hit-tests from DefWindowProc's classic metrics,
        // which are narrower and offset from the buttons DWM actually draws (and UIA reports
        // correctly): usually a partial overlap, but in high-contrast mode the classic buttons
        // are less than half as wide and sit entirely inside maximize/close. So a much
        // narrower hit-test button means UIA is right; a same-size button elsewhere means UIA
        // is reporting something else (Firefox).
        RECT hit{};
        bool hitMin = HitTestButton(target, frame, dpi, HTMINBUTTON, hit);
        reportsButtons = hitMin;
        bool disjoint = hit.right <= uiaRect.left || hit.left >= uiaRect.right;
        bool sameSize = (hit.right - hit.left) * 4 >= (uiaRect.right - uiaRect.left) * 3;
        if (hitMin && disjoint && sameSize) {
            if (trace) *trace += L"hit-test overrides uia (minimize)\n";
            controls.clear(); // UIA's bounds for this window can't be trusted
            outMin = hit;
            return true;
        }
        // Hit-testing agrees roughly, finds no minimize (close-only window: UIA picked close),
        // or the title bar doesn't report its buttons through hit-testing. UIA stands.
        if (trace) *trace += L"keeping uia\n";
        outMin = uiaRect;
        return true;
    }

    // No usable UIA answer: ask the window directly.
    if (hitTestable) {
        RECT hit{};
        if (HitTestButton(target, frame, dpi, HTMINBUTTON, hit) ||
            HitTestButton(target, frame, dpi, HTCLOSE, hit)) {
            if (trace) *trace += L"hit-test only\n";
            reportsButtons = true;
            outMin = hit;
            return true;
        }
    }
    return false;
}

RECT ButtonLocator::GeometricMinimize(HWND target, const RECT& frame, UINT dpiValue) {
    // Standard Windows 10/11 caption buttons are 46 logical px wide, flush with the visible
    // frame's right edge, and span the caption plus the top frame (only the caption when the
    // window is maximized, as the frame is then off-screen).
    int btnW = dpi::Scale(46, dpiValue);
    int btnH = GetSystemMetricsForDpi(SM_CYCAPTION, dpiValue);
    if (!IsZoomed(target)) {
        btnH += GetSystemMetricsForDpi(SM_CYSIZEFRAME, dpiValue) +
                GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpiValue);
    }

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
    RECT frame = VisibleFrame(target);
    if (frame.right <= frame.left || frame.bottom <= frame.top) return pos;

    // Effective on-screen DPI (the monitor's, for DPI-unaware windows).
    UINT dpiValue = dpi::GetDpiForWindowSafe(target);
    bool zoomed = IsZoomed(target) != FALSE;
    LONG frameW = frame.right - frame.left, frameH = frame.bottom - frame.top;
    ULONGLONG now = GetTickCount64();

    auto it = m_cache.find(target);
    bool query = true;
    if (it != m_cache.end()) {
        const Cached& c = it->second;
        ULONGLONG age = now - c.queriedAt;
        bool layoutChanged = c.dpi != dpiValue || c.zoomed != zoomed;
        bool resized = c.frameW != frameW || c.frameH != frameH;
        bool settling = c.settleStep < kSettleSteps && age >= kSettleMs[c.settleStep];
        query = layoutChanged || (resized && age >= kResizeRequeryMs) || settling ||
                age >= (c.fromUia ? kRevalidateMs : kRetryFallbackMs);
    }
    if (query && it != m_cache.end() && now < it->second.retryAt) query = false;
    // Never block on a busy or hung app: UIA and hit-testing would wait for it. Keep the last
    // known layout, or estimate one for a window seen for the first time, and look again soon.
    bool responsive = true;
    if (query) {
        responsive = Responsive(target, now);
        if (!responsive && it != m_cache.end()) {
            it->second.retryAt = now + kBusyBackoffMs;
            query = false;
            WP_TRACE(L"locate %p: app busy, keeping last layout", target);
        }
    }

    if (query) {
        // A new window or a layout change starts the settle re-checks over; otherwise this is
        // the next settle step (or a plain revalidation once they are done).
        int settleStep = 0;
        if (it != m_cache.end()) {
            const Cached& prev = it->second;
            bool changed = prev.dpi != dpiValue || prev.zoomed != zoomed || prev.frameW != frameW ||
                           prev.frameH != frameH;
            settleStep = changed ? 0 : std::min(prev.settleStep + 1, kSettleSteps);
        }

        RECT minRect{};
        bool reportsButtons = false;
        std::vector<RECT> controls;
        bool found = responsive && FindButton(target, frame, dpiValue, minRect, reportsButtons, controls);
        if (!found) minRect = GeometricMinimize(target, frame, dpiValue);
        bool fromUia = found;
        LONG shift = 0;
        if (reportsButtons) {
            RECT cell{2 * minRect.left - minRect.right, minRect.top, minRect.left, minRect.bottom};
            shift = ShiftOffAppControls(target, cell, dpiValue, controls);
        }

        // The pin is a real button cell: same size as minimize, immediately to its left with
        // no gap, exactly like the native caption buttons sit against each other.
        LONG cellW = minRect.right - minRect.left;
        Cached c;
        c.fromRightR = frame.right - minRect.left + shift;
        c.fromRightL = c.fromRightR + cellW;
        c.fromTopT = minRect.top - frame.top;
        c.fromTopB = minRect.bottom - frame.top;
        c.frameW = frameW;
        c.frameH = frameH;
        c.dpi = dpiValue;
        c.zoomed = zoomed;
        c.fromUia = fromUia;
        c.queriedAt = now;
        c.settleStep = settleStep;
        // A window seen while its app was busy got an estimate: look again once it answers.
        if (!responsive) c.retryAt = now + kBusyBackoffMs;
        it = m_cache.insert_or_assign(target, c).first;
        WP_TRACE(L"locate %p: %s frame [%ld,%ld %ldx%ld] dpi %u zoomed %d min [%ld,%ld %ldx%ld] shift %ld settle %d took %llu ms",
                 target, found ? L"found" : (responsive ? L"estimated" : L"estimated (app busy)"), frame.left, frame.top,
                 frameW, frameH, dpiValue, zoomed ? 1 : 0, minRect.left, minRect.top, minRect.right - minRect.left,
                 minRect.bottom - minRect.top, shift, settleStep, GetTickCount64() - now);
    }

    const Cached& c = it->second;
    pos.rect.left = frame.right - c.fromRightL;
    pos.rect.right = frame.right - c.fromRightR;
    pos.rect.top = frame.top + c.fromTopT;
    pos.rect.bottom = frame.top + c.fromTopB;
    pos.valid = pos.rect.right > pos.rect.left && pos.rect.bottom > pos.rect.top;
    return pos;
}

std::wstring ButtonLocator::Describe(HWND target) {
    RECT frame = VisibleFrame(target);
    UINT dpiValue = dpi::GetDpiForWindowSafe(target);
    std::wstring out;
    wchar_t head[256];
    swprintf_s(head, L"frame [%ld,%ld %ldx%ld] dpi %u zoomed %d\n", frame.left, frame.top,
               frame.right - frame.left, frame.bottom - frame.top, dpiValue, IsZoomed(target) ? 1 : 0);
    out += head;
    RECT minRect{};
    bool reportsButtons = false;
    std::vector<RECT> controls;
    bool ok = FindButton(target, frame, dpiValue, minRect, reportsButtons, controls, &out);
    if (reportsButtons) out += L"window reports caption buttons via hit-test\n";
    swprintf_s(head, L"locate %s min [%ld,%ld %ldx%ld]\n", ok ? L"ok" : L"failed", minRect.left, minRect.top,
               minRect.right - minRect.left, minRect.bottom - minRect.top);
    out += head;
    Forget(target);
    PinPosition p = Locate(target);
    swprintf_s(head, L"pin [%ld,%ld %ldx%ld]\n", p.rect.left, p.rect.top, p.rect.right - p.rect.left,
               p.rect.bottom - p.rect.top);
    out += head;
    return out;
}
