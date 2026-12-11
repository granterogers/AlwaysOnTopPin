#include "ButtonLocator.h"
#include "dpi_utils.h"
#include "Trace.h"
#include <windows.h>
#include <dwmapi.h>
#include <objbase.h>
#include <oleauto.h>
#include <uiautomation.h>
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cwctype>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

// How long a UIA result is trusted before it is re-checked even if nothing changed, and how
// soon a window that fell back to geometry is retried (UIA trees are often built lazily
// after the window first appears).
constexpr ULONGLONG kRevalidateMs = 10000;
// Spread revalidations of windows that appeared together over this much extra time.
constexpr ULONGLONG kRevalidateJitterMs = 5000;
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
// A lookup that finds nothing where an earlier one found the buttons, for the same size, DPI
// and state (typically the window was moving or repainting), keeps the earlier answer and is
// retried this soon, this many times, before the estimate is used.
constexpr ULONGLONG kMissRetryMs = 500;
constexpr int kMaxMisses = 3;
// A background lookup still running after this long is abandoned (it may never return: a
// UI Automation call into an app that is going away has been seen to block for a minute), and
// that window is not looked up again for a while (below).
constexpr ULONGLONG kStuckMs = 2500;
// First skip after a stuck lookup; doubled each time the same window gets stuck again, up to
// kStuckAvoidMs (an app still starting up, like a first Explorer window, usually answers soon).
constexpr ULONGLONG kStuckAvoidFirstMs = 3000;
constexpr ULONGLONG kStuckAvoidMs = 30000;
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
// Narrowest pin (logical px) that may be squeezed into a gap between an app's own title-bar
// controls when no whole cell fits: the glyph plus a little room around it.
constexpr int kMinNarrowCell = 30;
// How far down (logical px) to look for app-drawn title-bar items when the caption buttons
// weren't found and the pin cell is only an estimate.
constexpr int kEstimatedScanHeight = 40;
constexpr UINT kPrintWindowRenderFullContent = 0x00000002; // PW_RENDERFULLCONTENT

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

// Where the pin cell ends up: moved this far left of its default place, and narrowed to
// 'width' (0: as wide as the caption buttons).
struct Slide {
    int shift = 0;
    int width = 0;
    int height = 0; // 0: as tall as the minimize button (or the estimate)
};

// Custom title bars put their own controls next to the caption buttons (VS Code's layout
// toggles, Firefox's tab list, Outlook's and Teams' profile picture). Such apps answer
// HTCLIENT over those controls and HTCAPTION over empty title bar, and usually expose the
// controls through UIA as well. Slide the pin cell left to the nearest stretch of title bar
// that is empty by both accounts, at most a few cells, so it never sits on top of one of the
// app's own buttons. When no stretch is wide enough for a whole cell, the nearest gap between
// controls that still fits a narrower pin (kMinNarrowCell) takes it instead.
// useHitTest false: the window's hit-testing can't tell its controls from empty title bar
// (it answers HTCLIENT everywhere), so only 'controls' count.
// Returns no slide if the default cell is already clear or nothing clear was found.
Slide ShiftOffAppControls(HWND target, const RECT& cell, UINT dpi, const std::vector<RECT>& controls, bool useHitTest) {
    const int w = cell.right - cell.left;
    const int y = (cell.top + cell.bottom) / 2;
    const int maxShift = dpi::Scale(46 * kMaxShiftCells, dpi);
    int xMin = cell.left - maxShift;
    // Never past the window's own left edge.
    RECT wr{};
    if (GetWindowRect(target, &wr)) xMin = std::max<int>(xMin, wr.left + dpi::Scale(8, dpi));
    if (xMin >= cell.left) return {};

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
            if (useHitTest) {
                int ht = HitTest(target, x, y);
                if (ht == -1) return {};
                isFree = ht == HTCAPTION;
            } else {
                isFree = true;
            }
        }
        free.push_back(isFree ? 1 : 0);
        if (x == cell.left && free.size() == static_cast<size_t>(w)) {
            bool allFree = true;
            for (char f : free) allFree = allFree && f;
            if (allFree) return {}; // default position is clear
        }
    }
    // First (rightmost) run of w consecutive free pixels; meanwhile remember the first gap
    // that fits a narrower pin. Index i is x = cell.right - 1 - i.
    const int margin = dpi::Scale(2, dpi);
    const int minW = std::min(w, dpi::Scale(kMinNarrowCell, dpi));
    Slide narrow;
    int run = 0;
    for (size_t i = 0; i <= free.size(); ++i) {
        bool isFree = i < free.size() && free[i];
        if (isFree) {
            if (++run >= w) {
                Slide s;
                s.shift = static_cast<int>(i) - w + 1;
                return s;
            }
            continue;
        }
        // A gap between controls ended at i - 1: [i - run, i - 1].
        if (run > 0 && narrow.width == 0 && run - 2 * margin >= minW) {
            narrow.shift = static_cast<int>(i) - run + margin;
            narrow.width = run - 2 * margin;
        }
        run = 0;
    }
    return narrow;
}

