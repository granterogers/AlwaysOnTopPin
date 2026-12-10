// Stress-test helpers for WinPin, compiled at run time with Add-Type (Windows PowerShell 5.1).
// Like tests/ui/Harness.cs this only observes WinPin from the outside.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;

public static class S {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom;
        public int W { get { return Right - Left; } } public int H { get { return Bottom - Top; } }
        public override string ToString() { return string.Format("[{0},{1} {2}x{3}]", Left, Top, Right - Left, Bottom - Top); } }
    [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
    [StructLayout(LayoutKind.Sequential)]
    public struct TITLEBARINFOEX {
        public int cbSize; public RECT rcTitleBar;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 6)] public int[] rgstate;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 6)] public RECT[] rgrect;
    }
    public delegate bool EnumWindowsProc(IntPtr h, IntPtr l);
    [DllImport("user32.dll")] static extern bool EnumWindows(EnumWindowsProc cb, IntPtr l);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr h);
    [DllImport("user32.dll")] public static extern bool IsZoomed(IntPtr h);
    [DllImport("user32.dll")] public static extern bool IsWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool IsHungAppWindow(IntPtr h);
    [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetClassName(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("user32.dll", EntryPoint = "GetWindowLongPtrW")] static extern IntPtr GetWindowLongPtr(IntPtr h, int idx);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint f);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
    [DllImport("user32.dll")] public static extern bool ShowWindowAsync(IntPtr h, int cmd);
    [DllImport("user32.dll")] static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] static extern void mouse_event(uint f, int dx, int dy, uint data, UIntPtr extra);
    [DllImport("user32.dll")] static extern IntPtr SendMessageTimeout(IntPtr h, uint msg, IntPtr w, IntPtr l, uint flags, uint timeout, out IntPtr result);
    [DllImport("user32.dll")] static extern IntPtr SendMessageTimeout(IntPtr h, uint msg, IntPtr w, ref TITLEBARINFOEX l, uint flags, uint timeout, out IntPtr result);
    [DllImport("user32.dll")] static extern uint GetGuiResources(IntPtr proc, uint flags);
    [DllImport("kernel32.dll")] static extern IntPtr OpenProcess(uint access, bool inherit, int pid);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr h);
    [DllImport("advapi32.dll")] static extern bool OpenProcessToken(IntPtr p, uint access, out IntPtr tok);
    [DllImport("advapi32.dll")] static extern bool GetTokenInformation(IntPtr t, int cls, IntPtr info, int len, out int ret);
    [DllImport("advapi32.dll")] static extern IntPtr GetSidSubAuthority(IntPtr sid, uint n);
    [DllImport("advapi32.dll")] static extern IntPtr GetSidSubAuthorityCount(IntPtr sid);
    [DllImport("user32.dll")] static extern int GetSystemMetrics(int i);
    [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] static extern bool BringWindowToTop(IntPtr h);
    [DllImport("user32.dll")] static extern bool AttachThreadInput(uint a, uint b, bool attach);
    [DllImport("user32.dll")] static extern void keybd_event(byte vk, byte scan, uint f, UIntPtr extra);
    [DllImport("kernel32.dll")] static extern uint GetCurrentThreadId();
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    struct NOTIFYICONDATA {
        public int cbSize; public IntPtr hWnd; public uint uID; public uint uFlags; public uint uCallbackMessage; public IntPtr hIcon;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string szTip;
        public uint dwState, dwStateMask;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 256)] public string szInfo;
        public uint uVersion;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 64)] public string szInfoTitle;
        public uint dwInfoFlags; public Guid guidItem; public IntPtr hBalloonIcon;
    }
    [DllImport("shell32.dll", CharSet = CharSet.Unicode)] static extern bool Shell_NotifyIconW(uint msg, ref NOTIFYICONDATA d);
    [DllImport("dwmapi.dll")] static extern int DwmGetWindowAttribute(IntPtr h, int attr, out RECT r, int size);
    [DllImport("dwmapi.dll")] static extern int DwmGetWindowAttribute(IntPtr h, int attr, out int v, int size);

    public const string Overlay = "WinPinOverlayWnd", Border = "WinPinBorderWnd";

    public static string ClassOf(IntPtr h) { var sb = new StringBuilder(256); GetClassName(h, sb, 256); return sb.ToString(); }
    public static string TitleOf(IntPtr h) { var sb = new StringBuilder(512); GetWindowText(h, sb, 512); return sb.ToString(); }
    public static int PidOf(IntPtr h) { uint p; GetWindowThreadProcessId(h, out p); return (int)p; }
    public static long Style(IntPtr h) { return GetWindowLongPtr(h, -16).ToInt64(); }
    public static long ExStyle(IntPtr h) { return GetWindowLongPtr(h, -20).ToInt64(); }
    public static bool IsTopmost(IntPtr h) { return (ExStyle(h) & 0x8) != 0; }
    public static bool Cloaked(IntPtr h) { int v; return DwmGetWindowAttribute(h, 14, out v, 4) == 0 && v != 0; }
    public static RECT Rect(IntPtr h) { RECT r; GetWindowRect(h, out r); return r; }
    public static RECT Frame(IntPtr h) {
        RECT r; if (DwmGetWindowAttribute(h, 9, out r, Marshal.SizeOf(typeof(RECT))) != 0) GetWindowRect(h, out r); return r;
    }

    // All top-level windows, top of the z-order first.
    public static List<IntPtr> ZOrder() {
        var list = new List<IntPtr>(); EnumWindows((h, l) => { list.Add(h); return true; }, IntPtr.Zero); return list;
    }
    // Is the point covered by another visible window stacked above h (WinPin's own pins and
    // borders aside)? Such a window, e.g. a pinned one, hides h's pin from the user too.
    public static bool CoveredByOther(IntPtr h, int x, int y) {
        foreach (var w in ZOrder()) {
            if (w == h) return false;
            if (!IsWindowVisible(w) || Cloaked(w)) continue;
            string cls = ClassOf(w);
            if (cls == "WinPinOverlayWnd" || cls == "WinPinBorderWnd") continue;
            // The window rect, not the visible frame: the invisible resize borders take clicks
            // too, so a pin within ~7 px of a window above its own is covered for the mouse.
            RECT f = Rect(w);
            if (x >= f.Left && x < f.Right && y >= f.Top && y < f.Bottom) return true;
        }
        return false;
    }
    public static List<IntPtr> Visible(string cls) {
        var r = new List<IntPtr>();
        foreach (var h in ZOrder()) if (IsWindowVisible(h) && ClassOf(h) == cls) { var rc = Rect(h); if (rc.W > 1 && rc.H > 1) r.Add(h); }
        return r;
    }
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern IntPtr FindWindowEx(IntPtr parent, IntPtr after, string cls, string title);
    [DllImport("user32.dll")] static extern uint GetDpiForWindow(IntPtr h);
    public static uint WindowDpi(IntPtr h) { return GetDpiForWindow(h); }
    // WinPin's hidden main window: top-level from v2.1, message-only before.
    public static IntPtr MainWindow(int pid) {
        foreach (var h in ZOrder()) if (PidOf(h) == pid && ClassOf(h) == "WinPinMainWnd") return h;
        IntPtr m = IntPtr.Zero;
        while ((m = FindWindowEx(new IntPtr(-3), m, "WinPinMainWnd", null)) != IntPtr.Zero) if (PidOf(m) == pid) return m;
        return IntPtr.Zero;
    }
    // Does the taskbar currently hold WinPin's tray icon (hWnd = its main window, uID = 1)?
    // NIM_MODIFY with no flags changes nothing and only succeeds for an existing icon.
    public static bool TrayIconExists(int pid) {
        var d = new NOTIFYICONDATA(); d.cbSize = Marshal.SizeOf(typeof(NOTIFYICONDATA));
        d.hWnd = MainWindow(pid); d.uID = 1; d.uFlags = 0;
        if (d.hWnd == IntPtr.Zero) return false;
        return Shell_NotifyIconW(1, ref d);
    }
    // Foreground activation from a background process, without the harness's settle delay.
    public static void ActivateFast(IntPtr h) {
        if (IsIconic(h)) ShowWindow(h, 9);
        // Already in front: no ALT tap, which would put the window itself into keyboard-menu
        // mode, and its next mouse click would only end that mode.
        if (GetForegroundWindow() == h) return;
        keybd_event(0x12, 0, 0, UIntPtr.Zero); keybd_event(0x12, 0, 2, UIntPtr.Zero);
        uint pid; uint fg = GetWindowThreadProcessId(GetForegroundWindow(), out pid);
        uint me = GetCurrentThreadId();
        AttachThreadInput(me, fg, true); BringWindowToTop(h); SetForegroundWindow(h); AttachThreadInput(me, fg, false);
    }
    static bool OnScreen(RECT r) {
        int x = GetSystemMetrics(76), y = GetSystemMetrics(77), w = GetSystemMetrics(78), hh = GetSystemMetrics(79);
        return r.Left >= x && r.Top >= y && r.Right <= x + w && r.Bottom <= y + hh;
    }
    public static int CountVisible(string cls) { return Visible(cls).Count; }
    // Windows whose title starts with prefix (the stress windows), visible ones only.
    public static List<IntPtr> Titled(string prefix) {
        var r = new List<IntPtr>();
        foreach (var h in ZOrder()) if (IsWindowVisible(h) && TitleOf(h).StartsWith(prefix, StringComparison.Ordinal)) r.Add(h);
        return r;
    }

    // ---------------------------------------------------------------- process resources
    // "privMB wsMB handles gdi user threads cpuMs" for pid, or null if it has exited.
    public static long[] Resources(int pid) {
        Process p; try { p = Process.GetProcessById(pid); p.Refresh(); } catch { return null; }
        try {
            long gdi = 0, user = 0;
            IntPtr hp = OpenProcess(0x1000, false, pid);
            if (hp != IntPtr.Zero) { gdi = GetGuiResources(hp, 0); user = GetGuiResources(hp, 1); CloseHandle(hp); }
            return new long[] { p.PrivateMemorySize64 / 1024, p.WorkingSet64 / 1024, p.HandleCount, gdi, user, p.Threads.Count,
                (long)p.TotalProcessorTime.TotalMilliseconds };
        } catch { return null; } finally { p.Dispose(); }
    }
    // Mandatory integrity level RID of a process (0x2000 medium, 0x3000 high), or <0 on error.
    public static int Integrity(int pid) {
        IntPtr hp = OpenProcess(0x1000, false, pid); if (hp == IntPtr.Zero) return -1;
        IntPtr tok; if (!OpenProcessToken(hp, 0x8, out tok)) { CloseHandle(hp); return -2; }
        int len; GetTokenInformation(tok, 25, IntPtr.Zero, 0, out len);
        IntPtr buf = Marshal.AllocHGlobal(Math.Max(len, 64)); int il = -3;
        if (GetTokenInformation(tok, 25, buf, len, out len)) {
            IntPtr sid = Marshal.ReadIntPtr(buf);
            int n = Marshal.ReadByte(GetSidSubAuthorityCount(sid));
            il = Marshal.ReadInt32(GetSidSubAuthority(sid, (uint)(n - 1)));
        }
        Marshal.FreeHGlobal(buf); CloseHandle(tok); CloseHandle(hp); return il;
    }
    // Round trip of WM_NULL to WinPin's main window: how long its UI thread takes to answer.
    // -1 = no window found, 10000 = no answer within 10 s.
    public static int PingMs(int pid) {
        IntPtr target = MainWindow(pid);
        if (target == IntPtr.Zero) return -1;
        var sw = Stopwatch.StartNew(); IntPtr res;
        if (SendMessageTimeout(target, 0, IntPtr.Zero, IntPtr.Zero, 0, 10000, out res) == IntPtr.Zero) return 10000;
        return (int)sw.ElapsedMilliseconds;
    }

    // ---------------------------------------------------------------- expected pin position
    // Where the pin must be: flush left of the leftmost visible native caption button, same top
    // and height (verified against UI Automation in the UI matrix: identical rects).
    public static bool Expected(IntPtr h, out RECT pin) {
        pin = new RECT();
        var ti = new TITLEBARINFOEX(); ti.cbSize = Marshal.SizeOf(typeof(TITLEBARINFOEX));
        ti.rgstate = new int[6]; ti.rgrect = new RECT[6];
        IntPtr res;
        if (SendMessageTimeout(h, 0x033F, IntPtr.Zero, ref ti, 2, 500, out res) == IntPtr.Zero) return false;
        RECT left = new RECT(); bool any = false;
        foreach (int i in new[] { 2, 3, 4, 5 }) {
            if ((ti.rgstate[i] & 0x8000) != 0) continue;            // STATE_SYSTEM_INVISIBLE
            var r = ti.rgrect[i]; if (r.W <= 0 || r.H <= 0) continue;
            if (!any || r.Left < left.Left) { left = r; any = true; }
        }
        if (!any) return false;
        pin.Right = left.Left; pin.Left = left.Left - left.W; pin.Top = left.Top; pin.Bottom = left.Bottom;
        return true;
    }
    static bool Near(RECT a, RECT b, int tol) {
        return Math.Abs(a.Left - b.Left) <= tol && Math.Abs(a.Top - b.Top) <= tol && Math.Abs(a.Right - b.Right) <= tol && Math.Abs(a.Bottom - b.Bottom) <= tol;
    }
    static bool InStrip(RECT o, RECT frame) {
        int dx = frame.Right - o.Right, dy = o.Top - frame.Top;
        return dx >= -4 && dx <= 420 && dy >= -4 && dy <= 48;
    }

    // Placement audit of every visible, non-minimized window whose title starts with prefix.
    // A window passes when a pin overlay sits exactly (±1 px) where Expected() says; each
    // overlay can satisfy one window only. Also counts orphans: pins near no visible window.
    public class AuditResult {
        public int Windows, Ok, Missing, Skipped, Orphans, Pinned, Borders, Overlays;
        public List<string> Problems = new List<string>();
        public override string ToString() {
            return string.Format("windows={0} ok={1} wrong/missing={2} skipped={3} overlays={4} orphans={5} pinned={6} borders={7}",
                Windows, Ok, Missing, Skipped, Overlays, Orphans, Pinned, Borders);
        }
    }
    public static AuditResult Audit(string prefix) {
        var a = new AuditResult();
        var overlays = Visible(Overlay); a.Overlays = overlays.Count; a.Borders = CountVisible(Border);
        var orects = new List<RECT>(); foreach (var o in overlays) orects.Add(Rect(o));
        var used = new bool[orects.Count];
        foreach (var h in Titled(prefix)) {
            if (IsIconic(h) || Cloaked(h) || (Style(h) & 0x00C00000L) != 0x00C00000L) continue;
            if (IsTopmost(h)) a.Pinned++;
            a.Windows++;
            if (IsHungAppWindow(h)) { a.Skipped++; continue; }
            RECT want; if (!Expected(h, out want) || !OnScreen(want)) { a.Skipped++; continue; }
            int hit = -1;
            for (int i = 0; i < orects.Count; i++) if (!used[i] && Near(orects[i], want, 1)) { hit = i; break; }
            if (hit >= 0) { used[hit] = true; a.Ok++; continue; }
            a.Missing++;
            if (a.Problems.Count < 12) {
                var f = Frame(h); string near = "none";
                foreach (var o in orects) if (InStrip(o, f)) { near = o.ToString(); break; }
                a.Problems.Add(string.Format("'{0}' frame={1} zoomed={2} want={3} nearest={4}", TitleOf(h), f, IsZoomed(h), want, near));
            }
        }
        // Orphans: a visible pin that belongs to no visible, non-minimized captioned window.
        var frames = new List<RECT>();
        foreach (var h in ZOrder()) {
            if (!IsWindowVisible(h) || IsIconic(h) || Cloaked(h)) continue;
            if ((Style(h) & 0x00C00000L) != 0x00C00000L) continue;
            string c = ClassOf(h); if (c == Overlay || c == Border) continue;
            frames.Add(Frame(h));
        }
        foreach (var o in orects) {
            bool owned = false; foreach (var f in frames) if (InStrip(o, f)) { owned = true; break; }
            if (!owned) { a.Orphans++; if (a.Problems.Count < 16) a.Problems.Add("orphan pin at " + o); }
        }
        return a;
    }

    // Z-order audit: a pin that is actually visible (nothing above it covers its centre) must be
    // sitting on its own window, not floating over another one. Counts violations.
    public static string ZAudit(string prefix, out int violations) {
        violations = 0; var sb = new StringBuilder();
        var z = ZOrder(); var info = new List<KeyValuePair<IntPtr, RECT>>();
        foreach (var h in z) {
            if (!IsWindowVisible(h) || IsIconic(h) || Cloaked(h)) continue;
            string c = ClassOf(h); if (c == Border) continue;
            var r = c == Overlay ? Rect(h) : Frame(h); if (r.W <= 1 || r.H <= 1) continue;
            info.Add(new KeyValuePair<IntPtr, RECT>(h, r));
        }
        int checkedPins = 0;
        for (int i = 0; i < info.Count; i++) {
            if (ClassOf(info[i].Key) != Overlay) continue;
            var o = info[i].Value; int cx = (o.Left + o.Right) / 2, cy = (o.Top + o.Bottom) / 2;
            bool covered = false;
            for (int j = 0; j < i && !covered; j++) {
                if (ClassOf(info[j].Key) == Overlay) continue;
                var r = info[j].Value; covered = cx >= r.Left && cx < r.Right && cy >= r.Top && cy < r.Bottom;
            }
            if (covered) continue;
            IntPtr below = IntPtr.Zero;
            for (int j = i + 1; j < info.Count; j++) {
                if (ClassOf(info[j].Key) == Overlay) continue;
                var r = info[j].Value; if (cx >= r.Left && cx < r.Right && cy >= r.Top && cy < r.Bottom) { below = info[j].Key; break; }
            }
            checkedPins++;
            bool ok;
            if (below == IntPtr.Zero) ok = false;
            else if (TitleOf(below).StartsWith(prefix, StringComparison.Ordinal)) { RECT want; ok = !Expected(below, out want) || Near(want, o, 1); }
            else ok = InStrip(o, Frame(below));
            if (!ok) { violations++; if (violations <= 8) sb.AppendFormat("pin {0} over '{1}' ({2}); ", o, below == IntPtr.Zero ? "desktop" : TitleOf(below), below == IntPtr.Zero ? "" : ClassOf(below)); }
        }
        return string.Format("visiblePins={0} violations={1} {2}", checkedPins, violations, sb);
    }

    // The overlay currently at the expected place for h (Zero if none).
    public static IntPtr PinOf(IntPtr h) {
        RECT want; if (!Expected(h, out want)) return IntPtr.Zero;
        foreach (var o in Visible(Overlay)) if (Near(Rect(o), want, 1)) return o;
        return IntPtr.Zero;
    }

    // ---------------------------------------------------------------- input
    public static void Move(int x, int y) { SetCursorPos(x, y); mouse_event(0x0001, 0, 0, 0, UIntPtr.Zero); }
    public static void Down() { mouse_event(0x0002, 0, 0, 0, UIntPtr.Zero); }
    public static void Up() { mouse_event(0x0004, 0, 0, 0, UIntPtr.Zero); }
    // n clicks at (x,y), gapMs between them, no other delays.
    public static void Clicks(int x, int y, int n, int gapMs) {
        Move(x, y); Thread.Sleep(40);
        for (int i = 0; i < n; i++) { Down(); Thread.Sleep(8); Up(); if (gapMs > 0) Thread.Sleep(gapMs); }
    }

    // Drags window h by its title bar (dx, dy) over 'steps' mouse moves of stepMs each. After
    // every move it measures how far the pin is from where it should be relative to the window
    // (the window's right edge to the pin's right edge, compared with before the drag).
    // Returns "steps=.. maxLagPx=.. avgLagPx=.. lost=..".
    public static string Drag(IntPtr h, int dx, int dy, int steps, int stepMs) {
        IntPtr pin = PinOf(h); if (pin == IntPtr.Zero) return "no pin before drag";
        RECT f0 = Rect(h), p0 = Rect(pin);
        int offX = f0.Right - p0.Right, offY = p0.Top - f0.Top;
        RECT fr = Frame(h);
        int sx = fr.Left + 40, sy = fr.Top + (p0.Bottom - p0.Top) / 2 + (p0.Top - fr.Top);
        Move(sx, sy); Thread.Sleep(150); Down(); Thread.Sleep(150);
        int maxLag = 0; long sum = 0; int n = 0, lost = 0;
        for (int i = 1; i <= steps; i++) {
            Move(sx + dx * i / steps, sy + dy * i / steps); Thread.Sleep(stepMs);
            if (!IsWindowVisible(pin)) { lost++; continue; }
            RECT f = Rect(h), p = Rect(pin);
            int lag = Math.Abs((f.Right - p.Right) - offX) + Math.Abs((p.Top - f.Top) - offY);
            if (lag > maxLag) maxLag = lag; sum += lag; n++;
        }
        Up(); Thread.Sleep(400);
        return string.Format("steps={0} maxLagPx={1} avgLagPx={2:F1} pinHiddenSamples={3}", steps, maxLag, n > 0 ? (double)sum / n : 0, lost);
    }
}
