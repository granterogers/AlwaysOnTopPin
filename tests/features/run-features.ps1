# Feature test of WinPin's keyboard shortcut (Ctrl+Win+T) and of right-clicks on a pin (which
# must do nothing), on a throwaway Windows VM. Windows PowerShell 5.1:
#   powershell.exe -NoProfile -ExecutionPolicy Bypass -File tests\features\run-features.ps1 -Exe build\WinPin.exe -Out features-out
# Writes log.txt, results.json and screenshots to -Out; exits 1 if any check fails.
param(
    [Parameter(Mandatory)] [string]$Exe,
    [string]$Out = 'features-out'
)
$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$Exe = (Resolve-Path $Exe).Path
New-Item -ItemType Directory -Force $Out | Out-Null
$Out = (Resolve-Path $Out).Path

Add-Type -AssemblyName System.Drawing, System.Windows.Forms, UIAutomationClient, UIAutomationTypes, WindowsBase
Add-Type -TypeDefinition (Get-Content -Raw "$here\..\ui\Harness.cs") -ReferencedAssemblies System.Drawing, System.Windows.Forms, UIAutomationClient, UIAutomationTypes, WindowsBase
[H]::PerMonitorAware()
$screen = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds

$log = New-Object System.Collections.ArrayList
function Log($m) { $line = "[{0:HH:mm:ss}] {1}" -f (Get-Date), $m; Write-Host $line; [void]$log.Add($line); Add-Content "$Out\log.txt" $line }
$checks = New-Object System.Collections.ArrayList
function Check($name, [bool]$ok, $detail = '') {
    [void]$checks.Add([ordered]@{ name = $name; ok = $ok; detail = "$detail" })
    Log ("{0} {1} {2}" -f $(if ($ok) { 'PASS' } else { 'FAIL' }), $name, $detail)
    if (-not $ok) {
        $fg = [H]::GetForegroundWindow()
        $proc = try { (Get-Process -Id ([H]::PidOf($fg))).ProcessName } catch { '?' }
        Log ("    foreground: {0} '{1}' ({2})" -f [H]::ClassOf($fg), [H]::TitleOf($fg), $proc)
    }
}
function Shot($name) { [H]::Shot(0, 0, $screen.Width, $screen.Height, "$Out\$name.png", 1) }