// Apps that draw their whole title bar as web content (new Outlook, new Teams) answer
// HTCLIENT over all of it and don't always expose their own title-bar buttons (profile
// picture, bell, "...") through UI Automation. Their rendering of the window shows where those
// are: whatever has edges in the pin's row. PrintWindow gives the window's own pixels, so
// nothing on top of it (the pin included) gets in the way. Adds one rectangle per drawn item
// found between xMin and the cell's right edge, looking down to scanBottom; adds nothing if the
// window can't be captured.
// inkTop/inkBottom: the rows the drawn items span (unchanged if none was found).
void DrawnTitleBarContent(HWND target, const RECT& cell, UINT dpi, int xMin, int scanBottom, std::vector<RECT>& out,
                          int& inkTop, int& inkBottom, std::wstring* trace) {
    RECT wr{};
    if (!GetWindowRect(target, &wr)) return;
    const int inset = dpi::Scale(2, dpi);
    const int y0 = std::max<int>(cell.top + inset, wr.top + 1);
    const int y1 = std::min<int>(scanBottom - inset, wr.bottom);
    const int x0 = std::max<int>(xMin, wr.left + 1);
    const int x1 = std::min<int>(cell.right, wr.right);
    if (y1 - y0 < 4 || x1 - x0 < 4) return;

    const int bw = wr.right - wr.left, bh = y1 - wr.top;
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = bw;
    bi.bmiHeader.biHeight = -bh; // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HDC screen = GetDC(nullptr);
    HDC mem = screen ? CreateCompatibleDC(screen) : nullptr;
    HBITMAP bmp = mem ? CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
    HGDIOBJ old = bmp ? SelectObject(mem, bmp) : nullptr;
    // PW_RENDERFULLCONTENT: DirectComposition content (WebView2) too, not just GDI.
    bool ok = bmp && bits && PrintWindow(target, mem, kPrintWindowRenderFullContent);
    std::vector<int> ink, colTop, colBottom;
    if (ok) {
        GdiFlush();
        const auto* px = static_cast<const uint32_t*>(bits);
        auto luma = [&](int x, int y) {
            uint32_t p = px[static_cast<size_t>(y - wr.top) * bw + (x - wr.left)];
            int b = p & 0xFF, g = (p >> 8) & 0xFF, r = (p >> 16) & 0xFF;
            return (r * 2 + g * 5 + b) / 8;
        };
        // Edge pixels per column: a clear step to the pixel on the left or above. Smooth
        // backgrounds (gradients, Mica) have none; icons, text and pictures have plenty.
        constexpr int kEdge = 40;
        ink.assign(static_cast<size_t>(x1 - x0), 0);
        colTop.assign(static_cast<size_t>(x1 - x0), y1);
        colBottom.assign(static_cast<size_t>(x1 - x0), y0);
        for (int yy = y0 + 1; yy < y1; ++yy) {
            for (int x = x0 + 1; x < x1; ++x) {
                int l = luma(x, yy);
                if (std::abs(l - luma(x - 1, yy)) > kEdge || std::abs(l - luma(x, yy - 1)) > kEdge) {
                    size_t i = static_cast<size_t>(x - x0);
                    ++ink[i];
                    colTop[i] = std::min(colTop[i], yy - 1);
                    colBottom[i] = std::max(colBottom[i], yy + 1);
                }
            }
        }
    }
    if (old) SelectObject(mem, old);
    if (bmp) DeleteObject(bmp);
    if (mem) DeleteDC(mem);
    if (screen) ReleaseDC(nullptr, screen);
    if (!ok) {
        if (trace) *trace += L"drawn content: window could not be captured\n";
        return;
    }

    // Columns with edges, a few pixels apart at most, make one item; an item with very few
    // edge pixels is a speck (a star in a background picture), not a control.
    const int bridge = dpi::Scale(4, dpi), pad = dpi::Scale(3, dpi);
    constexpr int kMinItemInk = 16;
    int start = -1, last = -1, total = 0;
    auto flush = [&]() {
        if (start < 0 || total < kMinItemInk) return;
        RECT r{x0 + start - pad, cell.top, x0 + last + 1 + pad, cell.bottom};
        out.push_back(r);
        for (int i = start; i <= last; ++i) {
            if (!ink[static_cast<size_t>(i)]) continue;
            inkTop = std::min(inkTop, colTop[static_cast<size_t>(i)]);
            inkBottom = std::max(inkBottom, colBottom[static_cast<size_t>(i)]);
        }
        if (trace) {
            wchar_t line[96];
            swprintf_s(line, L"drawn content [%ld..%ld] ink %d\n", r.left, r.right, total);
            *trace += line;
        }
    };
    for (int i = 0; i < static_cast<int>(ink.size()); ++i) {
        if (!ink[static_cast<size_t>(i)]) continue;
        if (start >= 0 && i - last > bridge) {
            flush();
            start = -1;
        }
        if (start < 0) {
            start = i;
            total = 0;
        }
        last = i;
        total += ink[static_cast<size_t>(i)];
    }
    flush();
}

// The caption button that overlaps 'around' most according to the window itself
// (WM_GETTITLEBARINFOEX: minimize, maximize, help, close), or false if none / no answer.
bool TitleBarInfoButton(HWND target, const RECT& around, RECT& out) {
    TITLEBARINFOEX tbi{};
    tbi.cbSize = sizeof(tbi);
    DWORD_PTR result = 0;
    if (!SendMessageTimeoutW(target, WM_GETTITLEBARINFOEX, 0, reinterpret_cast<LPARAM>(&tbi), SMTO_ABORTIFHUNG, 100,
                             &result)) {
        return false;
    }
    LONG bestArea = 0;
    for (int i = 2; i <= 5; ++i) {
        if (tbi.rgstate[i] & (STATE_SYSTEM_INVISIBLE | STATE_SYSTEM_OFFSCREEN | STATE_SYSTEM_UNAVAILABLE)) continue;
        const RECT& r = tbi.rgrect[i];
        RECT overlap;
        if (r.right <= r.left || r.bottom <= r.top || !IntersectRect(&overlap, &r, &around)) continue;
        LONG area = (overlap.right - overlap.left) * (overlap.bottom - overlap.top);
        if (area > bestArea) {
            bestArea = area;
            out = r;
        }
    }
    return bestArea > 0;
}

