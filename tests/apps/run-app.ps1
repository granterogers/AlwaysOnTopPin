# Runs WinPin next to an installed third-party app (new Teams, ChatGPT, Slack, ...) on a
# throwaway CI VM. Never run on a desktop someone is using: it moves windows
# and the mouse.
#
#   powershell.exe -NoProfile -ExecutionPolicy Bypass -File tests\apps\run-app.ps1 -App teams -StartName '^Microsoft Teams' -Exe build\WinPin.exe -Out out [-Probe ...]
#
# Records, for every visible window of the app: its styles, the pin WinPin draws, what WinPin's
# locator sees (probe), the UIA elements in the top-right corner, WM_NCHITTEST along the
# caption row, title-bar info and zoomed screenshots, plus WinPin's trace.
param(
    [Parameter(Mandatory)] [string]$App,          # label for the report
    [Parameter(Mandatory)] [string]$StartName,    # regex over Start menu app names (Get-StartApps)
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
$logFile = "$Out\log.txt"
function Log($m) { $line = "[{0:HH:mm:ss}] {1}" -f (Get-Date), $m; Write-Host $line; Add-Content -Path $logFile -Value $line -Encoding UTF8 }

Add-Type -AssemblyName System.Drawing, System.Windows.Forms, UIAutomationClient, UIAutomationTypes, WindowsBase
Add-Type -TypeDefinition (Get-Content -Raw "$here\..\ui\Harness.cs") -ReferencedAssemblies System.Drawing, System.Windows.Forms, UIAutomationClient, UIAutomationTypes, WindowsBase
Add-Type -ReferencedAssemblies UIAutomationClient, UIAutomationTypes, WindowsBase -TypeDefinition @'
using System; using System.Text; using System.Threading; using System.Windows.Automation;
public static class Tree {
    // UIA elements (any type) overlapping the window's top-right strip, as an indented tree.
    // Web-content apps have huge trees, so the walk is pruned to the strip, budgeted and timed out.
    public static string Dump(IntPtr h, int stripW, int stripH, int timeoutMs) {
        var sb = new StringBuilder();
        var t = new Thread(() => {
            try {
                var root = AutomationElement.FromHandle(h);
                var rr = root.Current.BoundingRectangle;
                var strip = new System.Windows.Rect(rr.Right - stripW, rr.Top - 4, stripW + 4, stripH);
                Walk(TreeWalker.ControlViewWalker, root, strip, 0, sb, new int[] { 1500 });
            } catch (Exception ex) { lock (sb) sb.Append("ERR " + ex.Message); }
        });
        t.IsBackground = true; t.Start();
        if (!t.Join(timeoutMs)) { lock (sb) sb.AppendLine("... TIMED OUT after " + timeoutMs + " ms"); }
        lock (sb) return sb.ToString();
    }
    static void Walk(TreeWalker w, AutomationElement e, System.Windows.Rect strip, int depth, StringBuilder sb, int[] budget) {
        if (--budget[0] < 0 || depth > 40) return;
        System.Windows.Rect r = System.Windows.Rect.Empty;
        string line;
        try {
            var c = e.Current;
            r = c.BoundingRectangle;
            line = string.Format("{0}{1} name='{2}' id='{3}' class='{4}' fw='{5}' hwnd={6:X} rect={7}", new string(' ', depth * 2),
                c.ControlType.ProgrammaticName.Replace("ControlType.", ""), c.Name, c.AutomationId, c.ClassName, c.FrameworkId, c.NativeWindowHandle,
                r.IsEmpty ? "empty" : string.Format("[{0},{1} {2}x{3}]", (int)r.Left, (int)r.Top, (int)r.Width, (int)r.Height));
        } catch (Exception ex) { line = new string(' ', depth * 2) + "ERR " + ex.Message; }
        if (!r.IsEmpty && !r.IntersectsWith(strip)) return;
        lock (sb) sb.AppendLine(line);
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

function Probe($h, $file) {
    if (-not $Probe) { return '' }
    $p = Start-Process -FilePath $Probe -ArgumentList ('{0:X}' -f $h.ToInt64()) -RedirectStandardOutput $file -NoNewWindow -PassThru
    if (-not $p.WaitForExit(30000)) { $p.Kill(); return 'probe TIMED OUT' }
    return (Get-Content -Raw $file)
}

Log "SetResolution -> $([H]::SetResolution(1920, 1080))"; Start-Sleep 2
if ($ScaleStep -ne 0) { Log "SetScaleStep($ScaleStep) -> $([H]::SetScaleStep($ScaleStep))"; Start-Sleep 3 }
$screen = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
Log "Screen $($screen.Width)x$($screen.Height), DPI $([H]::PrimaryDpi()); OS $((Get-CimInstance Win32_OperatingSystem).Version)"
Log "Minimized $([H]::ClearDesktop()) windows"

$startApp = Get-StartApps | Where-Object { $_.Name -match $StartName } | Select-Object -First 1
Log "Start app: $($startApp.Name) $($startApp.AppID)"
if (-not $startApp) { Log "No Start menu app matches '$StartName'. Start apps:`n$((Get-StartApps | ForEach-Object { $_.Name }) -join ', ')"; exit 1 }

$env:WINPIN_TRACE = "$Out\winpin-trace.log"
$winpin = Start-Process -FilePath $Exe -PassThru
Remove-Item Env:\WINPIN_TRACE
Start-Sleep 2
Log "WinPin pid $($winpin.Id)"

# The app's windows: those of processes that didn't exist before the launch (minus the shell
# helpers a launch can start).
$baseline = @{}; Get-Process | ForEach-Object { $baseline[$_.Id] = $true }
Start-Process explorer.exe "shell:AppsFolder\$($startApp.AppID)"
$ignore = '^(explorer|powershell|conhost|WinPin|WinPinProbe|ShellExperienceHost|SearchHost|StartMenuExperienceHost|RuntimeBroker|backgroundTaskHost|dllhost|SystemSettings|TextInputHost|ApplicationFrameHost)$'
function AppWindows() {
    [H]::TopLevel($true) | Where-Object {
        $p = [H]::PidOf($_)
        $name = (Get-Process -Id $p -ErrorAction SilentlyContinue).ProcessName
        $cls = [H]::ClassOf($_)
        # UWP apps live in ApplicationFrameWindow, owned by ApplicationFrameHost.
        (-not $baseline.ContainsKey($p) -and $name -and $name -notmatch $ignore) -or
            ($cls -eq 'ApplicationFrameWindow' -and [H]::TitleOf($_) -match $StartName.TrimStart('^'))
    }
}
$verdict = [ordered]@{ app = $App; startApp = $startApp.Name; windows = 0; pinShown = 0; pinOnButton = 0; clickPinned = $null; notes = @() }

$script:shotIdx = 0
function Capture($tag) {
    foreach ($h in @(AppWindows)) {
        $script:shotIdx++
        $f = [H]::Frame($h)
        $n = '{0:D2}-{1}' -f $script:shotIdx, $tag
        Log "--- $n hwnd=0x$('{0:X}' -f $h.ToInt64()) class=$([H]::ClassOf($h)) title='$([H]::TitleOf($h))' frame=$f zoomed=$([H]::IsZoomed($h)) dpi=$([H]::GetDpiForWindow($h)) style=0x$('{0:X}' -f [H]::Style($h)) ex=0x$('{0:X}' -f [H]::ExStyle($h)) topmost=$([H]::IsTopmost($h))"
        if ($f.Right - $f.Left -lt 200 -or $f.Bottom - $f.Top -lt 100) { continue }
        $pin = [H]::PinFor($h)
        Log "pin=$pin"
        $script:verdict.windows++
        if ($pin.Right -gt 0) {
            $script:verdict.pinShown++
            $c = [H]::HitAt($h, [int](($pin.Left + $pin.Right) / 2), [int](($pin.Top + $pin.Bottom) / 2))
            Log "under pin centre: $c"
            if ($c -in 'MIN', 'MAX', 'CLOSE') { $script:verdict.pinOnButton++; $script:verdict.notes += "$tag pin on $c" }
        } else { $script:verdict.notes += "$tag no pin" }
        Log "titleBarInfo: $([H]::TitleBarInfo($h))"
        Log "dwmCaptionButtons: $([H]::CaptionButtonBounds($h))"
        $dpi = [H]::GetDpiForWindow($h)
        foreach ($dy in 6, 12, 18, 24, 30, 36, 44) { Log ("hitRow y+{0}: {1}" -f $dy, [H]::HitTestRow($h, $f.Top + [int]($dy * $dpi / 96), 500)) }
        Set-Content "$Out\$n-uia-tree.txt" ([Tree]::Dump($h, 520, 100, 25000)) -Encoding UTF8
        Log "probe:`n$(Probe $h "$Out\$n-probe.txt")"
        $x = [Math]::Max(0, $f.Right - 560)
        [H]::Shot($x, [Math]::Max(0, $f.Top - 6), [Math]::Min($screen.Width - $x, $f.Right - $x + 6), 100, "$Out\$n-titlebar.png", 2)
        $l = [Math]::Max(0, $f.Left); $t = [Math]::Max(0, $f.Top)
        [H]::Shot($l, $t, [Math]::Min($screen.Width, $f.Right) - $l, [Math]::Min($screen.Height, $f.Bottom) - $t, "$Out\$n-window.png", 1)
    }
}

$sw = [Diagnostics.Stopwatch]::StartNew()
while ($sw.ElapsedMilliseconds -lt 120000 -and @(AppWindows | Where-Object { [H]::TitleOf($_) -ne '' }).Count -eq 0) { Start-Sleep 2 }
Log "App windows after $([int]($sw.ElapsedMilliseconds / 1000)) s: $(@(AppWindows).Count)"
Log "All visible windows:`n$([H]::ListTopLevel())"
foreach ($w in [H]::TopLevel($true)) { $pp = Get-Process -Id ([H]::PidOf($w)) -ErrorAction SilentlyContinue; Log ("  {0} '{1}' {2} {3}" -f [H]::ClassOf($w), [H]::TitleOf($w), $pp.ProcessName, $pp.Path) }
Start-Sleep 20
Capture 'initial'

$main = @(AppWindows) | Sort-Object { $f = [H]::Frame($_); - ($f.Right - $f.Left) * ($f.Bottom - $f.Top) } | Select-Object -First 1
if ($main) {
    [H]::Place($main, 200, 120, 1300, 820); [H]::Activate($main); Start-Sleep 4
    [H]::MoveMouse(10, $screen.Height - 300); Start-Sleep 3
    Capture 'placed'
    # Clicks inside the app (near its bottom-left corner, usually empty) must not make the pin
    # flicker: some apps bring their window back to the top of the z-order on every click.
    $ov = [H]::PinHwndFor($main)
    if ($ov -ne [IntPtr]::Zero) {
        $f = [H]::Frame($main)
        $rep = [ClickWatch]::Run($main, $ov, $f.Left + 40, $f.Bottom - 40, 3, 1200)
        Set-Content "$Out\clicks.txt" $rep
        Log "clicks inside the window: $(($rep -split "`n" | Select-Object -First 4) -join ' | ')"
        $verdict.clickGapMs = [ClickWatch]::LongestGapMs
        [H]::MoveMouse(10, $screen.Height - 300); Start-Sleep 1
    }
    $pin = [H]::PinFor($main)
    if ($pin.Right -gt 0) {
        $cx = [int](($pin.Left + $pin.Right) / 2); $cy = [int](($pin.Top + $pin.Bottom) / 2)
        Log "under pin centre: $([H]::HitAt($main, $cx, $cy))"
        [H]::Click($cx, $cy); Start-Sleep 2
        Log "topmost after click: $([H]::IsTopmost($main))"
        $verdict.clickPinned = [H]::IsTopmost($main)
        [H]::MoveMouse(10, $screen.Height - 300); Start-Sleep 1
        Capture 'pinned'
    }
    [H]::ShowWindow($main, 3) | Out-Null; Start-Sleep 4
    Capture 'maximized'
}
[H]::Shot(0, 0, $screen.Width, $screen.Height, "$Out\desktop.png", 1)
Stop-Process -Id $winpin.Id -Force -ErrorAction SilentlyContinue
$verdict | ConvertTo-Json | Set-Content "$Out\verdict.json" -Encoding UTF8
Log "verdict: $($verdict | ConvertTo-Json -Compress)"
Log 'done'
