# Opens many throwaway WinForms windows from one process, for the WinPin stress test.
# Windows PowerShell 5.1:
#   powershell.exe -NoProfile -File WindowFarm.ps1 -Mode grid                      50 windows in two offset grids, stays open
#   powershell.exe -NoProfile -File WindowFarm.ps1 -Mode churn -Seconds 180 -Rate 8 -Live 15
#   powershell.exe -NoProfile -File WindowFarm.ps1 -Mode hang -Seconds 30           one window whose UI thread stops answering
# Window titles start with "WPS " so the stress test can find them.
param(
    [ValidateSet('grid', 'churn', 'hang')] [string]$Mode = 'grid',
    [int]$Seconds = 60,
    [int]$Rate = 8,
    [int]$Live = 15,
    [int]$Seed = 1
)

Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type -ReferencedAssemblies System.Windows.Forms, System.Drawing -TypeDefinition @'
using System; using System.Collections.Generic; using System.Drawing; using System.Runtime.InteropServices;
using System.Threading; using System.Windows.Forms;
public static class Farm {
    [DllImport("dwmapi.dll")] static extern int DwmSetWindowAttribute(IntPtr h, int a, ref int v, int s);
    [DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr c);
    static readonly string[] KindNames = { "light", "dark", "nomax", "tool", "dialog" };
    static int openForms;

    // kind: 0 light sizable, 1 dark title bar, 2 no maximize box, 3 sizable tool window, 4 close-only dialog
    public static Form Make(int kind, string title, Rectangle r) {
        var f = new Form();
        f.Text = title + " " + KindNames[kind];
        f.StartPosition = FormStartPosition.Manual; f.Bounds = r;
        f.BackColor = kind == 1 ? Color.FromArgb(32, 32, 32) : Color.FromArgb(250, 250, 250);
        f.ShowInTaskbar = kind != 3;
        switch (kind) {
            case 1: f.HandleCreated += (s, e) => { int one = 1; DwmSetWindowAttribute(f.Handle, 20, ref one, 4); }; break;
            case 2: f.MaximizeBox = false; break;
            case 3: f.FormBorderStyle = FormBorderStyle.SizableToolWindow; break;
            case 4: f.FormBorderStyle = FormBorderStyle.FixedDialog; f.MinimizeBox = false; f.MaximizeBox = false; break;
        }
        openForms++;
        f.FormClosed += (s, e) => { if (--openForms == 0) Application.ExitThread(); };
        return f;
    }

    // Layer A: 6x5 cells of 320x200 from the top-left; layer B: 5x4 cells offset by half a cell.
    public static void Grid() {
        int n = 0;
        int[][] layers = { new[] { 0, 0, 6, 5 }, new[] { 160, 100, 5, 4 } };
        foreach (var L in layers)
            for (int row = 0; row < L[3]; row++)
                for (int col = 0; col < L[2]; col++) {
                    var f = Make(n % 5, string.Format("WPS g{0:D2}", n), new Rectangle(L[0] + col * 320, L[1] + row * 200, 320, 200));
                    f.Show(); n++;
                }
        Application.Run();
    }

    // Opens a window every 1000/rate ms at a random place and size and closes the oldest once
    // more than 'live' are open; after 'seconds' closes everything and exits.
    public static void Churn(int seconds, int rate, int live, int seed) {
        var rnd = new Random(seed); var open = new Queue<Form>(); int n = 0;
        var screen = Screen.PrimaryScreen.WorkingArea;
        var keepAlive = Make(0, "WPS churn-anchor", new Rectangle(screen.Right - 330, screen.Bottom - 210, 320, 200));
        keepAlive.Show();
        var t = new System.Windows.Forms.Timer(); t.Interval = Math.Max(10, 1000 / rate);
        var end = DateTime.UtcNow.AddSeconds(seconds);
        t.Tick += (s, e) => {
            if (DateTime.UtcNow > end) {
                t.Stop(); while (open.Count > 0) open.Dequeue().Close(); keepAlive.Close(); return;
            }
            int w = rnd.Next(320, 720), h = rnd.Next(200, 460);
            var f = Make(rnd.Next(5), string.Format("WPS c{0:D4}", n++),
                new Rectangle(rnd.Next(0, Math.Max(1, screen.Width - w)), rnd.Next(0, Math.Max(1, screen.Height - h)), w, h));
            f.Show(); open.Enqueue(f);
            while (open.Count > live) open.Dequeue().Close();
        };
        t.Start();
        Application.Run();
    }

    // One window that answers normally for 3 s, then blocks its UI thread for 'seconds', then
    // answers again for 5 s and closes.
    public static void Hang(int seconds) {
        var f = Make(0, "WPS hang", new Rectangle(700, 300, 520, 320));
        var t = new System.Windows.Forms.Timer(); t.Interval = 3000; int stage = 0;
        t.Tick += (s, e) => {
            if (stage == 0) { stage = 1; Thread.Sleep(seconds * 1000); t.Interval = 5000; }
            else { t.Stop(); f.Close(); }
        };
        f.Show(); t.Start();
        Application.Run();
    }
}
'@

[void][Farm]::SetThreadDpiAwarenessContext([IntPtr](-4))   # per-monitor v2, like modern apps
[System.Windows.Forms.Application]::EnableVisualStyles()
switch ($Mode) {
    'grid' { [Farm]::Grid() }
    'churn' { [Farm]::Churn($Seconds, $Rate, $Live, $Seed) }
    'hang' { [Farm]::Hang($Seconds) }
}