# A tiny WinForms app with its own executable name, so the test windows are easy to tell from
# the runner's other windows (every test window of the UI harness is powershell.exe).
$tmp = Join-Path $env:TEMP 'winpin-features'; New-Item -ItemType Directory -Force $tmp | Out-Null
$pinme = "$tmp\pinme2.exe"
if (-not (Test-Path $pinme)) {
    Add-Type -OutputAssembly $pinme -OutputType WindowsApplication -ReferencedAssemblies System.Windows.Forms, System.Drawing -TypeDefinition @'
using System; using System.Drawing; using System.Windows.Forms; using System.Runtime.InteropServices;
public static class PinMe {
    [DllImport("user32.dll")] static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint f);
    [STAThread] public static void Main(string[] args) {
        var f = new Form();
        // "raise": like some apps (Chromium-based ones among them), bring its own window back to
        // the top of the z-order on every click, without any change of foreground window.
        string mode = args.Length > 2 ? args[2] : "";
        if (mode == "raise")
            f.MouseDown += (s, e) => SetWindowPos(f.Handle, IntPtr.Zero, 0, 0, 0, 0, 0x0001 | 0x0002 | 0x0010);
        // "ontop": opens already always-on-top. "lateontop": makes itself always-on-top a moment
        // after it opens (as apps that restore their own state do). "owned": opens a window it
        // owns a few seconds after it opens, like a dialog.
        if (mode == "ontop") f.TopMost = true;
        if (mode == "lateontop" || mode == "owned") {
            var t = new Timer { Interval = mode == "owned" ? 5000 : 700 };
            t.Tick += (s, e) => {
                t.Stop();
                if (mode == "lateontop") { f.TopMost = true; return; }
                var d = new Form { Text = f.Text + " dialog", StartPosition = FormStartPosition.Manual,
                                   Location = new Point(f.Left + 60, f.Top + 60), Size = new Size(300, 200) };
                d.Show(f);
            };
            f.Shown += (s, e) => t.Start();
        }
        f.Text = args.Length > 0 ? args[0] : "pinme";
        f.StartPosition = FormStartPosition.Manual;
        f.Location = new Point(args.Length > 1 ? int.Parse(args[1]) : 100, 120);
        f.Size = new Size(440, 300);
        Application.Run(f);
    }
}
'@
}
function Start-PinMe($title, $x, $mode = '') {
    $argv = @("`"$title`"", $x)
    if ($mode) { $argv += $mode }
    Start-Process $pinme -ArgumentList $argv -PassThru | Out-Null
    return [H]::WaitFind('pinme2', [regex]::Escape($title), $null, 20000)
}

function Hotkey($target) {
    # Ctrl+Win+T acts on the foreground window: make sure it is the window under test (on CI
    # runners, first-run windows such as a WSL terminal can pop up and take the focus).
    if ($target) {
        for ($i = 0; $i -lt 5 -and -not [H]::IsForeground($target); $i++) { [H]::Activate($target); Start-Sleep -Milliseconds 300 }
        if (-not [H]::IsForeground($target)) { $fg = [H]::GetForegroundWindow(); Log "    could not bring the test window to the front: $([H]::ClassOf($fg)) '$([H]::TitleOf($fg))'" }
    }
    # Ctrl+Win+T
    [H]::keybd_event(0x11, 0, 0, [UIntPtr]::Zero); [H]::keybd_event(0x5B, 0, 0, [UIntPtr]::Zero)
    Start-Sleep -Milliseconds 40
    [H]::keybd_event(0x54, 0, 0, [UIntPtr]::Zero); Start-Sleep -Milliseconds 40; [H]::keybd_event(0x54, 0, 2, [UIntPtr]::Zero)
    [H]::keybd_event(0x5B, 0, 2, [UIntPtr]::Zero); [H]::keybd_event(0x11, 0, 2, [UIntPtr]::Zero)
    Start-Sleep -Milliseconds 600
}
function WaitPin($h, $ms = 8000) {
    $sw = [Diagnostics.Stopwatch]::StartNew()
    do { $p = [H]::PinFor($h); if ($p.Right -gt 0) { return $p }; Start-Sleep -Milliseconds 200 } while ($sw.ElapsedMilliseconds -lt $ms)
    return $p
}
function WaitTopmost($h, [bool]$want, $ms = 3000) {
    $sw = [Diagnostics.Stopwatch]::StartNew()
    do { if ([H]::IsTopmost($h) -eq $want) { return $true }; Start-Sleep -Milliseconds 100 } while ($sw.ElapsedMilliseconds -lt $ms)
    return [H]::IsTopmost($h) -eq $want
}
function Menu-Visible() { return @([H]::WindowsOfClass('#32768') | Where-Object { [H]::IsWindowVisible($_) }).Count -gt 0 }
# Right-clicks the pin of $h; returns false if it has no pin.
function Right-Click-Pin($h) {
    $p = WaitPin $h
    if ($p.Right -le 0) { return $false }
    $x = [int](($p.Left + $p.Right) / 2); $y = [int](($p.Top + $p.Bottom) / 2)
    [H]::MoveMouse($x, $y); Start-Sleep -Milliseconds 200
    [H]::mouse_event(0x0008, 0, 0, 0, [UIntPtr]::Zero); Start-Sleep -Milliseconds 60; [H]::mouse_event(0x0010, 0, 0, 0, [UIntPtr]::Zero)
    Start-Sleep -Milliseconds 1200
    return $true
}
function Start-WinPin() {
    $p = Start-Process -FilePath $Exe -PassThru
    Start-Sleep 3
    Log "WinPin pid $($p.Id), alive=$(-not $p.HasExited)"
    return $p
}
function Stop-WinPin() { Get-Process WinPin -ErrorAction SilentlyContinue | Stop-Process -Force; Start-Sleep 1 }

# ---------------------------------------------------------------- setup
Stop-WinPin
# Which global shortcuts are free on this machine (diagnostics: Windows and preinstalled apps
# reserve some combinations).
Add-Type @'
using System; using System.Runtime.InteropServices;
public static class HK {
    [DllImport("user32.dll")] public static extern bool RegisterHotKey(IntPtr h, int id, uint mods, uint vk);
    [DllImport("user32.dll")] public static extern bool UnregisterHotKey(IntPtr h, int id);
}
'@
$combos = [ordered]@{ 'Ctrl+Win+T' = @(0x0A, 0x54); 'Ctrl+Win+P' = @(0x0A, 0x50); 'Alt+Win+T' = @(0x09, 0x54); 'Ctrl+Alt+T' = @(0x03, 0x54);
    'Ctrl+Alt+P' = @(0x03, 0x50); 'Ctrl+Shift+Win+T' = @(0x0E, 0x54); 'Ctrl+Win+A' = @(0x0A, 0x41); 'Ctrl+Win+Up' = @(0x0A, 0x26) }
$i = 100
foreach ($k in $combos.Keys) {
    $ok = [HK]::RegisterHotKey([IntPtr]::Zero, $i, $combos[$k][0] -bor 0x4000, $combos[$k][1])
    if ($ok) { [void][HK]::UnregisterHotKey([IntPtr]::Zero, $i) }
    Log ("hotkey {0}: {1}" -f $k, $(if ($ok) { 'free' } else { 'taken' }))
    $i++
}
Remove-Item 'HKCU:\Software\WinPin' -Recurse -Force -ErrorAction SilentlyContinue
$env:WINPIN_TRACE = "$Out\trace.txt"
Log "Minimized $([H]::ClearDesktop()) pre-existing windows"
$winpin = Start-WinPin

# ---------------------------------------------------------------- keyboard shortcut
$a = Start-PinMe 'WinPin shortcut test' 40
Check 'shortcut: test window found' ($a -ne [IntPtr]::Zero)
[H]::Activate($a); Start-Sleep 1
Check 'shortcut: window has a pin' ((WaitPin $a).Right -gt 0)
Check 'shortcut: starts unpinned' (-not [H]::IsTopmost($a))
Hotkey $a
Check 'shortcut: Ctrl+Win+T pins the active window' (WaitTopmost $a $true) "topmost=$([H]::IsTopmost($a))"
Shot '01-shortcut-pinned'
Hotkey $a
Check 'shortcut: Ctrl+Win+T again unpins it' (WaitTopmost $a $false) "topmost=$([H]::IsTopmost($a))"

# A window WinPin doesn't decorate (no caption) can still be pinned from the keyboard.
$b = Start-PinMe 'WinPin captionless test' 520
if ($b -ne [IntPtr]::Zero) {
    # WS_CAPTION off: WinPin stops showing a pin for it.
    $style = [H]::Style($b) -band (-bnot 0x00C00000L)
    [void][H]::SetWindowLongPtr($b, -16, [IntPtr]$style)
    [void][H]::SetWindowPos($b, [IntPtr]::Zero, 0, 0, 0, 0, 0x0027)
    [H]::Activate($b); Start-Sleep 1
    Hotkey $b
    Check 'shortcut: pins a window without a pin' (WaitTopmost $b $true) "topmost=$([H]::IsTopmost($b))"
    Hotkey $b
    Check 'shortcut: and unpins it' (WaitTopmost $b $false)
    Stop-Process -Id ([H]::PidOf($b)) -Force -ErrorAction SilentlyContinue
}

# ---------------------------------------------------------------- right-click does nothing
# A right-click on a pin opens no menu and leaves the window as it was, pinned or not.
[H]::Activate($a); Start-Sleep 1
Check 'right-click: on an unpinned window''s pin' (Right-Click-Pin $a)
Shot '02-right-click'
Check 'right-click: opens no menu' (-not (Menu-Visible))
Check 'right-click: leaves the window unpinned' (-not [H]::IsTopmost($a))
Check 'right-click: pin still shown' ((WaitPin $a).Right -gt 0)
Hotkey $a
Check 'right-click: (pinned with Ctrl+Win+T)' (WaitTopmost $a $true)
Check 'right-click: on a pinned window''s pin' (Right-Click-Pin $a)
Check 'right-click: opens no menu when pinned' (-not (Menu-Visible))
Check 'right-click: leaves the window pinned' ([H]::IsTopmost($a))
# A left click still works afterwards.
$p = WaitPin $a
[H]::Click([int](($p.Left + $p.Right) / 2), [int](($p.Top + $p.Bottom) / 2)); Start-Sleep 1
[H]::MoveMouse(10, $screen.Height - 300)
Check 'right-click: a left click then still unpins' (WaitTopmost $a $false)

# ---------------------------------------------------------------- clicks don't make the pin flicker
# Clicking inside a window must leave its pin on screen the whole time, also when the app
# brings its own window back to the top on a click (without the foreground changing).
foreach ($mode in @('plain', 'raise')) {
    $c = Start-PinMe "WinPin click test $mode" 40 $mode
    if ($c -eq [IntPtr]::Zero) { Check "clicks ($mode): test window found" $false; continue }
    [H]::Activate($c); Start-Sleep 1
    $p = WaitPin $c
    $ov = [H]::PinHwndFor($c)
    if ($p.Right -le 0 -or $ov -eq [IntPtr]::Zero) { Check "clicks ($mode): window has a pin" $false; continue }
    $f = [H]::Frame($c)
    $report = [ClickWatch]::Run($c, $ov, $f.Left + 120, $f.Top + 150, 5, 700)
    Set-Content "$Out\clicks-$mode.txt" $report
    Log (($report -split "`n" | Select-Object -First 6) -join ' | ')
    Check "clicks ($mode): pin stays on screen" ([ClickWatch]::LongestGapMs -le 40) "longest gap $([ClickWatch]::LongestGapMs) ms"
    Stop-Process -Id ([H]::PidOf($c)) -Force -ErrorAction SilentlyContinue
}

# ---------------------------------------------------------------- new windows always open unpinned
# Only the owner pins windows: a window that opens on top (an app reusing a window that was
# pinned before, or setting it itself) is made normal, but nothing the owner pinned is undone.
Get-Process pinme2 -ErrorAction SilentlyContinue | Stop-Process -Force
foreach ($mode in @('ontop', 'lateontop')) {
    $n = Start-PinMe "WinPin new window $mode" 40 $mode
    if ($n -eq [IntPtr]::Zero) { Check "new window ($mode): test window found" $false; continue }
    Start-Sleep 4
    Check "new window ($mode): opens unpinned" (-not [H]::IsTopmost($n)) "topmost=$([H]::IsTopmost($n))"
    Stop-Process -Id ([H]::PidOf($n)) -Force -ErrorAction SilentlyContinue
}

$r = Start-PinMe 'WinPin reopen test' 40
[H]::Activate($r); Start-Sleep 1
Hotkey $r
Check 'reopen: pinned by the owner' (WaitTopmost $r $true) "topmost=$([H]::IsTopmost($r))"
Start-Sleep 4  # past the few seconds in which a new window is watched
Check 'reopen: stays pinned' ([H]::IsTopmost($r))
[void][H]::ShowWindow($r, 6); Start-Sleep 1; [void][H]::ShowWindow($r, 9); Start-Sleep 2
Check 'reopen: minimized and restored, still pinned' ([H]::IsTopmost($r))
[void][H]::ShowWindow($r, 0); Start-Sleep -Milliseconds 150; [void][H]::ShowWindow($r, 5); Start-Sleep 2
Check 'reopen: hidden for a moment, still pinned' ([H]::IsTopmost($r))
Stop-WinPin
$winpin = Start-WinPin
Start-Sleep 3
Check 'reopen: WinPin restarted, still pinned' ([H]::IsTopmost($r))
[void][H]::ShowWindow($r, 0); Start-Sleep 3; [void][H]::ShowWindow($r, 5); Start-Sleep 4
Check 'reopen: closed and opened again, unpinned' (-not [H]::IsTopmost($r)) "topmost=$([H]::IsTopmost($r))"
Stop-Process -Id ([H]::PidOf($r)) -Force -ErrorAction SilentlyContinue

$o = Start-PinMe 'WinPin owner test' 40 'owned'
[H]::Activate($o); Start-Sleep 1
Hotkey $o
Check 'dialog: owner pinned' (WaitTopmost $o $true)
$d = [H]::WaitFind('pinme2', [regex]::Escape('WinPin owner test dialog'), $null, 15000)
Start-Sleep 4
Check 'dialog: opens above its pinned window' ($d -ne [IntPtr]::Zero -and [H]::IsTopmost($d)) "found=$($d -ne [IntPtr]::Zero) topmost=$([H]::IsTopmost($d))"
Check 'dialog: its window stays pinned' ([H]::IsTopmost($o))
Stop-Process -Id ([H]::PidOf($o)) -Force -ErrorAction SilentlyContinue

# ---------------------------------------------------------------- settings left by v2.2.0
# The v2.2.0 "Always Pin" list is removed at start-up and no longer pins anything.
Get-Process pinme2 -ErrorAction SilentlyContinue | Stop-Process -Force
Stop-WinPin
New-Item 'HKCU:\Software\WinPin' -Force | Out-Null
New-ItemProperty 'HKCU:\Software\WinPin' -Name AlwaysOnTopApps -PropertyType MultiString -Value @('pinme2.exe') -Force | Out-Null
$winpin = Start-WinPin
$legacy = (Get-ItemProperty 'HKCU:\Software\WinPin' -Name AlwaysOnTopApps -ErrorAction SilentlyContinue).AlwaysOnTopApps
Check 'legacy list: removed at start-up' ($null -eq $legacy) "AlwaysOnTopApps=$(@($legacy) -join ',')"
$e = Start-PinMe 'WinPin new window' 520
Start-Sleep 3
Check 'legacy list: a new window is not pinned' (-not [H]::IsTopmost($e))

# ---------------------------------------------------------------- shortcut off
Set-ItemProperty 'HKCU:\Software\WinPin' -Name Hotkey -Value 0 -Type DWord
Stop-WinPin
$winpin = Start-WinPin
[H]::Activate($e); Start-Sleep 1
Hotkey $e
Check 'shortcut: off in settings, Ctrl+Win+T does nothing' (-not [H]::IsTopmost($e))

# ---------------------------------------------------------------- started through a link
# winget starts WinPin through a symbolic link in its Links folder; the updater must work on
# the real file, not the link.
Stop-WinPin
$linkDir = "$tmp\links"; New-Item -ItemType Directory -Force $linkDir | Out-Null
$lnk = "$linkDir\winpin.exe"; Remove-Item $lnk -Force -ErrorAction SilentlyContinue
New-Item -ItemType SymbolicLink -Path $lnk -Target $Exe | Out-Null
$env:WINPIN_TRACE = "$Out\trace-link.txt"
$psi = New-Object System.Diagnostics.ProcessStartInfo $lnk
$psi.UseShellExecute = $false
$winpin = [System.Diagnostics.Process]::Start($psi)
Start-Sleep 3
$exeLine = Select-String -Path "$Out\trace-link.txt" -Pattern 'exe: ' -ErrorAction SilentlyContinue | Select-Object -First 1
Check 'link: the updater uses the real file' ($exeLine -and $exeLine.Line -like "*exe: $Exe") "$(if ($exeLine) { $exeLine.Line } else { 'no exe line in the trace' })"
$env:WINPIN_TRACE = "$Out\trace.txt"

# ---------------------------------------------------------------- done
Check 'WinPin still running' (-not $winpin.HasExited)
Get-Process pinme2 -ErrorAction SilentlyContinue | Stop-Process -Force
Stop-WinPin
Remove-Item 'HKCU:\Software\WinPin' -Recurse -Force -ErrorAction SilentlyContinue

$failed = @($checks | Where-Object { -not $_.ok }).Count
Log "$($checks.Count - $failed)/$($checks.Count) checks passed"
[ordered]@{ passed = $checks.Count - $failed; total = $checks.Count; checks = $checks } | ConvertTo-Json -Depth 4 | Set-Content "$Out\results.json"
if ($failed) { exit 1 }