// Apps that draw their whole window as web content (new Microsoft Teams) host their caption
// buttons in a small child window of their own, flush with the frame's top-right corner, and
// report them neither through UI Automation (empty bounds) nor through hit-testing (HTCLIENT
// everywhere). Finds such a child and returns its leftmost third, the minimize button.
bool CaptionHostChild(HWND target, const RECT& frame, UINT dpi, RECT& outMin) {
    struct Search {
        RECT frame;
        UINT dpi;
        RECT found;
        bool ok;
    } s{frame, dpi, {}, false};
    EnumChildWindows(
        target,
        [](HWND child, LPARAM lp) -> BOOL {
            auto& s = *reinterpret_cast<Search*>(lp);
            if (!IsWindowVisible(child)) return TRUE;
            RECT r{};
            if (!GetWindowRect(child, &r)) return TRUE;
            const int tol = dpi::Scale(2, s.dpi);
            if (std::abs(r.right - s.frame.right) > tol || std::abs(r.top - s.frame.top) > tol) return TRUE;
            int w = r.right - r.left, h = r.bottom - r.top;
            int cell = w / 3;
            if (h < dpi::Scale(24, s.dpi) || h > dpi::Scale(72, s.dpi)) return TRUE;
            if (cell < dpi::Scale(32, s.dpi) || cell > dpi::Scale(72, s.dpi)) return TRUE;
            s.found = RECT{r.left, r.top, r.left + cell, r.bottom};
            s.ok = true;
            return FALSE;
        },
        reinterpret_cast<LPARAM>(&s));
    if (s.ok) outMin = s.found;
    return s.ok;
}

// Apps that draw their caption buttons as web content without making them accessible
// (Obsidian) answer HTCLIENT over the buttons and HTCAPTION over the empty title bar, and
// nothing in UI Automation. Their buttons then show up in the caption row as a block of
// HTCLIENT flush with the right edge: one to four button-sized islands, possibly separated by
// a pixel or two of HTCAPTION, with draggable title bar to their left. Returns the leftmost
// island (minimize, or close in a close-only window) as tall as the title bar.
bool ClientButtonBlock(HWND target, const RECT& frame, UINT dpi, RECT& outMin) {
    const int y = frame.top + dpi::Scale(10, dpi);
    const int xEnd = std::max<int>(frame.left, frame.right - dpi::Scale(4 * 72 + 64, dpi));
    const int maxGap = dpi::Scale(3, dpi);
    const int minCaption = dpi::Scale(24, dpi);
    const int minIsland = dpi::Scale(28, dpi), maxIsland = dpi::Scale(80, dpi);

    struct Island { int left, right; };
    std::vector<Island> islands;
    int x = frame.right - 1;
    // The resize border along the right edge.
    while (x >= xEnd) {
        int ht = HitTest(target, x, y);
        if (ht == -1) return false;
        if (ht != HTRIGHT && ht != HTTOPRIGHT && ht != HTBORDER && ht != HTTOP) break;
        --x;
    }
    int captionRun = 0, captionStart = 0;
    int islandRight = -1;
    for (; x >= xEnd; --x) {
        int ht = HitTest(target, x, y);
        if (ht == -1) return false;
        if (ht == HTCLIENT) {
            if (captionRun > maxGap) return false; // a gap too wide to be between buttons
            if (islandRight < 0) islandRight = x + 1;
            captionRun = 0;
        } else if (ht == HTCAPTION) {
            if (islandRight >= 0) {
                islands.push_back({x + 1, islandRight});
                islandRight = -1;
            }
            if (captionRun == 0) captionStart = x;
            if (++captionRun >= minCaption) break;
        } else {
            return false; // a real caption button code or something else: not this kind of title bar
        }
    }
    if (captionRun < minCaption || islands.empty() || islands.size() > 4) return false;
    for (const Island& i : islands) {
        int w = i.right - i.left;
        if (w < minIsland || w > maxIsland) return false;
    }

    // The title bar's height: how far down the empty title bar just left of the block goes.
    const int cx = captionStart;
    int bottom = -1;
    for (int yy = y; yy < frame.top + dpi::Scale(72, dpi); ++yy) {
        int ht = HitTest(target, cx, yy);
        if (ht == -1) return false;
        if (ht != HTCAPTION) break;
        bottom = yy + 1;
    }
    if (bottom - frame.top < dpi::Scale(20, dpi)) return false;
    const Island& leftmost = islands.back();
    outMin = RECT{leftmost.left, frame.top, leftmost.right, bottom};
    return true;
}

// The minimize button according to the window itself (WM_GETTITLEBARINFOEX), or false if it
// has none or doesn't answer.
bool TitleBarInfoMinimize(HWND target, RECT& out) {
    TITLEBARINFOEX tbi{};
    tbi.cbSize = sizeof(tbi);
    DWORD_PTR result = 0;
    if (!SendMessageTimeoutW(target, WM_GETTITLEBARINFOEX, 0, reinterpret_cast<LPARAM>(&tbi), SMTO_ABORTIFHUNG, 100,
                             &result)) {
        return false;
    }
    if (tbi.rgstate[2] & (STATE_SYSTEM_INVISIBLE | STATE_SYSTEM_OFFSCREEN | STATE_SYSTEM_UNAVAILABLE)) return false;
    const RECT& r = tbi.rgrect[2];
    if (r.right <= r.left || r.bottom <= r.top) return false;
    out = r;
    return true;
}

