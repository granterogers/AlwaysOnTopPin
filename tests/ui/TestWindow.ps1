# Opens one throwaway test window of a given kind and runs its message loop until closed.
# Windows PowerShell 5.1:  powershell.exe -NoProfile -File TestWindow.ps1 -Kind light -Title "..."
param(
    [ValidateSet('light', 'dark', 'dialog', 'toolwindow', 'nomax', 'wpf', 'blocker', 'unaware', 'maximized', 'webhost', 'webuia', 'webdrawn')]
    [string]$Kind = 'light',
    [string]$Title = 'WinPin test window'
)

if ($Kind -eq 'wpf') {
    Add-Type -AssemblyName PresentationFramework
    $w = New-Object System.Windows.Window
    $w.Title = $Title; $w.Width = 700; $w.Height = 420
    $w.WindowStartupLocation = 'Manual'; $w.Left = 40; $w.Top = 40
    $tb = New-Object System.Windows.Controls.TextBlock
    $tb.Text = 'WPF test window'; $tb.Margin = '24'; $tb.FontSize = 16
    $w.Content = $tb
    [void]$w.ShowDialog()
    return
}

Add-Type @'
using System; using System.Runtime.InteropServices;
public static class TW {
    [DllImport("dwmapi.dll")] public static extern int DwmSetWindowAttribute(IntPtr h, int a, ref int v, int s);
    [DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr c);
}
'@

# Per-monitor aware by default (like most modern apps); 'unaware' keeps the bitmap-stretched
# legacy behaviour that WinPin has to special-case.
if ($Kind -ne 'unaware') { [void][TW]::SetThreadDpiAwarenessContext([IntPtr](-4)) }
else { [void][TW]::SetThreadDpiAwarenessContext([IntPtr](-1)) }

Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing

