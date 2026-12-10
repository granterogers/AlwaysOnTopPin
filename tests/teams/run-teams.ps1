# Reproduces WinPin on new Microsoft Teams (WebView2, custom title bar) on a throwaway CI VM.
# Never run on a desktop someone is using: it moves windows and the mouse.
#
#   powershell.exe -NoProfile -ExecutionPolicy Bypass -File tests\teams\run-teams.ps1 -Exe build\WinPin.exe -Out teams-out [-Probe ...]
#
# Records, for every visible Teams window: the pin WinPin draws, what WinPin's locator sees
# (probe), the UIA elements in the top-right corner, WM_NCHITTEST along the caption row, the
# window's title-bar info and zoomed screenshots, plus WinPin's trace.
param(
    [Parameter(Mandatory)] [string]$Exe,
    [Parameter(Mandatory)] [string]$Out,
    [int]$ScaleStep = 1,
    [string]$Probe = ''
)
$ErrorActionPreference = 'Continue'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
New-Item -ItemType Directory -Force -Path $Out | Out-Null
$Out = (Resolve-Path $Out).Path
$Exe = (Resolve-Path $Exe).Path
if ($Probe -and (Test-Path $Probe)) { $Probe = (Resolve-Path $Probe).Path } else { $Probe = '' }

Add-Type -AssemblyName System.Drawing, System.Windows.Forms, UIAutomationClient, UIAutomationTypes, WindowsBase
Add-Type -TypeDefinition (Get-Content -Raw "$here\..\ui\Harness.cs") -ReferencedAssemblies System.Drawing, System.Windows.Forms, UIAutomationClient, UIAutomationTypes, WindowsBase
Add-Type -ReferencedAssemblies UIAutomationClient, UIAutomationTypes, WindowsBase -TypeDefinition @'
using System; using System.Text; using System.Windows.Automation;
public static class Tree {
    // Every UIA element (any type) overlapping the window's top-right strip, as an indented tree.
    public static string Dump(IntPtr h, int stripW, int stripH) {
        var sb = new StringBuilder();
        try {
            var root = AutomationElement.FromHandle(h);
            var rr = root.Current.BoundingRectangle;
            var strip = new System.Windows.Rect(rr.Right - stripW, rr.Top - 4, stripW + 4, stripH);
            Walk(TreeWalker.RawViewWalker, root, strip, 0, sb, new int[] { 4000 });
        } catch (Exception ex) { sb.Append("ERR " + ex.Message); }
        return sb.ToString();
    }
    static void Walk(TreeWalker w, AutomationElement e, System.Windows.Rect strip, int depth, StringBuilder sb, int[] budget) {
        if (--budget[0] < 0 || depth > 60) return;
        System.Windows.Rect r = System.Windows.Rect.Empty;
        string line;
        try {
            var c = e.Current;
            r = c.BoundingRectangle;
            line = string.Format("{0}{1} name='{2}' id='{3}' class='{4}' fw='{5}' hwnd={6:X} rect={7}", new string(' ', depth * 2),
                c.ControlType.ProgrammaticName.Replace("ControlType.", ""), c.Name, c.AutomationId, c.ClassName, c.FrameworkId, c.NativeWindowHandle,
                r.IsEmpty ? "empty" : string.Format("[{0},{1} {2}x{3}]", (int)r.Left, (int)r.Top, (int)r.Width, (int)r.Height));
        } catch (Exception ex) { line = new string(' ', depth * 2) + "ERR " + ex.Message; }
        bool overlaps = r.IsEmpty || r.IntersectsWith(strip);
        if (!overlaps) return;
        sb.AppendLine(line);
        AutomationElement child = null;
        try { child = w.GetFirstChild(e); } catch { }
        while (child != null) {
            Walk(w, child, strip, depth + 1, sb, budget);
            try { child = w.GetNextSibling(child); } catch { child = null; }
        }
    }
}
'@
[H]::PerMonitorAware()

$log = New-Object System.Collections.ArrayList
function Log($m) { $line = "[{0:HH:mm:ss}] {1}" -f (Get-Date), $m; Write-Host $line; [void]$log.Add($line) }
function Probe($h, $file) {
    if (-not $Probe) { return '' }
    $txt = & $Probe ('{0:X}' -f $h.ToInt64()) 2>&1 | Out-String
    Set-Content -Path $file -Value $txt -Encoding UTF8
    return $txt
}

Log "SetResolution -> $([H]::SetResolution(1920, 1080))"; Start-Sleep 2
if ($ScaleStep -ne 0) { Log "SetScaleStep($ScaleStep) -> $([H]::SetScaleStep($ScaleStep))"; Start-Sleep 3 }
$screen = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
Log "Screen $($screen.Width)x$($screen.Height), DPI $([H]::PrimaryDpi()); OS $((Get-CimInstance Win32_OperatingSystem).Version)"
Log "Minimized $([H]::ClearDesktop()) windows"