RECT VisibleFrame(HWND target) {
    RECT frame{};
    if (FAILED(DwmGetWindowAttribute(target, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof(frame)))) {
        GetWindowRect(target, &frame);
    }
    return frame;
}


ULONGLONG RevalidateMs(HWND target) {
    return kRevalidateMs + (reinterpret_cast<ULONG_PTR>(target) >> 4) % kRevalidateJitterMs;
}

RECT GeometricMinimize(HWND target, const RECT& frame, UINT dpiValue) {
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


} // namespace

namespace locator_detail {

// What a lookup is asked about, and what it found.
struct Query {
    HWND target = nullptr;
    RECT frame{};
    UINT dpi = 0;
    bool zoomed = false;
    // An earlier lookup of this window got stuck in UI Automation (new Teams' can block for
    // minutes): find the buttons without it this time.
    bool skipUia = false;
};
struct Result {
    Query query;
    bool responsive = false;
    bool found = false;
    RECT minRect{};
    LONG shift = 0;
    LONG width = 0; // pin cell narrowed to fit between an app's controls (0: as wide as minimize)
    LONG height = 0; // pin cell made taller to line up with an app's drawn buttons (0: as minimize)
    double tookMs = 0;
    std::wstring detail; // what the lookup decided and why (only while tracing)
    // The window moved or resized while it was being looked up: the answer (live screen
    // coordinates) can't be related to the frame, so it is thrown away and asked again.
    bool moved = false;
};

// UI Automation plus hit-testing; one per thread that does lookups.
struct Finder {
    IUIAutomation* uia_ = nullptr;
    IUIAutomationCacheRequest* cacheRequest_ = nullptr;
    IUIAutomationTreeWalker* walker_ = nullptr;
    // UI threads that didn't answer recently: thread id -> don't ask before.
    std::unordered_map<DWORD, ULONGLONG> busyThreadUntil;

    ~Finder() {
        if (walker_) walker_->Release();
        if (cacheRequest_) cacheRequest_->Release();
        if (uia_) uia_->Release();
    }

    bool Init() {
        HRESULT hr = CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER, __uuidof(IUIAutomation),
                                      reinterpret_cast<void**>(&uia_));
        if (FAILED(hr) || !uia_) return false;

        IUIAutomation2* uia2 = nullptr;
        if (SUCCEEDED(uia_->QueryInterface(__uuidof(IUIAutomation2), reinterpret_cast<void**>(&uia2))) && uia2) {
            uia2->put_ConnectionTimeout(kUiaConnectionTimeoutMs);
            uia2->put_TransactionTimeout(kUiaTransactionTimeoutMs);
            uia2->Release();
        }

        // Fetch everything we look at in the same cross-process round trip as the element itself.
        if (SUCCEEDED(uia_->CreateCacheRequest(&cacheRequest_)) && cacheRequest_) {
            cacheRequest_->AddProperty(UIA_BoundingRectanglePropertyId);
            cacheRequest_->AddProperty(UIA_ControlTypePropertyId);
            cacheRequest_->AddProperty(UIA_NamePropertyId);
            cacheRequest_->AddProperty(UIA_AutomationIdPropertyId);
        }
        uia_->get_ControlViewWalker(&walker_);
        return cacheRequest_ && walker_;
    }

    // Whether target's UI thread answers at once. A busy or hung app would otherwise stall the
    // lookup inside UI Automation or hit-testing until it recovers. A thread that doesn't
    // answer is not asked again for a while, so one busy app with many windows costs one wait.
    bool Responsive(HWND target) {
        ULONGLONG now = GetTickCount64();
        DWORD thread = GetWindowThreadProcessId(target, nullptr);
        auto busy = busyThreadUntil.find(thread);
        if (busy != busyThreadUntil.end()) {
            if (now < busy->second) return false;
            busyThreadUntil.erase(busy);
        }
        DWORD_PTR result = 0;
        if (!IsHungAppWindow(target) &&
            SendMessageTimeoutW(target, WM_NULL, 0, 0, SMTO_ABORTIFHUNG | SMTO_ERRORONEXIT, kResponsiveTimeoutMs, &result)) {
            return true;
        }
        busyThreadUntil[thread] = GetTickCount64() + kBusyBackoffMs;
        return false;
    }

    void Run(Result& r) {
        const Query& q = r.query;
        LARGE_INTEGER t0, t1, f;
        QueryPerformanceCounter(&t0);
        r.responsive = Responsive(q.target);
        if (r.responsive) {
            // The frame as it is now, not when the lookup was queued: UI Automation and
            // hit-testing answer in live screen coordinates.
            RECT before = VisibleFrame(q.target);
            if (before.right > before.left && before.bottom > before.top) r.query.frame = before;
            bool reportsButtons = false, captionHost = false;
            std::vector<RECT> controls;
            std::wstring* detail = trace::Enabled() ? &r.detail : nullptr;
            r.found = FindButton(q.target, q.frame, q.dpi, r.minRect, reportsButtons, captionHost, controls, detail,
                                 q.skipUia);
            // Nothing found: the pin goes where standard caption buttons would put it, but on
            // a title bar the app draws itself that spot can still be one of its own buttons.
            RECT cellMin = r.found ? r.minRect : GeometricMinimize(q.target, q.frame, q.dpi);
            Slide s = PlaceOffAppControls(q.target, q.dpi, cellMin, !r.found, reportsButtons, captionHost, controls, detail);
            r.shift = s.shift;
            r.width = s.width;
            r.height = s.height;
            RECT after = VisibleFrame(q.target);
            r.moved = !EqualRect(&before, &after);
        }
        QueryPerformanceCounter(&t1);
        QueryPerformanceFrequency(&f);
        r.tookMs = (t1.QuadPart - t0.QuadPart) * 1000.0 / f.QuadPart;
    }

