// Screen recorder and smooth input for record-demo.ps1 (compiled at run time by Windows
// PowerShell 5.1 Add-Type, next to tests/ui/Harness.cs). The cursor is not in the captured
// frames (BitBlt never includes it); its position and button state are logged per frame and
// drawn in afterwards.
using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;

public static class Rec {
    [StructLayout(LayoutKind.Sequential)] struct POINT { public int X, Y; }
    [DllImport("user32.dll")] static extern bool GetCursorPos(out POINT p);
    [DllImport("user32.dll")] static extern short GetAsyncKeyState(int vk);
    [DllImport("user32.dll")] static extern IntPtr GetDC(IntPtr h);
    [DllImport("user32.dll")] static extern int ReleaseDC(IntPtr h, IntPtr dc);
    [DllImport("gdi32.dll")] static extern bool BitBlt(IntPtr dst, int x, int y, int w, int h, IntPtr src, int sx, int sy, uint rop);
    [DllImport("user32.dll")] static extern IntPtr SetThreadDpiAwarenessContext(IntPtr ctx);

    static Thread grabber;
    static Thread[] encoders;
    static volatile bool running;
    static BlockingCollection<KeyValuePair<string, Bitmap>> queue;
    static StringBuilder log;

    // Captures the region every intervalMs into dir\f00000.png, logging t,cursor,button per frame.
    public static void Start(int x, int y, int w, int h, int intervalMs, string dir) {
        Directory.CreateDirectory(dir);
        queue = new BlockingCollection<KeyValuePair<string, Bitmap>>(64);
        log = new StringBuilder("frame,ms,cx,cy,down\n");
        running = true;
        encoders = new Thread[3];
        for (int i = 0; i < encoders.Length; i++) {
            encoders[i] = new Thread(() => {
                foreach (var item in queue.GetConsumingEnumerable()) { item.Value.Save(item.Key, ImageFormat.Png); item.Value.Dispose(); }
            });
            encoders[i].Start();
        }
        grabber = new Thread(() => {
            // New threads start DPI-unaware: cursor positions would come back scaled.
            SetThreadDpiAwarenessContext(new IntPtr(-4));
            var sw = Stopwatch.StartNew(); int n = 0; long next = 0;
            while (running) {
                long now = sw.ElapsedMilliseconds;
                if (now < next) { Thread.Sleep((int)Math.Min(5, next - now)); continue; }
                next = now + intervalMs;
                var bmp = Grab(x, y, w, h);
                POINT p; GetCursorPos(out p);
                bool down = (GetAsyncKeyState(0x01) & 0x8000) != 0;
                string file = Path.Combine(dir, string.Format("f{0:D5}.png", n));
                lock (log) log.AppendFormat("{0},{1},{2},{3},{4}\n", n, now, p.X - x, p.Y - y, down ? 1 : 0);
                queue.Add(new KeyValuePair<string, Bitmap>(file, bmp));
                n++;
            }
        });
        grabber.Start();
    }

    public static void Stop(string csv) {
        running = false; grabber.Join(); queue.CompleteAdding();
        foreach (var t in encoders) t.Join();
        File.WriteAllText(csv, log.ToString());
    }

    public static Bitmap Grab(int x, int y, int w, int h) {
        var bmp = new Bitmap(w, h, PixelFormat.Format32bppRgb);
        using (var g = Graphics.FromImage(bmp)) {
            IntPtr dst = g.GetHdc(); IntPtr src = GetDC(IntPtr.Zero);
            BitBlt(dst, 0, 0, w, h, src, x, y, 0x00CC0020 | 0x40000000); // SRCCOPY | CAPTUREBLT (layered windows)
            ReleaseDC(IntPtr.Zero, src); g.ReleaseHdc(dst);
        }
        return bmp;
    }
    public static void Still(int x, int y, int w, int h, string path) { using (var b = Grab(x, y, w, h)) b.Save(path, ImageFormat.Png); }

    // ---------- input that looks like a person ----------
    [DllImport("user32.dll")] static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] static extern void mouse_event(uint f, int dx, int dy, uint data, UIntPtr extra);

    static double Ease(double t) { return t < 0.5 ? 4 * t * t * t : 1 - Math.Pow(-2 * t + 2, 3) / 2; }

    public static void Glide(int x2, int y2, int ms) {
        POINT p; GetCursorPos(out p);
        int x1 = p.X, y1 = p.Y;
        var sw = Stopwatch.StartNew();
        while (true) {
            double t = Math.Min(1.0, sw.ElapsedMilliseconds / (double)ms), e = Ease(t);
            SetCursorPos((int)Math.Round(x1 + (x2 - x1) * e), (int)Math.Round(y1 + (y2 - y1) * e));
            mouse_event(0x0001, 0, 0, 0, UIntPtr.Zero);
            if (t >= 1) break;
            Thread.Sleep(8);
        }
        SetCursorPos(x2, y2);
    }
    public static void Down() { mouse_event(0x0002, 0, 0, 0, UIntPtr.Zero); }
    public static void Up() { mouse_event(0x0004, 0, 0, 0, UIntPtr.Zero); }
    public static void Click() { Down(); Thread.Sleep(90); Up(); }
    public static void RightClick() { mouse_event(0x0008, 0, 0, 0, UIntPtr.Zero); Thread.Sleep(60); mouse_event(0x0010, 0, 0, 0, UIntPtr.Zero); }
    public static void Wheel(int notches, int msEach) {
        for (int i = 0; i < Math.Abs(notches); i++) {
            mouse_event(0x0800, 0, 0, unchecked((uint)(notches < 0 ? 120 : -120)), UIntPtr.Zero);
            Thread.Sleep(msEach);
        }
    }
    public static void Drag(int dx, int dy, int ms) {
        POINT p; GetCursorPos(out p);
        Down(); Thread.Sleep(120);
        Glide(p.X + dx, p.Y + dy, ms);
        Thread.Sleep(80); Up();
    }

    // ---------- the pin glyphs WinPin draws (Segoe Fluent Icons / MDL2), for README artwork ----------
    public static void Glyph(char ch, string font, int size, Color color, string path) {
        using (var bmp = new Bitmap(size, size, PixelFormat.Format32bppArgb))
        using (var g = Graphics.FromImage(bmp))
        using (var f = new Font(font, size * 0.62f, GraphicsUnit.Pixel))
        using (var b = new SolidBrush(color)) {
            g.Clear(Color.Transparent);
            g.TextRenderingHint = System.Drawing.Text.TextRenderingHint.AntiAliasGridFit;
            var fmt = new StringFormat { Alignment = StringAlignment.Center, LineAlignment = StringAlignment.Center };
            g.DrawString(ch.ToString(), f, b, new RectangleF(0, 0, size, size), fmt);
            bmp.Save(path, ImageFormat.Png);
        }
    }
}
