# Feature test of WinPin's keyboard shortcut and "always pin this app" rule, on a throwaway
# Windows VM. Windows PowerShell 5.1:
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

# A tiny WinForms app with its own executable name, so the "always pin" rule has an app of
# its own to match (every test window of the UI harness is powershell.exe).
$tmp = Join-Path $env:TEMP 'winpin-features'; New-Item -ItemType Directory -Force $tmp | Out-Null
$pinme = "$tmp\pinme.exe"
if (-not (Test-Path $pinme)) {
    Add-Type -OutputAssembly $pinme -OutputType WindowsApplication -ReferencedAssemblies System.Windows.Forms, System.Drawing -TypeDefinition @'
using System; using System.Drawing; using System.Windows.Forms;
public static class PinMe {
    [STAThread] public static void Main(string[] args) {
        var f = new Form();
        f.Text = args.Length > 0 ? args[0] : "pinme";
        f.StartPosition = FormStartPosition.Manual;
        f.Location = new Point(args.Length > 1 ? int.Parse(args[1]) : 100, 120);
        f.Size = new Size(440, 300);
        Application.Run(f);
    }
}
'@
}
function Start-PinMe($title, $x) {
    Start-Process $pinme -ArgumentList @("`"$title`"", $x) -PassThru | Out-Null
    return [H]::WaitFind('pinme', [regex]::Escape($title), $null, 20000)
}

function Hotkey() {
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
# Right-clicks the pin of $h and picks the $index-th item of its menu (1 = pin/unpin,
# 2 = always pin this app) with the keyboard.
function Pin-Menu($h, $index, $shotName) {
    $p = WaitPin $h
    if ($p.Right -le 0) { return $false }
    $x = [int](($p.Left + $p.Right) / 2); $y = [int](($p.Top + $p.Bottom) / 2)
    [H]::MoveMouse($x, $y); Start-Sleep -Milliseconds 200
    [H]::mouse_event(0x0008, 0, 0, 0, [UIntPtr]::Zero); Start-Sleep -Milliseconds 60; [H]::mouse_event(0x0010, 0, 0, 0, [UIntPtr]::Zero)
    $sw = [Diagnostics.Stopwatch]::StartNew()
    while (-not (Menu-Visible) -and $sw.ElapsedMilliseconds -lt 4000) { Start-Sleep -Milliseconds 100 }
    $shown = Menu-Visible
    Start-Sleep -Milliseconds 300
    if ($shotName) { Shot $shotName }
    if (-not $shown) { return $false }
    for ($i = 0; $i -lt $index; $i++) { [H]::Key(0x28); Start-Sleep -Milliseconds 120 }
    [H]::Key(0x0D)
    Start-Sleep -Milliseconds 800
    return $true
}
function Rule-Value() {
    $v = (Get-ItemProperty 'HKCU:\Software\WinPin' -Name AlwaysOnTopApps -ErrorAction SilentlyContinue).AlwaysOnTopApps
    return @($v) -join ','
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
Hotkey
Check 'shortcut: Ctrl+Win+T pins the active window' (WaitTopmost $a $true) "topmost=$([H]::IsTopmost($a))"
Shot '01-shortcut-pinned'
Hotkey
Check 'shortcut: Ctrl+Win+T again unpins it' (WaitTopmost $a $false) "topmost=$([H]::IsTopmost($a))"

# A window WinPin doesn't decorate (no caption) can still be pinned from the keyboard.
$b = Start-PinMe 'WinPin captionless test' 520
if ($b -ne [IntPtr]::Zero) {
    # WS_CAPTION off: WinPin stops showing a pin for it.
    $style = [H]::Style($b) -band (-bnot 0x00C00000L)
    [void][H]::SetWindowLongPtr($b, -16, [IntPtr]$style)
    [void][H]::SetWindowPos($b, [IntPtr]::Zero, 0, 0, 0, 0, 0x0027)
    [H]::Activate($b); Start-Sleep 1
    Hotkey
    Check 'shortcut: pins a window without a pin' (WaitTopmost $b $true) "topmost=$([H]::IsTopmost($b))"
    Hotkey
    Check 'shortcut: and unpins it' (WaitTopmost $b $false)
    Stop-Process -Id ([H]::PidOf($b)) -Force -ErrorAction SilentlyContinue
}

# ---------------------------------------------------------------- pin menu: pin/unpin
[H]::Activate($a); Start-Sleep 1
Check 'menu: "Pin on Top" opens and is picked' (Pin-Menu $a 1 '02-pin-menu')
Check 'menu: "Pin on Top" pins the window' (WaitTopmost $a $true)
Check 'menu: "Unpin" opens and is picked' (Pin-Menu $a 1 $null)
Check 'menu: "Unpin" unpins the window' (WaitTopmost $a $false)

# ---------------------------------------------------------------- always pin this app
Check 'rule: "Always Pin pinme.exe" opens and is picked' (Pin-Menu $a 2 $null)
Check 'rule: stored in the registry' ((Rule-Value) -match '^pinme\.exe$') "AlwaysOnTopApps=$(Rule-Value)"
Check 'rule: the open window is pinned' (WaitTopmost $a $true)
$c = Start-PinMe 'WinPin rule new window' 520
Check 'rule: a new window of the app is pinned' (WaitTopmost $c $true 5000) "topmost=$([H]::IsTopmost($c))"
Shot '03-rule-new-window'
Check 'rule: its pin shows pinned' ((WaitPin $c).Right -gt 0)

# Unpinning a window of an always-pinned app sticks: the rule pins a window once, when it opens.
[H]::Activate($c); Start-Sleep 1
$p = WaitPin $c
[H]::Click([int](($p.Left + $p.Right) / 2), [int](($p.Top + $p.Bottom) / 2)); Start-Sleep 1
[H]::MoveMouse(10, $screen.Height - 300)
Check 'rule: a click still unpins a window of the app' (WaitTopmost $c $false)
Start-Sleep 5 # past a couple of resyncs and a sweep
Check 'rule: ...and it stays unpinned' (-not [H]::IsTopmost($c))

# The rule survives a restart.
Get-Process pinme -ErrorAction SilentlyContinue | Stop-Process -Force
Stop-WinPin
$winpin = Start-WinPin
$d = Start-PinMe 'WinPin rule after restart' 40
Check 'rule: kept across a WinPin restart' (WaitTopmost $d $true 5000) "topmost=$([H]::IsTopmost($d))"

# Turning the rule off (the menu item is checked now) stops new windows being pinned.
[H]::Activate($d); Start-Sleep 1
Check 'rule: "Always Pin" picked again to turn it off' (Pin-Menu $d 2 '04-rule-menu-checked')
Check 'rule: removed from the registry' ((Rule-Value) -eq '') "AlwaysOnTopApps=$(Rule-Value)"
$e = Start-PinMe 'WinPin rule off' 520
Start-Sleep 3
Check 'rule: off, a new window is not pinned' (-not [H]::IsTopmost($e))

# ---------------------------------------------------------------- shortcut off
Set-ItemProperty 'HKCU:\Software\WinPin' -Name Hotkey -Value 0 -Type DWord
Stop-WinPin
$winpin = Start-WinPin
[H]::Activate($e); Start-Sleep 1
Hotkey
Check 'shortcut: off in settings, Ctrl+Win+T does nothing' (-not [H]::IsTopmost($e))

# ---------------------------------------------------------------- done
Check 'WinPin still running' (-not $winpin.HasExited)
Get-Process pinme -ErrorAction SilentlyContinue | Stop-Process -Force
Stop-WinPin
Remove-Item 'HKCU:\Software\WinPin' -Recurse -Force -ErrorAction SilentlyContinue

$failed = @($checks | Where-Object { -not $_.ok }).Count
Log "$($checks.Count - $failed)/$($checks.Count) checks passed"
[ordered]@{ passed = $checks.Count - $failed; total = $checks.Count; checks = $checks } | ConvertTo-Json -Depth 4 | Set-Content "$Out\results.json"
if ($failed) { exit 1 }