    // controls (optional): bounds of the app's own interactive elements seen in the strip.
    bool FindMinimizeViaUia(HWND target, const RECT& frame, UINT dpi, RECT& outMin, std::vector<RECT>* controls,
                            std::wstring* trace = nullptr);
    // UIA, checked (and if needed corrected) by hit-testing; false if neither finds the buttons.
    // reportsButtons: the window answers WM_NCHITTEST with caption-button codes, so its
    // hit-testing can also tell empty title bar (HTCAPTION) from its own controls (HTCLIENT).
    // captionHost: found through CaptionHostChild; only UIA's controls can say where the
    // app's own title-bar buttons are.
    // controls: the app's own title-bar controls according to UIA (empty when UIA's bounds
    // for this window can't be trusted).
    bool FindButton(HWND target, const RECT& frame, UINT dpi, RECT& outMin, bool& reportsButtons, bool& captionHost,
                    std::vector<RECT>& controls, std::wstring* trace = nullptr, bool skipUia = false);
    // Where the pin goes next to the minimize button FindButton found, kept off the app's own
    // title-bar controls (see ShiftOffAppControls).
    // estimated: minRect is GeometricMinimize's guess (standard caption height), not found.
    Slide PlaceOffAppControls(HWND target, UINT dpi, const RECT& minRect, bool estimated, bool reportsButtons,
                              bool captionHost, std::vector<RECT>& controls, std::wstring* trace = nullptr);
};

Slide Finder::PlaceOffAppControls(HWND target, UINT dpi, const RECT& minRect, bool estimated, bool reportsButtons,
                                  bool captionHost, std::vector<RECT>& controls, std::wstring* trace) {
    RECT cell{2 * minRect.left - minRect.right, minRect.top, minRect.left, minRect.bottom};
    if (reportsButtons) return ShiftOffAppControls(target, cell, dpi, controls, true);
    // The window doesn't report its caption buttons through hit-testing. If it calls the
    // default cell empty title bar (HTCAPTION), it is a standard frame or one that tells its
    // controls apart: leave the pin there. If the cell is the app's own drawing (HTCLIENT:
    // new Outlook, or new Teams with its buttons in a child window), look at what it draws.
    if (!CanHitTest(target)) {
        // DPI-virtualized: neither hit-testing nor the window's own pixels line up with the
        // screen. Only a caption-button host child can be kept off UIA's controls.
        return captionHost ? ShiftOffAppControls(target, cell, dpi, controls, false) : Slide{};
    }
    if (!captionHost) {
        int ht = HitTest(target, (cell.left + cell.right) / 2, (cell.top + cell.bottom) / 2);
        if (ht != HTCLIENT) return {};
    }
    const int xMin = cell.left - dpi::Scale(46 * kMaxShiftCells, dpi);
    // An estimate is only as tall as a standard caption; drawn title bars are usually taller
    // (Teams: 48 px), with their items centred lower down.
    int scanBottom = cell.bottom;
    if (estimated) scanBottom = std::max<int>(scanBottom, cell.top + dpi::Scale(kEstimatedScanHeight, dpi));
    int inkTop = INT_MAX, inkBottom = INT_MIN;
    DrawnTitleBarContent(target, cell, dpi, xMin, scanBottom, controls, inkTop, inkBottom, trace);
    Slide slide = ShiftOffAppControls(target, cell, dpi, controls, false);
    // An estimated cell is a standard caption's height, anchored at the top: on a taller drawn
    // title bar the pin then sits above the app's own buttons. Make it tall enough to be
    // centred on the row they're drawn in.
    if (estimated && inkTop <= inkBottom) {
        int centre = (inkTop + inkBottom) / 2;
        int height = std::min<int>(2 * (centre - cell.top), dpi::Scale(72, dpi));
        if (height > cell.bottom - cell.top) {
            slide.height = height;
            if (trace) {
                wchar_t line[96];
                swprintf_s(line, L"drawn items centred at y %d: pin cell %d tall\n", centre, height);
                *trace += line;
            }
        }
    }
    return slide;
}