if ($Kind -like 'web*') {
    # A title bar drawn entirely by the app, like new Teams and new Outlook (WebView2): the
    # client area covers the caption, the window answers HTCLIENT everywhere, and the app's own
    # title-bar items (bell, "...", profile picture) are only pixels, invisible to UI Automation.
    #   webhost: caption buttons in a child window flush top-right (new Teams).
    #   webuia:  caption buttons are child buttons UIA reports as Minimize/Maximize/Close.
    #   webdrawn: caption buttons drawn too, nothing to find them by (WinPin has to estimate).
    Add-Type -ReferencedAssemblies System.Windows.Forms, System.Drawing @'
using System; using System.Drawing; using System.Drawing.Drawing2D; using System.Windows.Forms;
using System.Runtime.InteropServices;
public class WebTitleForm : Form {
    [StructLayout(LayoutKind.Sequential)] struct RECT { public int L, T, R, B; }
    [DllImport("user32.dll")] static extern uint GetDpiForWindow(IntPtr h);
    [DllImport("user32.dll")] static extern bool IsZoomed(IntPtr h);
    [DllImport("user32.dll")] static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int cx, int cy, uint f);
    static readonly Color Bar = Color.FromArgb(24, 26, 38), Ink = Color.FromArgb(225, 225, 230);
    readonly bool host, drawn;
    Control capHost; Button bMin, bMax, bClose;
    public WebTitleForm(string kind) {
        host = kind == "webhost"; drawn = kind == "webdrawn";
        DoubleBuffered = true;
        BackColor = Color.FromArgb(40, 40, 48);
        if (host) {
            var p = new Panel(); p.BackColor = Bar;
            p.Paint += (s, e) => PaintGlyphs(e.Graphics, 0, CellW);
            capHost = p; Controls.Add(p);
        } else if (!drawn) {
            bMin = Btn("Minimize", 0); bMax = Btn("Maximize", 1); bClose = Btn("Close", 2);
        }
        Resize += (s, e) => { DoLayout(); Invalidate(); };
    }
    Button Btn(string name, int i) {
        var b = new Button(); b.AccessibleName = name; b.Text = ""; b.FlatStyle = FlatStyle.Flat;
        b.FlatAppearance.BorderSize = 0; b.BackColor = Bar; b.TabStop = false;
        b.Paint += (s, e) => PaintGlyph(e.Graphics, i, 0, CellW);
        Controls.Add(b); return b;
    }
    int S(int v) { return IsHandleCreated ? (int)(v * GetDpiForWindow(Handle) / 96) : v; }
    int TitleH { get { return S(48); } }
    int CellW { get { return host ? S(50) : S(46); } }
    void DoLayout() {
        int W = ClientSize.Width;
        if (host) { capHost.SetBounds(W - 3 * CellW, 0, 3 * CellW, TitleH); capHost.Invalidate(); }
        else if (!drawn) {
            bMin.SetBounds(W - 3 * CellW, 0, CellW, TitleH); bMax.SetBounds(W - 2 * CellW, 0, CellW, TitleH);
            bClose.SetBounds(W - CellW, 0, CellW, TitleH);
        }
    }
    void PaintGlyphs(Graphics g, int x0, int cw) { for (int i = 0; i < 3; i++) PaintGlyph(g, i, x0 + i * cw, cw); }
    void PaintGlyph(Graphics g, int i, int x0, int cw) {
        int cx = x0 + cw / 2, cy = TitleH / 2, r = S(5);
        using (var p = new Pen(Ink, 1)) {
            if (i == 0) g.DrawLine(p, cx - r, cy, cx + r, cy);
            else if (i == 1) g.DrawRectangle(p, cx - r, cy - r, 2 * r, 2 * r);
            else { g.DrawLine(p, cx - r, cy - r, cx + r, cy + r); g.DrawLine(p, cx - r, cy + r, cx + r, cy - r); }
        }
    }
    protected override void OnHandleCreated(EventArgs e) {
        base.OnHandleCreated(e);
        SetWindowPos(Handle, IntPtr.Zero, 0, 0, 0, 0, 0x0001 | 0x0002 | 0x0004 | 0x0020); // FRAMECHANGED
        DoLayout();
    }
    protected override void WndProc(ref Message m) {
        if (m.Msg == 0x0083 && m.WParam != IntPtr.Zero) { // WM_NCCALCSIZE: client area up to the top edge
            var before = (RECT)Marshal.PtrToStructure(m.LParam, typeof(RECT));
            base.WndProc(ref m);
            var after = (RECT)Marshal.PtrToStructure(m.LParam, typeof(RECT));
            after.T = IsZoomed(Handle) ? before.T + (after.L - before.L) : before.T;
            Marshal.StructureToPtr(after, m.LParam, false);
            m.Result = IntPtr.Zero;
            return;
        }
        base.WndProc(ref m);
    }
    protected override void OnPaint(PaintEventArgs e) {
        var g = e.Graphics; g.SmoothingMode = SmoothingMode.AntiAlias;
        int W = ClientSize.Width, th = TitleH, cy = th / 2;
        using (var b = new SolidBrush(Bar)) g.FillRectangle(b, 0, 0, W, th);
        if (drawn) PaintGlyphs(g, W - 3 * CellW, CellW);
        // From the caption buttons leftwards: profile picture, "...", bell, with gaps too
        // narrow for a pin between them.
        int d = S(32), ax = W - 3 * CellW - S(14) - d;
        using (var b = new SolidBrush(Color.FromArgb(196, 140, 110))) g.FillEllipse(b, ax, cy - d / 2, d, d);
        using (var b = new SolidBrush(Color.FromArgb(90, 60, 50))) g.FillEllipse(b, ax + d / 4, cy - d / 2 + S(4), d / 2, d / 2);
        using (var b = new SolidBrush(Color.FromArgb(70, 180, 70))) g.FillEllipse(b, ax + d - S(10), cy + d / 2 - S(10), S(11), S(11));
        int dw = S(15), dx = ax - S(20) - dw;
        using (var b = new SolidBrush(Ink)) for (int i = 0; i < 3; i++) g.FillRectangle(b, dx + i * S(6), cy - S(2), S(3), S(3));
        int bw = S(16), bx = dx - S(20) - bw;
        using (var p = new Pen(Ink, Math.Max(1, S(1)))) {
            g.DrawRectangle(p, bx + S(2), cy - S(8), bw - S(4), S(13));
            g.DrawLine(p, bx, cy + S(5), bx + bw, cy + S(5));
            g.DrawLine(p, bx + S(6), cy + S(8), bx + S(10), cy + S(8));
        }
        using (var f = new Font("Segoe UI", 10f)) using (var b = new SolidBrush(Ink))
            g.DrawString(Text, f, b, S(12), cy - S(9));
    }
}
'@
    $f = New-Object WebTitleForm $Kind
    $f.Text = $Title
    $f.StartPosition = 'Manual'
    $f.Location = New-Object System.Drawing.Point(40, 40)
    $f.Size = New-Object System.Drawing.Size(700, 420)
    [System.Windows.Forms.Application]::Run($f)
    return
}

$f = New-Object System.Windows.Forms.Form
$f.Text = $Title
$f.StartPosition = 'Manual'
$f.Location = New-Object System.Drawing.Point(40, 40)
$f.Size = New-Object System.Drawing.Size(700, 420)
$f.BackColor = [System.Drawing.Color]::FromArgb(250, 250, 250)

$label = New-Object System.Windows.Forms.Label
$label.Text = "$Kind test window"
$label.AutoSize = $true
$label.Location = New-Object System.Drawing.Point(20, 20)
$label.Font = New-Object System.Drawing.Font('Segoe UI', 12)
$f.Controls.Add($label)

switch ($Kind) {
    'dark' {
        $f.BackColor = [System.Drawing.Color]::FromArgb(32, 32, 32)
        $label.ForeColor = [System.Drawing.Color]::White
        $f.add_HandleCreated({
            $one = 1
            [void][TW]::DwmSetWindowAttribute($f.Handle, 20, [ref]$one, 4)   # DWMWA_USE_IMMERSIVE_DARK_MODE
        })
    }
    'dialog' {
        $f.FormBorderStyle = 'FixedDialog'; $f.MinimizeBox = $false; $f.MaximizeBox = $false
    }
    'toolwindow' { $f.FormBorderStyle = 'SizableToolWindow' }
    'nomax' { $f.MaximizeBox = $false }
    'maximized' { $f.WindowState = 'Maximized' }
    'blocker' { $f.BackColor = [System.Drawing.Color]::FromArgb(200, 220, 255) }
}

[System.Windows.Forms.Application]::Run($f)