$pkg = Get-AppxPackage -Name MSTeams -ErrorAction SilentlyContinue
Log "Teams package: $($pkg.PackageFullName)"
if (-not $pkg) { Log 'Teams is not installed'; $log | Set-Content "$Out\log.txt"; exit 1 }

$env:WINPIN_TRACE = "$Out\winpin-trace.log"
$winpin = Start-Process -FilePath $Exe -PassThru
Remove-Item Env:\WINPIN_TRACE
Start-Sleep 2
Log "WinPin pid $($winpin.Id)"

Start-Process explorer.exe 'shell:AppsFolder\MSTeams_8wekyb3d8bbwe!MSTeams'

function TeamsWindows() {
    [H]::TopLevel($true) | Where-Object {
        $p = [H]::PidOf($_)
        $name = (Get-Process -Id $p -ErrorAction SilentlyContinue).ProcessName
        $name -match '^(ms-teams|msteams)$' -and [H]::TitleOf($_) -ne ''
    }
}

$shotIdx = 0
function Capture($tag) {
    foreach ($h in @(TeamsWindows)) {
        $script:shotIdx++
        $f = [H]::Frame($h)
        if ($f.Right - $f.Left -lt 200) { continue }
        $n = '{0:D2}-{1}' -f $script:shotIdx, $tag
        Log "--- $n hwnd=0x$('{0:X}' -f $h.ToInt64()) class=$([H]::ClassOf($h)) title='$([H]::TitleOf($h))' frame=$f dpi=$([H]::GetDpiForWindow($h)) style=0x$('{0:X}' -f [H]::Style($h)) ex=0x$('{0:X}' -f [H]::ExStyle($h))"
        $pin = [H]::PinFor($h)
        Log "pin=$pin"
        Log "titleBarInfo: $([H]::TitleBarInfo($h))"
        Log "dwmCaptionButtons: $([H]::CaptionButtonBounds($h))"
        foreach ($dy in 8, 16, 24, 32, 40) { Log ("hitRow y+{0}: {1}" -f $dy, [H]::HitTestRow($h, $f.Top + [int]($dy * [H]::GetDpiForWindow($h) / 96), 400)) }
        Log "uiaButtons: $([H]::UiaButtons($h, 90, 500))"
        Set-Content "$Out\$n-uia-tree.txt" ([Tree]::Dump($h, 500, 90)) -Encoding UTF8
        Log "probe:`n$(Probe $h "$Out\$n-probe.txt")"
        $x = [Math]::Max(0, $f.Right - 520)
        [H]::Shot($x, [Math]::Max(0, $f.Top - 6), [Math]::Min($screen.Width - $x, $f.Right - $x + 6), 96, "$Out\$n-titlebar.png", 2)
        [H]::Shot([Math]::Max(0, $f.Left), [Math]::Max(0, $f.Top), [Math]::Min($screen.Width, $f.Right) - [Math]::Max(0, $f.Left), [Math]::Min($screen.Height, $f.Bottom) - [Math]::Max(0, $f.Top), "$Out\$n-window.png", 1)
    }
}

# Teams can take a while: it shows a splash, then a sign-in window.
$sw = [Diagnostics.Stopwatch]::StartNew()
while ($sw.ElapsedMilliseconds -lt 120000 -and @(TeamsWindows).Count -eq 0) { Start-Sleep 2 }
Log "Teams windows after $([int]($sw.ElapsedMilliseconds / 1000)) s: $(@(TeamsWindows).Count)"
Log "All visible windows:`n$([H]::ListTopLevel())"
Start-Sleep 20
Capture 'initial'

$main = @(TeamsWindows) | Sort-Object { $f = [H]::Frame($_); - ($f.Right - $f.Left) * ($f.Bottom - $f.Top) } | Select-Object -First 1
if ($main) {
    [H]::Place($main, 200, 120, 1300, 820); [H]::Activate($main); Start-Sleep 4
    [H]::MoveMouse(10, $screen.Height - 300); Start-Sleep 3
    Capture 'placed'
    # Hover and click the pin: does it pin, and what does it look like?
    $pin = [H]::PinFor($main)
    if ($pin.Right -gt 0) {
        [H]::MoveMouse([int](($pin.Left + $pin.Right) / 2), [int](($pin.Top + $pin.Bottom) / 2)); Start-Sleep 1
        Capture 'hover'
        [H]::Click([int](($pin.Left + $pin.Right) / 2), [int](($pin.Top + $pin.Bottom) / 2)); Start-Sleep 2
        Log "topmost after click: $([H]::IsTopmost($main))"
        [H]::MoveMouse(10, $screen.Height - 300); Start-Sleep 1
        Capture 'pinned'
    }
    [H]::ShowWindow($main, 3) | Out-Null; Start-Sleep 4
    Capture 'maximized'
}
[H]::Shot(0, 0, $screen.Width, $screen.Height, "$Out\desktop.png", 1)
Stop-Process -Id $winpin.Id -Force -ErrorAction SilentlyContinue
$log | Set-Content "$Out\log.txt" -Encoding UTF8