bool Finder::FindMinimizeViaUia(HWND target, const RECT& frame, UINT dpi, RECT& outMin,
                                       std::vector<RECT>* controls, std::wstring* trace) {
    auto* uia = uia_;
    auto* cr = cacheRequest_;
    auto* walker = walker_;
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

bool Finder::FindButton(HWND target, const RECT& frame, UINT dpi, RECT& outMin, bool& reportsButtons,
                               bool& captionHost, std::vector<RECT>& controls, std::wstring* trace, bool skipUia) {
    reportsButtons = false;
    captionHost = false;
    controls.clear();
    RECT uiaRect{};
    if (skipUia && trace) *trace += L"skipping UI Automation (an earlier lookup got stuck in it)\n";
    bool uiaOk = !skipUia && FindMinimizeViaUia(target, frame, dpi, uiaRect, &controls, trace);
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
        // A window whose reported DPI is stale (see dpi::GetDpiForWindowSafe) gets caption
        // buttons from UIA measured at that stale DPI; the window's own title-bar info has the
        // ones actually drawn. Only then, and only when the two differ in size, use the latter.
        RECT tb{};
        if (GetDpiForWindow(target) != dpi && TitleBarInfoButton(target, uiaRect, tb) &&
            (std::abs((tb.right - tb.left) - (uiaRect.right - uiaRect.left)) > 2 ||
             std::abs((tb.bottom - tb.top) - (uiaRect.bottom - uiaRect.top)) > 2)) {
            if (trace) *trace += L"title-bar info overrides uia (stale window DPI)\n";
            outMin = tb;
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
        bool hitMin = HitTestButton(target, frame, dpi, HTMINBUTTON, hit);
        if (hitMin || HitTestButton(target, frame, dpi, HTCLOSE, hit)) {
            if (trace) *trace += L"hit-test only\n";
            controls.clear();
            reportsButtons = true;
            outMin = hit;
            // A standard frame (ChatGPT Classic) answers hit-tests from DefWindowProc's
            // classic metrics: buttons narrower than, and offset from, the ones DWM draws.
            // Its title-bar info has the drawn ones; use that minimize when it overlaps and
            // is clearly wider.
            RECT tb{};
            if (hitMin && TitleBarInfoMinimize(target, tb) && tb.left < hit.right && tb.right > hit.left &&
                (hit.right - hit.left) * 10 < (tb.right - tb.left) * 9 && tb.right <= frame.right &&
                tb.top < frame.top + dpi::Scale(14, dpi)) {
                if (trace) *trace += L"title-bar info overrides hit-test (classic metrics)\n";
                outMin = tb;
            }
            return true;
        }
    }
    // Neither: caption buttons in a child window of their own (Teams). UIA's controls (the
    // walk above still saw the app's own buttons, such as Teams' avatar) keep the pin off them.
    if (CaptionHostChild(target, frame, dpi, outMin)) {
        if (trace) *trace += L"caption buttons in a child window\n";
        captionHost = true;
        return true;
    }
    // Or drawn as page content that only hit-testing tells from empty title bar (Obsidian).
    if (hitTestable && ClientButtonBlock(target, frame, dpi, outMin)) {
        if (trace) *trace += L"caption buttons are client-area content (hit-test block)\n";
        controls.clear();
        reportsButtons = true;
        return true;
    }
    controls.clear();
    return false;
}


// The background lookup thread. Shared with the thread itself, which keeps it alive if the
// locator abandons it (stuck) or is destroyed while a lookup is running.
struct Worker {
    std::mutex mutex;
    std::condition_variable wake;
    std::deque<Query> queue;
    bool retired = false;
    std::atomic<ULONGLONG> busySince{0};
    std::atomic<HWND> current{nullptr};
    HWND notifyWnd = nullptr;
    UINT notifyMsg = 0;
};

void WorkerMain(std::shared_ptr<Worker> w) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    {
        Finder finder;
        finder.Init();
        for (;;) {
            Query q;
            {
                std::unique_lock<std::mutex> lock(w->mutex);
                w->wake.wait(lock, [&] { return w->retired || !w->queue.empty(); });
                if (w->retired) break;
                q = w->queue.front();
                w->queue.pop_front();
            }
            auto* r = new Result;
            r->query = q;
            w->current = q.target;
            w->busySince = GetTickCount64();
            if (IsWindow(q.target)) finder.Run(*r);
            w->busySince = 0;
            w->current = nullptr;
            // An abandoned worker's late answer is still a valid answer for that window.
            if (!PostMessageW(w->notifyWnd, w->notifyMsg, 0, reinterpret_cast<LPARAM>(r))) delete r;
            std::lock_guard<std::mutex> lock(w->mutex);
            if (w->retired) break;
        }
    }
    CoUninitialize();
}

} // namespace locator_detail

using namespace locator_detail;

ButtonLocator::ButtonLocator() = default;

ButtonLocator::~ButtonLocator() {
    if (m_worker) {
        std::lock_guard<std::mutex> lock(m_worker->mutex);
        m_worker->retired = true;
        m_worker->wake.notify_all();
    }
}

bool ButtonLocator::Init() {
    m_finder = std::make_unique<Finder>();
    return m_finder->Init();
}

bool ButtonLocator::InitAsync(HWND notifyWnd, UINT msg) {
    m_notifyWnd = notifyWnd;
    m_notifyMsg = msg;
    StartWorker();
    return true;
}

void ButtonLocator::StartWorker() {
    m_worker = std::make_shared<Worker>();
    m_worker->notifyWnd = m_notifyWnd;
    m_worker->notifyMsg = m_notifyMsg;
    std::thread(WorkerMain, m_worker).detach();
}

