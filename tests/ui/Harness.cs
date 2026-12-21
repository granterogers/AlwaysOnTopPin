// UI-test helpers for WinPin, compiled at run time by run-matrix.ps1 (Windows PowerShell 5.1,
// Add-Type). Everything here measures from the outside: it never talks to WinPin directly.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using System.Windows.Automation;

public static class H {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom;
        public override string ToString() { return string.Format("[{0},{1} {2}x{3}]", Left, Top, Right - Left, Bottom - Top); } }
    [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }

    [StructLayout(LayoutKind.Sequential)]
    public struct TITLEBARINFOEX {
        public int cbSize; public RECT rcTitleBar;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 6)] public int[] rgstate;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 6)] public RECT[] rgrect;
    }

    public delegate bool EnumWindowsProc(IntPtr h, IntPtr l);
    [DllImport("user32.dll")] public static extern bool EnumWindows(EnumWindowsProc cb, IntPtr l);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr h);
    [DllImport("user32.dll")] public static extern bool IsZoomed(IntPtr h);
    [DllImport("user32.dll")] public static extern bool IsWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool BringWindowToTop(IntPtr h);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint f);
    [DllImport("user32.dll")] public static extern bool MoveWindow(IntPtr h, int x, int y, int w, int hh, bool repaint);
    [DllImport("user32.dll")] public static extern IntPtr GetWindow(IntPtr h, uint cmd);
    [DllImport("user32.dll", EntryPoint = "GetWindowLongPtrW")] public static extern IntPtr GetWindowLongPtr(IntPtr h, int idx);
    [DllImport("user32.dll", EntryPoint = "SetWindowLongPtrW")] public static extern IntPtr SetWindowLongPtr(IntPtr h, int idx, IntPtr v);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, uint data, UIntPtr extra);
    [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint f, UIntPtr extra);
    [DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr ctx);
    [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern IntPtr WindowFromPoint(POINT p);
    [DllImport("user32.dll")] public static extern IntPtr GetAncestor(IntPtr h, uint flags);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint msg, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern IntPtr SendMessageTimeout(IntPtr h, uint msg, IntPtr w, IntPtr l, uint flags, uint timeout, out IntPtr result);
    [DllImport("user32.dll")] public static extern IntPtr SendMessageTimeout(IntPtr h, uint msg, IntPtr w, ref TITLEBARINFOEX l, uint flags, uint timeout, out IntPtr result);
    [DllImport("user32.dll")] public static extern bool SystemParametersInfo(uint action, int param, IntPtr pv, uint ini);
    [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint a, uint b, bool attach);
    [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
    [DllImport("dwmapi.dll")] public static extern int DwmGetWindowAttribute(IntPtr h, int attr, out RECT r, int size);
    [DllImport("dwmapi.dll")] public static extern int DwmGetWindowAttribute(IntPtr h, int attr, out int v, int size);
    [DllImport("shcore.dll")] public static extern int GetDpiForMonitor(IntPtr mon, int type, out uint x, out uint y);
    [DllImport("user32.dll")] public static extern IntPtr MonitorFromPoint(POINT p, uint flags);

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    public struct DEVMODE {
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string dmDeviceName;
        public short dmSpecVersion, dmDriverVersion, dmSize, dmDriverExtra; public int dmFields;
        public int dmPositionX, dmPositionY, dmDisplayOrientation, dmDisplayFixedOutput;
        public short dmColor, dmDuplex, dmYResolution, dmTTOption, dmCollate;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string dmFormName;
        public short dmLogPixels; public int dmBitsPerPel, dmPelsWidth, dmPelsHeight, dmDisplayFlags, dmDisplayFrequency;
        public int dmICMMethod, dmICMIntent, dmMediaType, dmDitherType, dmReserved1, dmReserved2, dmPanningWidth, dmPanningHeight;
    }
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern bool EnumDisplaySettings(string dev, int mode, ref DEVMODE dm);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int ChangeDisplaySettings(ref DEVMODE dm, int flags);

    public static readonly IntPtr HWND_TOP = IntPtr.Zero;
    public static readonly IntPtr HWND_BOTTOM = new IntPtr(1);
    public static readonly IntPtr HWND_TOPMOST = new IntPtr(-1);
    public static readonly IntPtr HWND_NOTOPMOST = new IntPtr(-2);

    public static void PerMonitorAware() { SetThreadDpiAwarenessContext(new IntPtr(-4)); }

    // ---------- display ----------
    public static string ListModes() {
        var sb = new StringBuilder(); var dm = new DEVMODE(); dm.dmSize = (short)Marshal.SizeOf(typeof(DEVMODE));
        var seen = new HashSet<string>();
        for (int i = 0; EnumDisplaySettings(null, i, ref dm); i++) {
            string k = dm.dmPelsWidth + "x" + dm.dmPelsHeight; if (seen.Add(k)) sb.Append(k).Append(' ');
        }
        return sb.ToString();
    }
    public static int SetResolution(int w, int h) {
        var dm = new DEVMODE(); dm.dmSize = (short)Marshal.SizeOf(typeof(DEVMODE));
        EnumDisplaySettings(null, -1, ref dm);
        dm.dmPelsWidth = w; dm.dmPelsHeight = h; dm.dmFields = 0x80000 | 0x100000;
        return ChangeDisplaySettings(ref dm, 0);
    }
    // Undocumented SPI_SETLOGICALDPIOVERRIDE: relative step from the recommended scale (what the
    // Settings app uses; applies live without a sign-out).
    public static bool SetScaleStep(int step) { return SystemParametersInfo(0x009F, step, IntPtr.Zero, 1); }

    // ---------- themes ----------
    [DllImport("user32.dll", CharSet = CharSet.Unicode, EntryPoint = "SendMessageTimeoutW")]
    static extern IntPtr SendMessageTimeoutStr(IntPtr h, uint msg, IntPtr w, string l, uint flags, uint timeout, out IntPtr result);
    // WM_SETTINGCHANGE to every top-level window, e.g. "ImmersiveColorSet" after a theme change.
    public static void BroadcastSettingChange(string area) {
        IntPtr r; SendMessageTimeoutStr((IntPtr)0xFFFF, 0x001A, IntPtr.Zero, area, 0x0002, 5000, out r);
    }
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    struct HIGHCONTRAST { public int cbSize; public int dwFlags; public string lpszDefaultScheme; }
    [DllImport("user32.dll", CharSet = CharSet.Unicode, EntryPoint = "SystemParametersInfoW")]
    static extern bool SpiHighContrast(uint action, uint size, ref HIGHCONTRAST hc, uint ini);
    // SPI_SETHIGHCONTRAST with HCF_HIGHCONTRASTON, e.g. scheme "High Contrast Black".
    public static bool SetHighContrast(bool on, string scheme) {
        var hc = new HIGHCONTRAST(); hc.cbSize = Marshal.SizeOf(typeof(HIGHCONTRAST));
        hc.dwFlags = on ? 1 : 0; hc.lpszDefaultScheme = scheme;
        return SpiHighContrast(0x0043, (uint)hc.cbSize, ref hc, 3);
    }
    public static uint PrimaryDpi() {
        var p = new POINT(); var mon = MonitorFromPoint(p, 1); uint x, y; GetDpiForMonitor(mon, 0, out x, out y); return x;
    }

    // ---------- windows ----------
    public static string ClassOf(IntPtr h) { var sb = new StringBuilder(256); GetClassName(h, sb, 256); return sb.ToString(); }
    public static string TitleOf(IntPtr h) { var sb = new StringBuilder(512); GetWindowText(h, sb, 512); return sb.ToString(); }
    public static int PidOf(IntPtr h) { uint p; GetWindowThreadProcessId(h, out p); return (int)p; }
    public static long Style(IntPtr h) { return GetWindowLongPtr(h, -16).ToInt64(); }
    public static long ExStyle(IntPtr h) { return GetWindowLongPtr(h, -20).ToInt64(); }
    public static bool IsTopmost(IntPtr h) { return (ExStyle(h) & 0x8) != 0; }

    public static List<IntPtr> TopLevel(bool visibleOnly) {
        var list = new List<IntPtr>();
        EnumWindows((h, l) => { if (!visibleOnly || IsWindowVisible(h)) list.Add(h); return true; }, IntPtr.Zero);
        return list;
    }
    public static List<IntPtr> WindowsOfClass(string cls) {
        var r = new List<IntPtr>(); foreach (var h in TopLevel(true)) if (ClassOf(h) == cls) r.Add(h); return r;
    }

    // First visible captioned top-level window whose process name and/or title/class match.
    public static IntPtr Find(string procName, string titleRegex, string classRegex) {
        // PowerShell passes $null to a string parameter as "".
        if (procName == "") procName = null; if (titleRegex == "") titleRegex = null; if (classRegex == "") classRegex = null;
        foreach (var h in TopLevel(true)) {
            if ((Style(h) & 0x00C00000L) != 0x00C00000L) continue;
            if (procName != null) {
                try { if (!string.Equals(Process.GetProcessById(PidOf(h)).ProcessName, procName, StringComparison.OrdinalIgnoreCase)) continue; }
                catch { continue; }
            }
            if (titleRegex != null && !System.Text.RegularExpressions.Regex.IsMatch(TitleOf(h), titleRegex)) continue;
            if (classRegex != null && !System.Text.RegularExpressions.Regex.IsMatch(ClassOf(h), classRegex)) continue;
            RECT r; GetWindowRect(h, out r); if (r.Right - r.Left < 150 || r.Bottom - r.Top < 80) continue;
            return h;
        }
        return IntPtr.Zero;
    }
    public static IntPtr WaitFind(string procName, string titleRegex, string classRegex, int ms) {
        var sw = Stopwatch.StartNew();
        while (sw.ElapsedMilliseconds < ms) { var h = Find(procName, titleRegex, classRegex); if (h != IntPtr.Zero) return h; Thread.Sleep(250); }
        return IntPtr.Zero;
    }

    public static RECT Frame(IntPtr h) {
        RECT r; if (DwmGetWindowAttribute(h, 9, out r, Marshal.SizeOf(typeof(RECT))) != 0) GetWindowRect(h, out r); return r;
    }

    public static void Activate(IntPtr h) {
        if (IsIconic(h)) ShowWindow(h, 9);
        // The ALT tap unlocks SetForegroundWindow for a background process.
        keybd_event(0x12, 0, 0, UIntPtr.Zero); keybd_event(0x12, 0, 2, UIntPtr.Zero);
        uint fgThread = GetWindowThreadProcessId(GetForegroundWindow(), out _dummy);
        uint me = GetCurrentThreadId();
        AttachThreadInput(me, fgThread, true);
        BringWindowToTop(h); SetForegroundWindow(h);
        AttachThreadInput(me, fgThread, false);
        Thread.Sleep(300);
    }
    static uint _dummy;

    // Minimize every captioned top-level window that exists now (runner consoles, dialogs left
    // over from image provisioning) so they can't cover the windows under test.
    public static int ClearDesktop() {
        int n = 0;
        foreach (var h in TopLevel(true)) {
            if ((Style(h) & 0x00C00000L) != 0x00C00000L) continue;
            string c = ClassOf(h); if (c == "WinPinOverlayWnd" || c == "WinPinBorderWnd") continue;
            ShowWindow(h, 6); n++;
        }
        return n;
    }
    public static bool IsForeground(IntPtr h) { return GetForegroundWindow() == h; }

    public static void Place(IntPtr h, int x, int y, int w, int hh) {
        if (IsZoomed(h) || IsIconic(h)) { ShowWindow(h, 9); Thread.Sleep(400); }
        // Position the *visible* frame, compensating for the invisible resize border.
        RECT wr, fr; GetWindowRect(h, out wr); fr = Frame(h);
        int l = fr.Left - wr.Left, t = fr.Top - wr.Top, r = wr.Right - fr.Right, b = wr.Bottom - fr.Bottom;
        SetWindowPos(h, IntPtr.Zero, x - l, y - t, w + l + r, hh + t + b, 0x0004 | 0x0010);
    }

    // ---------- native caption buttons (ground truth) ----------
    public static string TitleBarInfo(IntPtr h) {
        var ti = new TITLEBARINFOEX(); ti.cbSize = Marshal.SizeOf(typeof(TITLEBARINFOEX));
        ti.rgstate = new int[6]; ti.rgrect = new RECT[6];
        IntPtr res;
        if (SendMessageTimeout(h, 0x033F, IntPtr.Zero, ref ti, 2, 1000, out res) == IntPtr.Zero) return "timeout";
        return string.Format("min={0}/{1:X} max={2}/{3:X} close={4}/{5:X}", ti.rgrect[2], ti.rgstate[2], ti.rgrect[3], ti.rgstate[3], ti.rgrect[5], ti.rgstate[5]);
    }
    public static string CaptionButtonBounds(IntPtr h) {
        RECT r; int hr = DwmGetWindowAttribute(h, 5, out r, Marshal.SizeOf(typeof(RECT)));
        return hr == 0 ? r.ToString() : ("hr=0x" + hr.ToString("X"));
    }

    // Probe WM_NCHITTEST along a row from the right frame edge leftwards; returns run-length list.
    public static string HitTestRow(IntPtr h, int y, int span) {
        RECT f = Frame(h); var sb = new StringBuilder(); int last = -999, runStart = 0;
        for (int x = f.Right - 1; x >= f.Right - span; x--) {
            IntPtr res; int code;
            IntPtr lp = new IntPtr(((y & 0xFFFF) << 16) | (x & 0xFFFF));
            if (SendMessageTimeout(h, 0x0084, IntPtr.Zero, lp, 2, 500, out res) == IntPtr.Zero) code = -1000; else code = res.ToInt32();
            if (code != last) { if (last != -999) sb.AppendFormat("{0}@{1}..{2} ", HtName(last), runStart, x + 1); last = code; runStart = x; }
        }
        sb.AppendFormat("{0}@{1}..{2}", HtName(last), runStart, f.Right - span);
        return sb.ToString();
    }
    public static string HitAt(IntPtr h, int x, int y) {
        IntPtr res; IntPtr lp = new IntPtr(((y & 0xFFFF) << 16) | (x & 0xFFFF));
        if (SendMessageTimeout(h, 0x0084, IntPtr.Zero, lp, 2, 500, out res) == IntPtr.Zero) return "TIMEOUT";
        return HtName(res.ToInt32());
    }
    static string HtName(int c) {
        switch (c) { case 2: return "CAPTION"; case 8: return "MIN"; case 9: return "MAX"; case 20: return "CLOSE"; case 1: return "CLIENT";
            case 12: return "TOP"; case 14: return "TOPRIGHT"; case 11: return "RIGHT"; case 0: return "NOWHERE"; case -1: return "TRANSPARENT"; case -1000: return "TIMEOUT"; default: return "HT" + c; }
    }

    // UIA: every Button (and anything with a caption-button-ish AutomationId) inside the top-right
    // strip of the window. Format: name|automationId|class|rect
    public static string UiaButtons(IntPtr h, int stripH, int stripW) {
        var sb = new StringBuilder();
        try {
            RECT f = Frame(h);
            var root = AutomationElement.FromHandle(h);
            var cond = new PropertyCondition(AutomationElement.ControlTypeProperty, ControlType.Button);
            var all = root.FindAll(TreeScope.Descendants, cond);
            foreach (AutomationElement e in all) {
                System.Windows.Rect r;
                try { r = e.Current.BoundingRectangle; } catch { continue; }
                if (r.IsEmpty) continue;
                if (r.Top > f.Top + stripH || r.Right < f.Right - stripW) continue;
                sb.AppendFormat("{0}|{1}|{2}|[{3},{4} {5}x{6}]; ", e.Current.Name, e.Current.AutomationId, e.Current.ClassName,
                    (int)r.Left, (int)r.Top, (int)r.Width, (int)r.Height);
            }
        } catch (Exception ex) { sb.Append("ERR " + ex.Message); }
        return sb.ToString();
    }
    // Rect of the button whose name or automation id says minimize, within the top-right strip.
    public static RECT UiaMinimize(IntPtr h) {
        RECT best = new RECT();
        try {
            RECT f = Frame(h);
            var root = AutomationElement.FromHandle(h);
            var all = root.FindAll(TreeScope.Descendants, new PropertyCondition(AutomationElement.ControlTypeProperty, ControlType.Button));
            foreach (AutomationElement e in all) {
                string n = (e.Current.Name ?? "") + "|" + (e.Current.AutomationId ?? "");
                if (n.IndexOf("inimi", StringComparison.OrdinalIgnoreCase) < 0) continue;
                var r = e.Current.BoundingRectangle; if (r.IsEmpty) continue;
                if (r.Top > f.Top + 80 || r.Right < f.Right - 400) continue;
                if (best.Right == 0 || r.Right > best.Right) { best.Left = (int)r.Left; best.Top = (int)r.Top; best.Right = (int)r.Right; best.Bottom = (int)r.Bottom; }
            }
        } catch { }
        return best;
    }

    // ---------- WinPin overlays ----------
    // The pin overlay whose rect is nearest the top-right of the given frame.
    public static RECT PinFor(IntPtr target) {
        RECT f = Frame(target); RECT best = new RECT(); long bestD = long.MaxValue;
        foreach (var o in WindowsOfClass("WinPinOverlayWnd")) {
            RECT r; GetWindowRect(o, out r);
            if (r.Right - r.Left <= 1) continue;
            long dx = f.Right - r.Right, dy = r.Top - f.Top;
            if (dx < -4 || dx > 400 || dy < -3 || dy > 40) continue;
            long d = dx * dx + dy * dy * 4;
            if (d < bestD) { bestD = d; best = r; }
        }
        return best;
    }
    public static IntPtr PinHwndFor(IntPtr target) {
        RECT want = PinFor(target);
        foreach (var o in WindowsOfClass("WinPinOverlayWnd")) { RECT r; GetWindowRect(o, out r);
            if (r.Left == want.Left && r.Top == want.Top && r.Right == want.Right) return o; }
        return IntPtr.Zero;
    }
    public static int OverlayCount(string cls) { return WindowsOfClass(cls).Count; }

    // Is the overlay drawn above window 'other' in z-order? (walks from the top)
    public static string ZOrderOf(IntPtr a, IntPtr b) {
        for (IntPtr h = GetWindow(GetForegroundWindow(), 0); h != IntPtr.Zero; h = GetWindow(h, 2)) {
            if (h == a) return "a-above-b"; if (h == b) return "b-above-a";
        }
        return "unknown";
    }

    // ---------- input ----------
    public static void MoveMouse(int x, int y) { SetCursorPos(x, y); mouse_event(0x0001, 0, 0, 0, UIntPtr.Zero); Thread.Sleep(30); SetCursorPos(x, y); }
    public static void Click(int x, int y) {
        MoveMouse(x, y); Thread.Sleep(120);
        mouse_event(0x0002, 0, 0, 0, UIntPtr.Zero); Thread.Sleep(60); mouse_event(0x0004, 0, 0, 0, UIntPtr.Zero);
    }
    public static void Key(byte vk) { keybd_event(vk, 0, 0, UIntPtr.Zero); Thread.Sleep(30); keybd_event(vk, 0, 2, UIntPtr.Zero); }

    // ---------- pixels ----------
    [DllImport("gdi32.dll")] static extern bool BitBlt(IntPtr dst, int x, int y, int w, int h, IntPtr src, int sx, int sy, uint rop);
    // SRCCOPY | CAPTUREBLT: CAPTUREBLT makes the copy include layered windows (WinPin's overlays).
    public static Bitmap Grab(int x, int y, int w, int h) {
        var bmp = new Bitmap(w, h, PixelFormat.Format32bppArgb);
        using (var g = Graphics.FromImage(bmp)) {
            IntPtr dst = g.GetHdc(); IntPtr src = GetDC(IntPtr.Zero);
            BitBlt(dst, 0, 0, w, h, src, x, y, 0x00CC0020 | 0x40000000);
            ReleaseDC(IntPtr.Zero, src); g.ReleaseHdc(dst);
        }
        // GDI leaves alpha at 0; make the image opaque.
        var data = bmp.LockBits(new Rectangle(0, 0, w, h), ImageLockMode.ReadWrite, PixelFormat.Format32bppArgb);
        var px = new int[w * h]; Marshal.Copy(data.Scan0, px, 0, px.Length);
        for (int i = 0; i < px.Length; i++) px[i] |= unchecked((int)0xFF000000);
        Marshal.Copy(px, 0, data.Scan0, px.Length); bmp.UnlockBits(data);
        return bmp;
    }
    public static string ListTopLevel() {
        var sb = new StringBuilder();
        foreach (var h in TopLevel(true)) { RECT r; GetWindowRect(h, out r);
            sb.AppendFormat("{0} | {1} | {2} | style=0x{3:X}\n", ClassOf(h), TitleOf(h), r, Style(h)); }
        return sb.ToString();
    }
    public static void Shot(int x, int y, int w, int h, string path, int zoom) {
        using (var src = Grab(x, y, w, h)) {
            if (zoom <= 1) { src.Save(path, ImageFormat.Png); return; }
            using (var big = new Bitmap(w * zoom, h * zoom)) {
                using (var g = Graphics.FromImage(big)) {
                    g.InterpolationMode = InterpolationMode.NearestNeighbor; g.PixelOffsetMode = PixelOffsetMode.Half;
                    g.DrawImage(src, new Rectangle(0, 0, w * zoom, h * zoom));
                }
                big.Save(path, ImageFormat.Png);
            }
        }
    }
    [DllImport("user32.dll")] static extern IntPtr GetDC(IntPtr h);
    [DllImport("user32.dll")] static extern int ReleaseDC(IntPtr h, IntPtr dc);
    [DllImport("gdi32.dll")] static extern uint GetPixel(IntPtr dc, int x, int y);
    // What WinPin itself sees when it samples the screen (GDI GetPixel on the screen DC).
    public static string GdiPixel(int x, int y) {
        IntPtr dc = GetDC(IntPtr.Zero); uint c = GetPixel(dc, x, y); ReleaseDC(IntPtr.Zero, dc);
        return string.Format("#{0:X2}{1:X2}{2:X2}", c & 0xFF, (c >> 8) & 0xFF, (c >> 16) & 0xFF);
    }
    public static string Pixel(int x, int y) { using (var b = Grab(x, y, 1, 1)) { var c = b.GetPixel(0, 0); return string.Format("#{0:X2}{1:X2}{2:X2}", c.R, c.G, c.B); } }

    // Bounding box of "ink" pixels inside rect r that differ from the rect's top-left pixel by
    // more than 'tol' luma; used to compare glyph sizes. Returns "WxH@x,y lumaMin" or "none".
    public static string InkBox(RECT r, int tol) {
        int w = r.Right - r.Left, h = r.Bottom - r.Top; if (w <= 2 || h <= 2) return "none";
        using (var b = Grab(r.Left, r.Top, w, h)) {
            var bg = b.GetPixel(1, 1); int bgL = (bg.R * 299 + bg.G * 587 + bg.B * 114) / 1000;
            int minX = int.MaxValue, minY = int.MaxValue, maxX = -1, maxY = -1, extreme = bgL, count = 0;
            for (int yy = 0; yy < h; yy++) for (int xx = 0; xx < w; xx++) {
                var c = b.GetPixel(xx, yy); int L = (c.R * 299 + c.G * 587 + c.B * 114) / 1000;
                bool ink = Math.Abs(L - bgL) > tol || (Math.Abs(c.R - bg.R) + Math.Abs(c.G - bg.G) + Math.Abs(c.B - bg.B)) > tol * 3;
                if (!ink) continue; count++;
                if (xx < minX) minX = xx; if (yy < minY) minY = yy; if (xx > maxX) maxX = xx; if (yy > maxY) maxY = yy;
                if (Math.Abs(L - bgL) > Math.Abs(extreme - bgL)) extreme = L;
            }
            if (maxX < 0) return "none";
            return string.Format("{0}x{1}@{2},{3} cx={4:F1} cy={5:F1} px={6} bg={7} inkL={8}", maxX - minX + 1, maxY - minY + 1, minX, minY,
                (minX + maxX) / 2.0 - (w - 1) / 2.0, (minY + maxY) / 2.0 - (h - 1) / 2.0, count, bgL, extreme);
        }
    }
}

// ---------- pin steadiness around clicks ----------
// Clicks inside a window and samples, every couple of milliseconds, whether its pin is still
// the window under the pin's centre: 'V' on top, 'B' buried (shown but something is over it),
// 'H' hidden. Also logs the WinEvents that fire for the window, its pin and the desktop, to
// see what an app does when it is clicked.
public static class ClickWatch {
    delegate void WinEventDelegate(IntPtr hook, uint ev, IntPtr hwnd, int idObject, int idChild, uint thread, uint time);
    [DllImport("user32.dll")] static extern IntPtr SetWinEventHook(uint min, uint max, IntPtr mod, WinEventDelegate proc, uint pid, uint tid, uint flags);
    [DllImport("user32.dll")] static extern bool UnhookWinEvent(IntPtr h);
    [StructLayout(LayoutKind.Sequential)] struct MSG { public IntPtr hwnd; public uint message; public IntPtr w, l; public uint time; public int x, y; }
    [DllImport("user32.dll")] static extern int GetMessage(out MSG m, IntPtr h, uint a, uint b);
    [DllImport("user32.dll")] static extern bool TranslateMessage(ref MSG m);
    [DllImport("user32.dll")] static extern IntPtr DispatchMessage(ref MSG m);
    [DllImport("user32.dll")] static extern bool PostThreadMessage(uint tid, uint msg, IntPtr w, IntPtr l);
    [DllImport("kernel32.dll")] static extern uint GetCurrentThreadId();
    [DllImport("user32.dll")] static extern IntPtr GetDesktopWindow();
    [DllImport("user32.dll")] static extern IntPtr GetAncestor(IntPtr h, uint f);
    static WinEventDelegate keep;

    public static int LongestGapMs;
    public static string Run(IntPtr target, IntPtr overlay, int clickX, int clickY, int clicks, int sampleMs) {
        var sw = System.Diagnostics.Stopwatch.StartNew();
        var events = new System.Collections.Generic.List<string>();
        IntPtr desktop = GetDesktopWindow();
        uint hookTid = 0;
        var ready = new ManualResetEvent(false);
        keep = (hook, ev, hwnd, idObject, idChild, thread, time) => {
            if (hwnd == IntPtr.Zero) return;
            string tag = null;
            if (hwnd == target) tag = "target";
            else if (hwnd == overlay) tag = "pin";
            else if (hwnd == desktop) tag = "desktop";
            else if (GetAncestor(hwnd, 2) == target) tag = "child:" + H.ClassOf(hwnd);
            else if (ev == 3) tag = "other:" + H.ClassOf(hwnd) + " '" + H.TitleOf(hwnd) + "'";
            if (tag == null || ev == 0x800B && tag.StartsWith("child")) return;
            lock (events) { if (events.Count < 400) events.Add(string.Format("{0,6} ev=0x{1:X4} {2} obj={3}", sw.ElapsedMilliseconds, ev, tag, idObject)); }
        };
        var t = new Thread(() => {
            hookTid = GetCurrentThreadId();
            IntPtr h = SetWinEventHook(1, 0x7FFFFFFF, IntPtr.Zero, keep, 0, 0, 0);
            ready.Set();
            MSG m;
            while (GetMessage(out m, IntPtr.Zero, 0, 0) > 0) { TranslateMessage(ref m); DispatchMessage(ref m); }
            UnhookWinEvent(h);
        });
        t.IsBackground = true; t.Start(); ready.WaitOne(3000);

        var sb = new StringBuilder();
        LongestGapMs = 0;
        for (int i = 0; i < clicks; i++) {
            H.RECT pr; H.GetWindowRect(overlay, out pr);
            var pc = new H.POINT(); pc.X = (pr.Left + pr.Right) / 2; pc.Y = (pr.Top + pr.Bottom) / 2;
            lock (events) events.Add(string.Format("{0,6} --- click {1} at {2},{3}", sw.ElapsedMilliseconds, i + 1, clickX, clickY));
            H.SetCursorPos(clickX, clickY); Thread.Sleep(30);
            long start = sw.ElapsedMilliseconds;
            H.mouse_event(0x0002, 0, 0, 0, UIntPtr.Zero); Thread.Sleep(60); H.mouse_event(0x0004, 0, 0, 0, UIntPtr.Zero);
            char last = ' '; long since = start, gapStart = -1; var runs = new StringBuilder();
            while (sw.ElapsedMilliseconds - start < sampleMs) {
                char s = !H.IsWindowVisible(overlay) ? 'H' : (H.WindowFromPoint(pc) == overlay ? 'V' : 'B');
                long now = sw.ElapsedMilliseconds;
                if (s != last) {
                    if (last != ' ') runs.AppendFormat("{0}{1} ", last, now - since);
                    if (s != 'V' && gapStart < 0) gapStart = now;
                    if (s == 'V' && gapStart >= 0) { LongestGapMs = Math.Max(LongestGapMs, (int)(now - gapStart)); gapStart = -1; }
                    last = s; since = now;
                }
                Thread.Sleep(2);
            }
            long end = sw.ElapsedMilliseconds;
            runs.AppendFormat("{0}{1}", last, end - since);
            if (gapStart >= 0) LongestGapMs = Math.Max(LongestGapMs, (int)(end - gapStart));
            sb.AppendFormat("click {0}: {1}\n", i + 1, runs);
            Thread.Sleep(300);
        }
        PostThreadMessage(hookTid, 0x0012, IntPtr.Zero, IntPtr.Zero);
        t.Join(2000);
        sb.AppendFormat("longest gap {0} ms\nevents:\n", LongestGapMs);
        lock (events) foreach (var e in events) sb.AppendLine(e);
        return sb.ToString();
    }
}