void ButtonLocator::CheckWorker() {
    if (!m_worker) return;
    ULONGLONG since = m_worker->busySince;
    ULONGLONG now = GetTickCount64();
    if (since == 0 || now - since < kStuckMs) return;

    HWND stuck = m_worker->current;
    WP_TRACE(L"locate %p: lookup stuck for %llu ms, starting a new lookup thread", stuck, now - since);
    std::deque<Query> queued;
    {
        std::lock_guard<std::mutex> lock(m_worker->mutex);
        m_worker->retired = true;
        queued.swap(m_worker->queue);
        m_worker->wake.notify_all();
    }
    if (stuck) {
        int times = ++m_stuckCount[stuck];
        ULONGLONG avoid = kStuckAvoidFirstMs << std::min(times - 1, 4);
        m_avoidUntil[stuck] = now + std::min(avoid, kStuckAvoidMs);
        m_pending.erase(stuck);
    }
    StartWorker();
    std::lock_guard<std::mutex> lock(m_worker->mutex);
    for (const Query& q : queued) m_worker->queue.push_back(q);
    m_worker->wake.notify_all();
}

void ButtonLocator::Forget(HWND target) {
    m_cache.erase(target);
    m_pending.erase(target);
    m_avoidUntil.erase(target);
    m_stuckCount.erase(target);
}

void ButtonLocator::ForgetAll() {
    m_cache.clear();
    m_pending.clear();
    if (m_finder) m_finder->busyThreadUntil.clear();
}

void ButtonLocator::Store(HWND target, const RECT& frame, UINT dpiValue, bool zoomed, bool found, bool responsive,
                          const RECT& foundMin, LONG shift, LONG width, LONG height, ULONGLONG now) {
    LONG frameW = frame.right - frame.left, frameH = frame.bottom - frame.top;
    auto it = m_cache.find(target);
    if (!responsive && it != m_cache.end() && !it->second.provisional) {
        // The app was busy: keep the last known layout and look again soon.
        it->second.retryAt = now + kBusyBackoffMs;
        return;
    }

    if (!found && it != m_cache.end() && !it->second.provisional && it->second.fromUia) {
        Cached& prev = it->second;
        bool sameLayout = prev.dpi == dpiValue && prev.zoomed == zoomed && prev.frameW == frameW && prev.frameH == frameH;
        if (sameLayout && prev.misses < kMaxMisses) {
            ++prev.misses;
            prev.retryAt = now + kMissRetryMs;
            return;
        }
    }

    // A new window or a layout change starts the settle re-checks over; otherwise this is
    // the next settle step (or a plain revalidation once they are done).
    int settleStep = 0;
    if (it != m_cache.end() && !it->second.provisional) {
        const Cached& prev = it->second;
        bool changed = prev.dpi != dpiValue || prev.zoomed != zoomed || prev.frameW != frameW || prev.frameH != frameH;
        settleStep = changed ? 0 : std::min(prev.settleStep + 1, kSettleSteps);
    }

    RECT minRect = found ? foundMin : GeometricMinimize(target, frame, dpiValue);
    // The pin is a real button cell: same size as minimize, immediately to its left with
    // no gap, exactly like the native caption buttons sit against each other.
    LONG cellW = width > 0 ? width : minRect.right - minRect.left;
    Cached c;
    c.fromRightR = frame.right - minRect.left + shift;
    c.fromRightL = c.fromRightR + cellW;
    c.fromTopT = minRect.top - frame.top;
    c.fromTopB = height > 0 ? c.fromTopT + height : minRect.bottom - frame.top;
    c.frameW = frameW;
    c.frameH = frameH;
    c.dpi = dpiValue;
    c.zoomed = zoomed;
    c.fromUia = found;
    c.queriedAt = now;
    c.settleStep = settleStep;
    // A window seen while its app was busy got an estimate: look again once it answers.
    if (!responsive) c.retryAt = now + kBusyBackoffMs;
    m_cache.insert_or_assign(target, c);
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
        query = c.provisional || layoutChanged || (resized && age >= kResizeRequeryMs) || settling ||
                age >= (c.fromUia ? RevalidateMs(target) : kRetryFallbackMs);
        if (now < c.retryAt) query = false;
    }
    auto avoid = m_avoidUntil.find(target);
    if (avoid != m_avoidUntil.end()) {
        if (now < avoid->second) query = false;
        else m_avoidUntil.erase(avoid);
    }

    if (query && m_worker) {
        // Ask the background thread (once at a time per window); until it answers, use the last
        // known layout, or for a window seen for the first time, an estimate.
        if (!m_pending.count(target)) {
            m_pending[target] = now;
            std::lock_guard<std::mutex> lock(m_worker->mutex);
            Query q{target, frame, dpiValue, zoomed};
            q.skipUia = m_stuckCount.count(target) != 0;
            m_worker->queue.push_back(q);
            m_worker->wake.notify_one();
        }
        if (it == m_cache.end()) {
            Store(target, frame, dpiValue, zoomed, false, true, RECT{}, 0, 0, 0, now);
            it = m_cache.find(target);
            it->second.provisional = true;
        } else if (it->second.dpi != dpiValue || it->second.zoomed != zoomed) {
            // The cached offsets were measured for another DPI or state: estimate meanwhile.
            Store(target, frame, dpiValue, zoomed, false, true, RECT{}, 0, 0, 0, now);
            it = m_cache.find(target);
            it->second.provisional = true;
        }
    } else if (query && m_finder) {
        Result r;
        r.query = Query{target, frame, dpiValue, zoomed};
        m_finder->Run(r);
        Store(target, frame, dpiValue, zoomed, r.found, r.responsive, r.minRect, r.shift, r.width, r.height, now);
        it = m_cache.find(target);
    }
    if (it == m_cache.end()) return pos;

    const Cached& c = it->second;
    pos.rect.left = frame.right - c.fromRightL;
    pos.rect.right = frame.right - c.fromRightR;
    pos.rect.top = frame.top + c.fromTopT;
    pos.rect.bottom = frame.top + c.fromTopB;
    pos.valid = pos.rect.right > pos.rect.left && pos.rect.bottom > pos.rect.top;
    return pos;
}

HWND ButtonLocator::OnResult(LPARAM lParam) {
    std::unique_ptr<Result> r(reinterpret_cast<Result*>(lParam));
    if (!r) return nullptr;
    const Query& q = r->query;
    auto pending = m_pending.find(q.target);
    if (pending == m_pending.end()) return nullptr; // forgotten meanwhile (closed, display change)
    m_pending.erase(pending);
    if (!IsWindow(q.target)) return nullptr;

    WP_TRACE(L"locate %p: %s frame [%ld,%ld %ldx%ld] dpi %u zoomed %d min [%ld,%ld %ldx%ld] shift %ld width %ld took %.1f ms",
             q.target, r->moved ? L"window moved meanwhile, discarded" : r->found ? L"found" : (r->responsive ? L"not found, estimated" : L"app busy"),
             q.frame.left,
             q.frame.top, q.frame.right - q.frame.left, q.frame.bottom - q.frame.top, q.dpi, q.zoomed ? 1 : 0,
             r->minRect.left, r->minRect.top, r->minRect.right - r->minRect.left, r->minRect.bottom - r->minRect.top,
             r->shift, r->width, r->tookMs);
    if (!r->detail.empty() && !r->moved) {
        // The decisions, without the UIA walk's element-by-element lines.
        std::wstring lines;
        size_t start = 0;
        while (start < r->detail.size()) {
            size_t end = r->detail.find(L'\n', start);
            if (end == std::wstring::npos) end = r->detail.size();
            std::wstring line = r->detail.substr(start, end - start);
            size_t first = line.find_first_not_of(L' ');
            if (first != std::wstring::npos && !iswdigit(line[first])) lines += L"\n    " + line;
            start = end + 1;
        }
        if (!lines.empty()) WP_TRACE(L"locate %p details:%s", q.target, lines.c_str());
    }
    // Found without UI Automation after it got stuck: keep going without it. Found nothing
    // that way: give UI Automation another chance next time.
    if (q.skipUia && r->responsive && !r->found) m_stuckCount.erase(q.target);

    if (r->moved) {
        // Measured against a frame that changed under it: look again shortly instead.
        auto c = m_cache.find(q.target);
        if (c != m_cache.end()) {
            c->second.queriedAt = 0;
            c->second.retryAt = GetTickCount64() + kResizeRequeryMs;
        }
        return q.target;
    }

    // The answer describes the window as it was when asked. If it has been resized, moved to
    // another DPI or maximized since, store it anyway (closer than an estimate) but look again.
    Store(q.target, q.frame, q.dpi, q.zoomed, r->found, r->responsive, r->minRect, r->shift, r->width, r->height, GetTickCount64());
    RECT now = VisibleFrame(q.target);
    bool stale = (now.right - now.left) != (q.frame.right - q.frame.left) ||
                 (now.bottom - now.top) != (q.frame.bottom - q.frame.top) ||
                 dpi::GetDpiForWindowSafe(q.target) != q.dpi || (IsZoomed(q.target) != FALSE) != q.zoomed;
    // Nothing found while the window was moving: the walk looked in the wrong place.
    if (!r->found && (now.left != q.frame.left || now.top != q.frame.top)) stale = true;
    if (stale) m_cache[q.target].queriedAt = 0;
    return q.target;
}

std::wstring ButtonLocator::Describe(HWND target) {
    RECT frame = VisibleFrame(target);
    UINT dpiValue = dpi::GetDpiForWindowSafe(target);
    std::wstring out;
    wchar_t head[256];
    swprintf_s(head, L"frame [%ld,%ld %ldx%ld] dpi %u zoomed %d\n", frame.left, frame.top,
               frame.right - frame.left, frame.bottom - frame.top, dpiValue, IsZoomed(target) ? 1 : 0);
    out += head;
    if (!m_finder) {
        out += L"describe needs ButtonLocator::Init\n";
        return out;
    }
    RECT minRect{};
    bool reportsButtons = false, captionHost = false;
    std::vector<RECT> controls;
    bool ok = m_finder->FindButton(target, frame, dpiValue, minRect, reportsButtons, captionHost, controls, &out);
    if (reportsButtons) out += L"window reports caption buttons via hit-test\n";
    Slide slide;
    slide = m_finder->PlaceOffAppControls(target, dpiValue, ok ? minRect : GeometricMinimize(target, frame, dpiValue),
                                          !ok, reportsButtons, captionHost, controls, &out);
    for (const RECT& c : controls) {
        wchar_t line[128];
        swprintf_s(line, L"app control [%ld,%ld %ldx%ld]\n", c.left, c.top, c.right - c.left, c.bottom - c.top);
        out += line;
    }
    swprintf_s(head, L"locate %s min [%ld,%ld %ldx%ld]\n", ok ? L"ok" : L"failed", minRect.left, minRect.top,
               minRect.right - minRect.left, minRect.bottom - minRect.top);
    out += head;
    swprintf_s(head, L"slide %d width %d height %d\n", slide.shift, slide.width, slide.height);
    out += head;
    Forget(target);
    PinPosition p = Locate(target);
    swprintf_s(head, L"pin [%ld,%ld %ldx%ld]\n", p.rect.left, p.rect.top, p.rect.right - p.rect.left,
               p.rect.bottom - p.rect.top);
    out += head;
    return out;
}
