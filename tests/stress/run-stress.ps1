# WinPin stress test. Run it only in a throwaway Windows session (a CI VM or Windows Sandbox),
# never on a desktop someone is using: it opens and closes hundreds of windows, moves the mouse,
# clicks, changes the display scale, resolution and theme, and restarts Explorer.
#
#   powershell.exe -NoProfile -ExecutionPolicy Bypass -File tests\stress\run-stress.ps1 -Exe <WinPin.exe> -Out out
#
# WinPin is started from -Exe unless a copy from that path is already running (e.g. after the
# real install script). Produces <Out>\report.md, report.json, samples.csv and screenshots.
param(
    [Parameter(Mandatory)] [string]$Exe,
    [Parameter(Mandatory)] [string]$Out,
    [int]$ScaleStep = 0,          # 0 = 100 % on the CI VM, 1 = 125 %
    [int]$SoakMinutes = 10,
    [int]$ChurnSeconds = 180,
    [string]$Only = ''            # optional regex over phase names (the grid is always opened)
)

$ErrorActionPreference = 'Continue'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
New-Item -ItemType Directory -Force -Path $Out | Out-Null
$Out = (Resolve-Path $Out).Path
# WinPin builds from v2.1 write a diagnostic trace here when started by this script (older ones ignore it).
$env:WINPIN_TRACE = Join-Path $Out 'winpin-trace.log'
$Exe = (Resolve-Path $Exe).Path

Add-Type -AssemblyName System.Drawing, System.Windows.Forms, UIAutomationClient, UIAutomationTypes, WindowsBase
Add-Type -TypeDefinition (Get-Content -Raw "$here\..\ui\Harness.cs") -ReferencedAssemblies System.Drawing, System.Windows.Forms, UIAutomationClient, UIAutomationTypes, WindowsBase
Add-Type -TypeDefinition (Get-Content -Raw "$here\Stress.cs")
[H]::PerMonitorAware()

$log = New-Object System.Collections.ArrayList
function Log($m) { $line = "[{0:HH:mm:ss.fff}] {1}" -f (Get-Date), $m; Write-Host $line; [void]$log.Add($line) }

$phases = New-Object System.Collections.ArrayList
$script:cur = $null
$phaseFile = "$Out\phase.txt"
function Phase($name) {
    Set-Content $phaseFile $name
    Log "=== $name"
    $script:cur = [ordered]@{ name = $name; ok = $true; start = (Get-Date).ToString('HH:mm:ss'); notes = @(); res0 = (ResText) }
    [void]$phases.Add($script:cur)
}
function Note($k, $v) { $script:cur[$k] = $v; Log "  ${k}: $v" }
function Fail($msg) { $script:cur['ok'] = $false; $script:cur['notes'] = @($script:cur['notes']) + $msg; Log "  FAIL $msg" }
function Info($msg) { $script:cur['notes'] = @($script:cur['notes']) + $msg; Log "  $msg" }
function EndPhase() { $script:cur['res1'] = (ResText); Log "  resources: $($script:cur['res0']) -> $($script:cur['res1'])" }

function Res() { return [S]::Resources($script:wpid) }
function ResText() {
    $r = Res; if ($null -eq $r) { return 'WinPin not running' }
    return ('priv {0:F1} MB, handles {1}, GDI {2}, USER {3}, threads {4}' -f ($r[0] / 1024), $r[2], $r[3], $r[4], $r[5])
}
function Want($names) { if (-not $Only) { return $true }; foreach ($n in $names) { if ($n -match $Only) { return $true } }; return $false }
function Alive() { return $null -ne (Get-Process -Id $script:wpid -ErrorAction SilentlyContinue) }

# Polls the placement audit until every window has its pin exactly in place and no stray pins
# are left, or the timeout passes.
function Converge($prefix, $timeoutS = 15) {
    $sw = [Diagnostics.Stopwatch]::StartNew()
    do {
        $a = [S]::Audit($prefix)
        if ($a.Missing -eq 0 -and $a.Orphans -eq 0) { break }
        Start-Sleep -Milliseconds 250
    } while ($sw.Elapsed.TotalSeconds -lt $timeoutS)
    $ok = ($a.Missing -eq 0 -and $a.Orphans -eq 0)
    return [pscustomobject]@{ ok = $ok; seconds = [Math]::Round($sw.Elapsed.TotalSeconds, 2); audit = $a; text = "$a" }
}
function Check($label, $prefix, $timeoutS = 15) {
    $c = Converge $prefix $timeoutS
    if ($c.ok) { Note $label ("all pins in place after {0} s ({1})" -f $c.seconds, $c.text) }
    else { Fail ("{0}: not settled after {1} s ({2}); {3}" -f $label, $c.seconds, $c.text, ($c.audit.Problems -join ' | ')) }
    return $c
}
function Shot($name) { [H]::Shot(0, 0, $script:screen.Width, $script:screen.Height, "$Out\$name.png", 1) }
function Grid() { return @([S]::Titled('WPS g') | Sort-Object { [S]::TitleOf($_) }) }
function Center($r) { return @{ X = [int](($r.Left + $r.Right) / 2); Y = [int](($r.Top + $r.Bottom) / 2) } }
function PinRect($h) { $p = [S]::PinOf($h); if ($p -eq [IntPtr]::Zero) { return $null }; return [S]::Rect($p) }
# Clicks h's pin after activating h. Returns 'ok' if the topmost state flipped, 'missed' if not,
# or 'covered' without clicking if another window covers the pin (a pinned window over an
# unpinned one does, as it should, so a user couldn't click it either). A pin found beneath
# its own window is clicked anyway and counts as a miss if the click doesn't toggle.
function TogglePin($h) {
    [S]::ActivateFast($h); Start-Sleep -Milliseconds 200
    $r = PinRect $h
    if ($null -eq $r) { Start-Sleep -Milliseconds 800; $r = PinRect $h }
    if ($null -eq $r) { return 'missed' }
    $c = Center $r
    if ([S]::CoveredByOther($h, $c.X, $c.Y)) { return 'covered' }
    $before = [S]::IsTopmost($h)
    $under = UnderCursor $c
    [S]::Clicks($c.X, $c.Y, 1, 0); Start-Sleep -Milliseconds 250
    if ([S]::IsTopmost($h) -ne $before) { return 'ok' }
    if ($script:clickDiag -lt 6) { $script:clickDiag++; Log "  click did not toggle '$([S]::TitleOf($h))' pin $r; just before the click $under" }
    return 'missed'
}
# Unpins every stress window through the API, so a phase starts from a known state.
function UnpinAll() { foreach ($h in Grid) { if ([S]::IsTopmost($h)) { [void][S]::SetWindowPos($h, [IntPtr](-2), 0, 0, 0, 0, 0x13) } }; Start-Sleep 1 }
$script:clickDiag = 0
# What is under the pointer at c: the root window's class, title and process.
function UnderCursor($c) {
    $pt = New-Object H+POINT; $pt.X = $c.X; $pt.Y = $c.Y
    $w = [H]::GetAncestor([H]::WindowFromPoint($pt), 2)
    return ("under the pointer: {0} '{1}' (pid {2}{3}); foreground '{4}'" -f [S]::ClassOf($w), [S]::TitleOf($w), [S]::PidOf($w),
        $(if ([S]::PidOf($w) -eq $script:wpid) { ' = WinPin' } else { '' }), [S]::TitleOf([H]::GetForegroundWindow()))
}
# Names of the taskbar's notification-area buttons (UI Automation), including the overflow area.
function TrayNames() {
    $names = @()
    $cond = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ControlTypeProperty, [System.Windows.Automation.ControlType]::Button)
    foreach ($h in [H]::TopLevel($false)) {
        if ([S]::ClassOf($h) -notin 'Shell_TrayWnd', 'NotifyIconOverflowWindow', 'TopLevelWindowForOverflowXamlIsland') { continue }
        try { foreach ($e in [System.Windows.Automation.AutomationElement]::FromHandle($h).FindAll('Descendants', $cond)) { $names += $e.Current.Name } } catch {}
    }
    return $names
}
# Show WinPin's icon on the taskbar itself rather than in the hidden-icons area, so it can be seen.
function TrayPromote() {
    Get-ChildItem 'HKCU:\Control Panel\NotifyIconSettings' -ErrorAction SilentlyContinue | ForEach-Object {
        $p = Get-ItemProperty $_.PSPath
        if ($p.ExecutablePath -like '*WinPin.exe') { Set-ItemProperty $_.PSPath -Name IsPromoted -Value 1 -Type DWord }
    }
    Set-ItemProperty 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Explorer' -Name EnableAutoTray -Value 0 -Type DWord
}
function Farm($mode, $extra = @()) {
    $a = @('-NoProfile', '-WindowStyle', 'Hidden', '-ExecutionPolicy', 'Bypass', '-File', "`"$here\WindowFarm.ps1`"", '-Mode', $mode) + $extra
    return Start-Process powershell.exe -ArgumentList $a -PassThru
}
function CloseAll($prefix) {
    foreach ($h in [S]::Titled($prefix)) { [H]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null }
}

# ---------------------------------------------------------------- setup
Set-Content $phaseFile 'setup'
$rc = [H]::SetResolution(1920, 1080); Log "SetResolution(1920x1080) -> $rc"
Start-Sleep 2
if ($ScaleStep -ne 0) { Log "SetScaleStep($ScaleStep) -> $([H]::SetScaleStep($ScaleStep))"; Start-Sleep 3 }
$script:screen = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
$os = Get-CimInstance Win32_OperatingSystem
Log "OS: $($os.Caption) $($os.Version), screen $($screen.Width)x$($screen.Height), DPI $([H]::PrimaryDpi()), $((Get-CimInstance Win32_ComputerSystem).NumberOfLogicalProcessors) logical CPUs"
Log "Minimized $([H]::ClearDesktop()) pre-existing windows"
Start-Sleep 1

$version = (Get-Item $Exe).VersionInfo.ProductVersion
$proc = Get-Process WinPin -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $Exe } | Select-Object -First 1
if (-not $proc) { $proc = Start-Process -FilePath $Exe -PassThru; Start-Sleep 3; Log "Started WinPin $version (pid $($proc.Id))" }
else { Log "Using running WinPin $version (pid $($proc.Id)) from $Exe" }
$script:wpid = $proc.Id
$baselineOverlays = [S]::CountVisible('WinPinOverlayWnd')
Log ("Integrity level: harness 0x{0:X}, WinPin 0x{1:X}" -f [S]::Integrity($PID), [S]::Integrity($script:wpid))
Log "Baseline: $baselineOverlays visible pins; $(ResText)"

$stopFile = "$Out\sampler.stop"; Remove-Item $stopFile -ErrorAction SilentlyContinue
$sampler = Start-Process powershell.exe -WindowStyle Hidden -PassThru -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$here\Sampler.ps1`"",
    '-TargetPid', $script:wpid, '-Csv', "`"$Out\samples.csv`"", '-PhaseFile', "`"$phaseFile`"", '-StopFile', "`"$stopFile`"")
$rnd = New-Object System.Random 4242

try {
# ---------------------------------------------------------------- 1. idle baseline
if (Want @('idle-start')) {
Phase 'idle-start'
Start-Sleep 20
EndPhase
}

# ---------------------------------------------------------------- 2. window flood
Phase 'flood'
$sw = [Diagnostics.Stopwatch]::StartNew()
$farm = Farm grid
while ((Grid).Count -lt 50 -and $sw.Elapsed.TotalSeconds -lt 90) { Start-Sleep -Milliseconds 200 }
Note 'windows' "$((Grid).Count) windows open after $([Math]::Round($sw.Elapsed.TotalSeconds, 1)) s"
$c = Check 'placement' 'WPS g' 30
Note 'pinsReadyAfterLaunchS' ([Math]::Round($sw.Elapsed.TotalSeconds, 1))
Shot '10-flood'
EndPhase

# ---------------------------------------------------------------- 2b. why might a pin click not register?
if (Want @('click-diag')) {
# Clicks the same pin with the installed copy, then with a copy the harness starts itself (as
# the UI matrix does), then after a resolution and a scale change.
Phase 'click-diag'
function TryClick($label) {
    $h = (Grid)[5]
    [S]::ActivateFast($h); Start-Sleep -Milliseconds 800
    $r = PinRect $h
    if ($null -eq $r) { Fail "${label}: no pin on '$([S]::TitleOf($h))'"; return }
    $c = Center $r
    $b = [S]::IsTopmost($h); [H]::Click($c.X, $c.Y); Start-Sleep -Milliseconds 700; $a = [S]::IsTopmost($h)
    $slow = $a -ne $b; if ($a) { [H]::Click($c.X, $c.Y); Start-Sleep -Milliseconds 700 }
    [S]::ActivateFast($h); Start-Sleep -Milliseconds 800
    $b = [S]::IsTopmost($h); [S]::Clicks($c.X, $c.Y, 1, 0); Start-Sleep -Milliseconds 700; $a = [S]::IsTopmost($h)
    $fast = $a -ne $b; if ($a) { [S]::Clicks($c.X, $c.Y, 1, 0); Start-Sleep -Milliseconds 700 }
    Info ("{0}: slow click toggled={1}, fast click toggled={2}; pin {3}; {4}" -f $label, $slow, $fast, $r, (UnderCursor $c))
}
TryClick 'installed copy (started by the installer, before the test set the resolution)'
Stop-Process -Id $script:wpid -Force; Start-Sleep 1
$proc = Start-Process -FilePath $Exe -PassThru; $script:wpid = $proc.Id; Start-Sleep 6
Note 'restarted' ("WinPin restarted by the harness, pid {0}, integrity 0x{1:X}" -f $script:wpid, [S]::Integrity($script:wpid))
TryClick 'copy started by the harness'
[void][H]::SetResolution(1600, 900); Start-Sleep 3; [void][H]::SetResolution(1920, 1080); Start-Sleep 4
TryClick 'same copy after a resolution change'
$other = if ($ScaleStep -eq 0) { 1 } else { 0 }
[void][H]::SetScaleStep($other); Start-Sleep 4; [void][H]::SetScaleStep($ScaleStep); Start-Sleep 4
TryClick 'same copy after a display scale change'
EndPhase
}

# ---------------------------------------------------------------- 2c. click reliability against time since the window was focused
# For a farm window and a standalone window in its own process (like the UI matrix uses):
# focus it, wait, then click its pin; record whether the pin was on top of its window at that
# moment and whether the click toggled it. Then click the pin of a window that is not focused.
if (Want @('click-timing')) {
Phase 'click-timing'
Start-Process powershell.exe -ArgumentList @('-NoProfile', '-WindowStyle', 'Hidden', '-ExecutionPolicy', 'Bypass', '-File', "`"$here\..\ui\TestWindow.ps1`"", '-Kind', 'light', '-Title', '"WPS solo light"') | Out-Null
$solo = [H]::WaitFind('powershell', '^WPS solo light', $null, 30000)
[void][S]::SetWindowPos($solo, [IntPtr]::Zero, 600, 420, 760, 420, 0x14)
Start-Sleep 4
function PinAbove($h, $o) { $z = [S]::ZOrder(); return ($z.IndexOf($o) -ge 0 -and $z.IndexOf($o) -lt $z.IndexOf($h)) }
# focus: 'api' = activate h with SetForegroundWindow (after an ALT tap), 'click' = click h's
# title bar like a user, 'other' = activate another window instead.
function TimedClick($h, $delayMs, $focus) {
    if ($focus -eq 'api') { [S]::ActivateFast($h) }
    elseif ($focus -eq 'click') { $f = [S]::Frame($h); [H]::Click($f.Left + 60, $f.Top + 12) }
    else { [S]::ActivateFast($blocker2) }
    Start-Sleep -Milliseconds $delayMs
    $o = [S]::PinOf($h); if ($o -eq [IntPtr]::Zero) { return 'no pin' }
    $c = Center ([S]::Rect($o)); $above = PinAbove $h $o
    $pt = New-Object H+POINT; $pt.X = $c.X; $pt.Y = $c.Y
    $under = [S]::ClassOf([H]::GetAncestor([H]::WindowFromPoint($pt), 2))
    $b = [S]::IsTopmost($h); [H]::Click($c.X, $c.Y); Start-Sleep -Milliseconds 800
    $ok = [S]::IsTopmost($h) -ne $b
    if ([S]::IsTopmost($h)) { Start-Sleep 4; [S]::ActivateFast($h); Start-Sleep 3; $o = [S]::PinOf($h); if ($o -ne [IntPtr]::Zero) { $c2 = Center ([S]::Rect($o)); [H]::Click($c2.X, $c2.Y); Start-Sleep -Milliseconds 800 } }
    if ([S]::IsTopmost($h)) { [void][S]::SetWindowPos($h, [IntPtr](-2), 0, 0, 0, 0, 0x13) }
    return ('{0}{1} (pin above its window: {2}; under the pointer: {3})' -f $(if ($ok) { 'toggled' } else { 'MISSED' }), '', $above, $under)
}
$blocker2 = (Grid)[20]
foreach ($t in @(@{ name = 'farm window'; h = (Grid)[5] }, @{ name = 'standalone window'; h = $solo })) {
    foreach ($d in 200, 500, 1000, 2000, 4000) {
        $r = TimedClick $t.h $d 'api'
        Info ("{0}, clicked {1} ms after focusing it: {2}" -f $t.name, $d, $r)
    }
    foreach ($d in 300, 1000, 3000) {
        $r = TimedClick $t.h $d 'click'
        Info ("{0}, clicked {1} ms after clicking its title bar: {2}" -f $t.name, $d, $r)
    }
    foreach ($k in 1..3) {
        $r = TimedClick $t.h 4000 'other'
        Info ("{0}, not focused (another window focused 4 s earlier), try {1}: {2}" -f $t.name, $k, $r)
    }
}
[H]::PostMessage($solo, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
EndPhase
}

# ---------------------------------------------------------------- 3. pin and unpin every window
if (Want @('pin-all')) {
Phase 'pin-all'
UnpinAll
# The grid's two layers overlap, so once the first windows are pinned (always on top) some
# later windows' pins are underneath them: those are reported as covered, not clicked.
$ok = 0; $covered = 0; $bad = @()
foreach ($h in Grid) { switch (TogglePin $h) { 'ok' { $ok++ } 'covered' { $covered++ } default { $bad += [S]::TitleOf($h) } } }
Note 'pinned' "$ok of $((Grid).Count) toggled on, $covered covered by pinned windows"
if ($bad.Count) { Fail "click did not pin: $($bad -join ', ')" }
[H]::MoveMouse(5, $screen.Height - 5)
$c = Check 'placement (pinned)' 'WPS g' 15
if ($c.audit.Pinned -ne $ok -or $c.audit.Borders -ne $ok) { Fail "expected $ok pinned windows and $ok borders, saw $($c.audit.Pinned) and $($c.audit.Borders)" }
Shot '20-all-pinned'
$pinnedNow = @(Grid | Where-Object { [S]::IsTopmost($_) })
$ok = 0; $covered = 0; $bad = @()
foreach ($h in $pinnedNow) { switch (TogglePin $h) { 'ok' { $ok++ } 'covered' { $covered++ } default { $bad += [S]::TitleOf($h) } } }
Note 'unpinned' "$ok of $($pinnedNow.Count) toggled off, $covered covered by pinned windows"
if ($bad.Count) { Fail "click did not unpin: $($bad -join ', ')" }
UnpinAll
[H]::MoveMouse(5, $screen.Height - 5)
$c = Check 'placement (all unpinned)' 'WPS g' 15
if ($c.audit.Pinned -ne 0 -or $c.audit.Borders -ne 0) { Fail "expected nothing pinned, saw $($c.audit.Pinned) pinned and $($c.audit.Borders) borders" }
EndPhase
}

# ---------------------------------------------------------------- 4. rapid clicking on one pin
if (Want @('rapid-toggle')) {
Phase 'rapid-toggle'
UnpinAll
$h = (Grid)[0]
[S]::ActivateFast($h); Start-Sleep -Milliseconds 400
$r = PinRect $h; $cc = Center $r
# Every click must count: an odd number of clicks flips the state, an even number keeps it.
$want = [S]::IsTopmost($h)
foreach ($t in @(@{ n = 41; gap = 25 }, @{ n = 40; gap = 25 }, @{ n = 2; gap = 60 }, @{ n = 1; gap = 0 }, @{ n = 1; gap = 0 })) {
    [S]::Clicks($cc.X, $cc.Y, $t.n, $t.gap); Start-Sleep -Milliseconds 700
    if ($t.n % 2 -eq 1) { $want = -not $want }
    $top = [S]::IsTopmost($h); $borders = [S]::CountVisible('WinPinBorderWnd')
    $line = "$($t.n) clicks $($t.gap) ms apart -> pinned=$top (expected $want), borders=$borders"
    if ($top -ne $want -or $borders -ne [int]$want) { Fail $line } else { Info $line }
}
[H]::MoveMouse(5, $screen.Height - 5)
$c = Check 'placement' 'WPS g' 10
EndPhase
}

# ---------------------------------------------------------------- 5. move / resize storms
if (Want @('move-storm')) {
Phase 'move-storm'
$ws = @(Grid | Select-Object -First 20)
$sw = [Diagnostics.Stopwatch]::StartNew(); $n = 0
for ($i = 0; $i -lt 100; $i++) {
    foreach ($h in $ws) {
        $r = [S]::Rect($h)
        [void][S]::SetWindowPos($h, [IntPtr]::Zero, $rnd.Next(0, [Math]::Max(1, $screen.Width - $r.W)), $rnd.Next(0, [Math]::Max(1, $screen.Height - $r.H)), 0, 0, 0x15); $n++
    }
}
Note 'moves' "$n moves in $([Math]::Round($sw.Elapsed.TotalSeconds, 1)) s"
$c = Check 'placement after moves' 'WPS g' 15
$sw = [Diagnostics.Stopwatch]::StartNew(); $n = 0
for ($i = 0; $i -lt 60; $i++) {
    foreach ($h in $ws) {
        $r = [S]::Rect($h)
        $w = $rnd.Next(320, [Math]::Max(321, [Math]::Min(760, $screen.Width - $r.Left))); $hh = $rnd.Next(200, [Math]::Max(201, [Math]::Min(480, $screen.Height - $r.Top)))
        [void][S]::SetWindowPos($h, [IntPtr]::Zero, 0, 0, $w, $hh, 0x16); $n++
    }
}
Note 'resizes' "$n resizes in $([Math]::Round($sw.Elapsed.TotalSeconds, 1)) s"
$c = Check 'placement after resizes' 'WPS g' 15
Shot '30-after-storm'
EndPhase
}

# ---------------------------------------------------------------- 6. real mouse drags
if (Want @('drag')) {
Phase 'drag'
UnpinAll
$h = (Grid)[1]
[void][S]::SetWindowPos($h, [IntPtr]::Zero, 200, 200, 640, 400, 0x14); [S]::ActivateFast($h); Start-Sleep 1
Note 'unpinned drag' ([S]::Drag($h, 700, 300, 60, 16))
$c = Check 'placement after drag' 'WPS g' 10
if ((TogglePin $h) -eq 'ok') { Start-Sleep -Milliseconds 500; Note 'pinned drag' ([S]::Drag($h, -650, -250, 60, 16)) } else { Fail 'could not pin the window for the pinned drag' }
$c = Check 'placement after pinned drag' 'WPS g' 10
if ([S]::CountVisible('WinPinBorderWnd') -ne 1) { Fail "expected 1 border after the pinned drag, saw $([S]::CountVisible('WinPinBorderWnd'))" }
if ((TogglePin $h) -ne 'ok') { Fail 'could not unpin after drag' }
EndPhase
}

# ---------------------------------------------------------------- 7. minimize / maximize / restore storm
if (Want @('state-storm')) {
Phase 'state-storm'
$ws = @(Grid | Where-Object { [S]::TitleOf($_) -match ' (light|dark)$' })
$n = 0
for ($round = 0; $round -lt 10; $round++) {
    foreach ($h in $ws) { foreach ($cmd in 6, 9, 3, 9) { [void][S]::ShowWindow($h, $cmd); $n++; Start-Sleep -Milliseconds 15 } }
}
Note 'stateChanges' "$n minimize/restore/maximize changes on $($ws.Count) windows"
$c = Check 'placement after state storm' 'WPS g' 20
foreach ($h in Grid) { [void][S]::ShowWindow($h, 6) }
Start-Sleep 2
$left = [S]::CountVisible('WinPinOverlayWnd')
if ($left -gt $baselineOverlays) { Fail "all 50 windows minimized but $left pins still visible (baseline $baselineOverlays)" } else { Info "all minimized: $left visible pins (baseline $baselineOverlays)" }
foreach ($h in Grid) { [void][S]::ShowWindow($h, 9) }
$c = Check 'placement after restoring all' 'WPS g' 20
EndPhase
}

# ---------------------------------------------------------------- 8. z-order storm
if (Want @('zorder-storm')) {
Phase 'zorder-storm'
UnpinAll
$all = @(Grid)
$pinned = @($all | Select-Object -First 5)
foreach ($h in $pinned) { [void](TogglePin $h) }
for ($i = 0; $i -lt 300; $i++) { [S]::ActivateFast($all[$rnd.Next($all.Count)]); Start-Sleep -Milliseconds 20 }
Start-Sleep 1
[H]::MoveMouse(5, $screen.Height - 5)
$v = 0
foreach ($k in 1..3) {
    $z = [S]::ZAudit('WPS g', [ref]$v)
    if ($v -gt 0) { Fail "z-order check $($k): $z" } else { Info "z-order check $($k): $z" }
    Start-Sleep 1
}
$c = Check 'placement' 'WPS g' 10
Shot '40-zorder'
UnpinAll
EndPhase
}

# ---------------------------------------------------------------- 9. window churn
if (Want @('churn')) {
Phase 'churn'
$before = Res
$farmC = Farm churn @('-Seconds', $ChurnSeconds, '-Rate', 8, '-Live', 15)
$snap = @(); $sw = [Diagnostics.Stopwatch]::StartNew()
while (-not $farmC.HasExited -and $sw.Elapsed.TotalSeconds -lt ($ChurnSeconds + 60)) {
    Start-Sleep 10
    $a = [S]::Audit('WPS c'); $snap += "$($a.Ok)/$($a.Windows - $a.Skipped)"
}
Note 'churnAuditsOkPerWindow' ($snap -join ' ')
Note 'windowsCreated' "about $($ChurnSeconds * 8) windows opened and closed"
Start-Sleep 5
$c = Check 'placement after churn' 'WPS ' 15
$after = Res
if ($before -and $after) {
    Note 'leakCheck' ('priv {0:+0.0;-0.0} MB, handles {1:+0;-0}, GDI {2:+0;-0}, USER {3:+0;-0} across the churn' -f (($after[0] - $before[0]) / 1024), ($after[2] - $before[2]), ($after[3] - $before[3]), ($after[4] - $before[4]))
    if (($after[3] - $before[3]) -gt 50 -or ($after[4] - $before[4]) -gt 50) { Fail 'GDI/USER objects grew by more than 50 across the churn' }
}
EndPhase
}

# ---------------------------------------------------------------- 10. real app churn
if (Want @('app-churn')) {
Phase 'app-churn'
foreach ($h in Grid) { [void][S]::ShowWindow($h, 6) }
Start-Sleep 2
$lat = New-Object System.Collections.ArrayList; $misses = @()
$apps = @(
    @{ n = 20; name = 'notepad'; start = { Start-Process notepad.exe -PassThru }; find = { [H]::WaitFind('notepad', $null, $null, 10000) } }
    @{ n = 6; name = 'cmd'; start = { Start-Process cmd.exe -ArgumentList '/k title WPS-console' -PassThru }; find = { [H]::WaitFind($null, 'WPS-console', $null, 10000) } }
    @{ n = 6; name = 'explorer'; start = { Start-Process explorer.exe -ArgumentList 'C:\Windows' -PassThru }; find = { [H]::WaitFind('explorer', $null, 'CabinetWClass', 10000) } }
)
foreach ($app in $apps) {
    for ($i = 0; $i -lt $app.n; $i++) {
        $p = & $app.start
        $h = & $app.find
        if ($h -eq [IntPtr]::Zero) { $misses += "$($app.name) #$i window not found"; continue }
        $sw = [Diagnostics.Stopwatch]::StartNew()
        while ([S]::PinOf($h) -eq [IntPtr]::Zero -and $sw.ElapsedMilliseconds -lt 8000) { Start-Sleep -Milliseconds 50 }
        if ([S]::PinOf($h) -eq [IntPtr]::Zero) {
            $hp = [H]::PinFor($h)
            if ($hp.Right -gt 0) { [void]$lat.Add([int]$sw.ElapsedMilliseconds); Info "$($app.name) #$i pin near but not flush: $hp" }
            else { $misses += "$($app.name) #$i no pin after 8 s" }
        } else { [void]$lat.Add([int]$sw.ElapsedMilliseconds) }
        [H]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
        Start-Sleep -Milliseconds 400
        # Never kill Explorer itself: its folder windows live in the shell process.
        if ([S]::IsWindow($h) -and $app.name -ne 'explorer') { try { Stop-Process -Id ([S]::PidOf($h)) -Force -ErrorAction Stop } catch {} }
    }
}
$sorted = @($lat | Sort-Object)
if ($sorted.Count) { Note 'pinLatencyMs' ('median {0}, max {1}, over {2} app windows' -f $sorted[[int]($sorted.Count / 2)], $sorted[-1], $sorted.Count) }
foreach ($m in $misses) { Fail $m }
Start-Sleep 2
$extra = [S]::CountVisible('WinPinOverlayWnd')
if ($extra -gt $baselineOverlays) { Fail "$extra pins still visible after closing every app (baseline $baselineOverlays)" }
foreach ($h in Grid) { [void][S]::ShowWindow($h, 9) }
$c = Check 'placement after restoring the grid' 'WPS g' 20
EndPhase
}

# ---------------------------------------------------------------- 11. display scale, resolution and theme changes
if (Want @('display')) {
Phase 'display'
$steps = if ($ScaleStep -eq 0) { @(1, 0) } else { @(0, $ScaleStep) }
foreach ($s in $steps) {
    Log "  SetScaleStep($s) -> $([H]::SetScaleStep($s)), DPI now $([H]::PrimaryDpi())"
    Start-Sleep 5
    $c = Check "placement at scale step $s (DPI $([H]::PrimaryDpi()))" 'WPS g' 20
    if (-not $c.ok) {
        Shot "display-scale-step-$s"
        foreach ($h in @(Grid | Where-Object { [S]::TitleOf($_) -match ' tool$' } | Select-Object -First 3)) {
            $want = New-Object S+RECT; $has = [S]::Expected($h, [ref]$want); $pin = PinRect $h
            Info ("  '{0}': window DPI {1}, frame {2}, caption buttons say pin {3}, pin {4}" -f [S]::TitleOf($h), [S]::WindowDpi($h), [S]::Frame($h), $(if ($has) { $want } else { 'n/a' }), $pin)
        }
    }
}
foreach ($res in @(@(1600, 900), @(1920, 1080))) {
    Log "  SetResolution($($res[0])x$($res[1])) -> $([H]::SetResolution($res[0], $res[1]))"
    Start-Sleep 5
    $c = Check "placement at $($res[0])x$($res[1])" 'WPS g' 20
}
$pers = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Themes\Personalize'
if (-not (Test-Path $pers)) { New-Item -Path $pers | Out-Null }
foreach ($k in 1..3) {
    foreach ($light in 0, 1) {
        Set-ItemProperty $pers -Name AppsUseLightTheme -Value $light -Type DWord
        Set-ItemProperty $pers -Name SystemUsesLightTheme -Value $light -Type DWord
        [H]::BroadcastSettingChange('ImmersiveColorSet')
        Start-Sleep -Milliseconds 1500
    }
}
$c = Check 'placement after 6 theme switches' 'WPS g' 20
EndPhase
}

# ---------------------------------------------------------------- 12. an app that stops responding
if (Want @('hung-app')) {
Phase 'hung-app'
$farmH = Farm hang @('-Seconds', 30)
$hh = [IntPtr]::Zero; $sw = [Diagnostics.Stopwatch]::StartNew()
while ($hh -eq [IntPtr]::Zero -and $sw.Elapsed.TotalSeconds -lt 30) { $hh = [H]::Find('powershell', '^WPS hang', $null); Start-Sleep -Milliseconds 200 }
if ($hh -eq [IntPtr]::Zero) { Fail 'hang window not found' }
else {
    [S]::ActivateFast($hh); Start-Sleep 2
    Info ("pin on the window before it hangs: {0}" -f ([S]::PinOf($hh) -ne [IntPtr]::Zero))
    Start-Sleep 3   # now hung
    $maxPing = 0; $ws = @(Grid | Select-Object -First 10); $hungAudits = @()
    for ($i = 0; $i -lt 8; $i++) {
        foreach ($h in $ws) { $r = [S]::Rect($h); [void][S]::SetWindowPos($h, [IntPtr]::Zero, $rnd.Next(0, $screen.Width - $r.W), $rnd.Next(0, $screen.Height - $r.H), 0, 0, 0x15) }
        $p = [S]::PingMs($script:wpid); if ($p -gt $maxPing) { $maxPing = $p }
        Start-Sleep -Milliseconds 1500
        $a = [S]::Audit('WPS g'); $hungAudits += "$($a.Ok)/$($a.Windows - $a.Skipped)"
        if ($a.Ok -lt ($a.Windows - $a.Skipped)) { foreach ($p in $a.Problems) { Log "    audit $($i + 1): $p" } }
    }
    Note 'hungWindowState' ("IsHungAppWindow={0}" -f [S]::IsHungAppWindow($hh))
    Note 'winpinMaxPingMsWhileAppHung' $maxPing
    Note 'gridAuditsWhileAppHung' ($hungAudits -join ' ')
    if ($maxPing -ge 1000) { Fail "WinPin took $maxPing ms to answer while another app was hung" }
    if (($hungAudits | Where-Object { $_ -notmatch '^(\d+)/\1$' }).Count -gt 1) { Fail 'other windows lost correct pins while an app was hung' }
    Shot '50-hung-app'
    $farmH.WaitForExit(60000) | Out-Null
}
Start-Sleep 3
$c = Check 'placement after the hung app recovered and closed' 'WPS ' 15
EndPhase
}

# ---------------------------------------------------------------- 13. Explorer restart
if (Want @('explorer-restart')) {
Phase 'explorer-restart'
TrayPromote; Start-Sleep 3
$names = TrayNames
Info "tray buttons before: $($names -join ' | ')"
$trayBefore = [bool]($names | Where-Object { $_ -like 'WinPin*' })
Note 'trayIconBefore' $trayBefore
Get-Process explorer -ErrorAction SilentlyContinue | Stop-Process -Force
$sw = [Diagnostics.Stopwatch]::StartNew()
while (-not (Get-Process explorer -ErrorAction SilentlyContinue) -and $sw.Elapsed.TotalSeconds -lt 8) { Start-Sleep -Milliseconds 250 }
if (-not (Get-Process explorer -ErrorAction SilentlyContinue)) { Log '  Explorer did not restart by itself; starting it'; Start-Process explorer.exe }
$sw = [Diagnostics.Stopwatch]::StartNew()
while ([H]::WindowsOfClass('Shell_TrayWnd').Count -eq 0 -and $sw.Elapsed.TotalSeconds -lt 30) { Start-Sleep -Milliseconds 250 }
Start-Sleep 8
Note 'winpinAlive' (Alive)
TrayPromote; Start-Sleep 3
$names = TrayNames
Info "tray buttons after: $($names -join ' | ')"
$trayAfter = [bool]($names | Where-Object { $_ -like 'WinPin*' })
Note 'trayIconAfter' $trayAfter
if ($trayBefore -and -not $trayAfter) {
    Fail 'the tray icon did not come back after Explorer restarted'
    # Positive control: a freshly started WinPin must show its icon on the new taskbar.
    Stop-Process -Id $script:wpid -Force; Start-Sleep 1
    $proc = Start-Process -FilePath $Exe -PassThru; $script:wpid = $proc.Id; Start-Sleep 6; TrayPromote; Start-Sleep 3
    Note 'trayIconAfterFreshStart' ([bool](TrayNames | Where-Object { $_ -like 'WinPin*' }))
}
if (-not $trayBefore) { Info 'could not see the tray icon before the restart, so this check is inconclusive' }
foreach ($h in Grid) { [void][S]::ShowWindow($h, 9) }
$c = Check 'placement after Explorer restart' 'WPS g' 20
Shot '60-after-explorer-restart'
EndPhase
}

# ---------------------------------------------------------------- 14. soak: random use
if (Want @('soak')) {
Phase 'soak'
$appProcs = New-Object System.Collections.ArrayList
$counts = [ordered]@{ activate = 0; move = 0; resize = 0; minimize = 0; restore = 0; maximize = 0; pin = 0; pinCovered = 0; pinFailed = 0; appOpen = 0; appClose = 0 }
$minimized = New-Object System.Collections.ArrayList
$audits = @(); $zviol = 0; $nextCheck = 30
$sw = [Diagnostics.Stopwatch]::StartNew()
while ($sw.Elapsed.TotalMinutes -lt $SoakMinutes) {
    if (-not (Alive)) { Fail 'WinPin exited during the soak'; break }
    $grid = @(Grid | Where-Object { -not [S]::IsIconic($_) })
    $roll = $rnd.Next(100)
    if ($grid.Count -eq 0) { $roll = 50 }
    $h = if ($grid.Count) { $grid[$rnd.Next($grid.Count)] } else { [IntPtr]::Zero }
    if ($roll -lt 28) { [S]::ActivateFast($h); $counts.activate++ }
    elseif ($roll -lt 42) {
        if ([S]::IsZoomed($h)) { [void][S]::ShowWindow($h, 9) }
        $r = [S]::Rect($h); [void][S]::SetWindowPos($h, [IntPtr]::Zero, $rnd.Next(0, [Math]::Max(1, $screen.Width - $r.W)), $rnd.Next(0, [Math]::Max(1, $screen.Height - $r.H)), 0, 0, 0x15); $counts.move++
    }
    elseif ($roll -lt 50) {
        if (-not [S]::IsZoomed($h)) { $r = [S]::Rect($h); [void][S]::SetWindowPos($h, [IntPtr]::Zero, 0, 0, $rnd.Next(320, [Math]::Max(321, [Math]::Min(760, $screen.Width - $r.Left))), $rnd.Next(200, [Math]::Max(201, [Math]::Min(480, $screen.Height - $r.Top))), 0x16); $counts.resize++ }
    }
    elseif ($roll -lt 60) {
        if ($minimized.Count -gt 0 -and ($rnd.Next(2) -eq 0 -or $minimized.Count -gt 8)) { $m = $minimized[0]; $minimized.RemoveAt(0); [void][S]::ShowWindow($m, 9); $counts.restore++ }
        elseif ($h -ne [IntPtr]::Zero) { [void][S]::ShowWindow($h, 6); [void]$minimized.Add($h); $counts.minimize++ }
    }
    elseif ($roll -lt 68) {
        if ([S]::TitleOf($h) -match ' (light|dark)$') { if ([S]::IsZoomed($h)) { [void][S]::ShowWindow($h, 9) } else { [void][S]::ShowWindow($h, 3) }; $counts.maximize++ }
    }
    elseif ($roll -lt 84) {
        switch (TogglePin $h) {
            'ok' { $counts.pin++ }
            'covered' { $counts.pinCovered++ }
            default { $counts.pinFailed++; Info "pin click on '$([S]::TitleOf($h))' did not toggle (zoomed=$([S]::IsZoomed($h)))" }
        }
    }
    else {
        if ($appProcs.Count -lt 4 -and $rnd.Next(2) -eq 0) {
            $p = if ($rnd.Next(2) -eq 0) { Start-Process notepad.exe -PassThru } else { Start-Process cmd.exe -ArgumentList '/k title WPS-soak-console' -PassThru }
            [void]$appProcs.Add($p); $counts.appOpen++
        } elseif ($appProcs.Count -gt 0) {
            $p = $appProcs[0]; $appProcs.RemoveAt(0); try { Stop-Process -Id $p.Id -Force -ErrorAction Stop } catch {}; $counts.appClose++
        }
    }
    Start-Sleep -Milliseconds 150
    if ($sw.Elapsed.TotalSeconds -ge $nextCheck) {
        $nextCheck += 30
        [H]::MoveMouse(5, $screen.Height - 5); Start-Sleep -Milliseconds 1500
        $c = Converge 'WPS g' 6
        $audits += ('{0}/{1}{2}' -f $c.audit.Ok, ($c.audit.Windows - $c.audit.Skipped), $(if ($c.ok) { '' } else { '!' }))
        if (-not $c.ok) { Fail ("soak check at {0:F0} s: {1}; {2}" -f $sw.Elapsed.TotalSeconds, $c.text, ($c.audit.Problems -join ' | ')) }
        $v = 0; $z = [S]::ZAudit('WPS g', [ref]$v); if ($v -gt 0) { $zviol += $v; Fail "soak z-order at $([int]$sw.Elapsed.TotalSeconds) s: $z" }
    }
}
Note 'actions' (($counts.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ')
Note 'checksEvery30s' ($audits -join ' ')
foreach ($p in $appProcs) { try { Stop-Process -Id $p.Id -Force -ErrorAction Stop } catch {} }
foreach ($h in Grid) { [void][S]::ShowWindow($h, 9) }
foreach ($h in Grid) { if ([S]::IsTopmost($h)) { [void](TogglePin $h) } }
[H]::MoveMouse(5, $screen.Height - 5)
$c = Check 'placement after the soak' 'WPS g' 20
Shot '70-after-soak'
EndPhase
}

# ---------------------------------------------------------------- 15. teardown and leaks
if (Want @('teardown', 'idle-end')) {
Phase 'teardown'
CloseAll 'WPS '
$farm.WaitForExit(30000) | Out-Null
Start-Sleep 5
$left = [S]::CountVisible('WinPinOverlayWnd'); $borders = [S]::CountVisible('WinPinBorderWnd')
Note 'pinsLeft' "$left visible pins (baseline $baselineOverlays), $borders borders"
if ($left -gt $baselineOverlays -or $borders -gt 0) { Fail 'pins or borders left behind after every window closed' }
$allOverlays = @([S]::ZOrder() | Where-Object { [S]::ClassOf($_) -eq 'WinPinOverlayWnd' }).Count
Note 'overlayWindowsIncludingHidden' $allOverlays
EndPhase

Phase 'idle-end'
Start-Sleep 30
EndPhase
}

}
catch { Log "ERROR: $_ $($_.ScriptStackTrace)"; if ($script:cur) { Fail "script error: $_" } }
finally {
    New-Item -ItemType File -Force $stopFile | Out-Null
    $sampler.WaitForExit(15000) | Out-Null
}

# ---------------------------------------------------------------- crash evidence, report
Set-Content $phaseFile 'report'
$alive = Alive
Log "WinPin alive at the end: $alive"
$crashes = @(Get-WinEvent -FilterHashtable @{ LogName = 'Application'; Id = 1000, 1001, 1002 } -ErrorAction SilentlyContinue |
    Where-Object { $_.Message -match 'WinPin' } | ForEach-Object { "$($_.TimeCreated) id $($_.Id): $(($_.Message -split "`n")[0..3] -join ' ')" })
Log "Application log entries mentioning WinPin (crash/hang): $($crashes.Count)"
foreach ($c in $crashes) { Log "  $c" }
$updLog = Join-Path (Split-Path $Exe) 'winpin-update.log'
if (Test-Path $updLog) { Copy-Item $updLog "$Out\winpin-update.log" }

$summary = [ordered]@{ os = "$($os.Caption) $($os.Version)"; dpiStart = $ScaleStep; version = $version; alive = $alive; crashes = $crashes; phases = $phases }
$summary | ConvertTo-Json -Depth 6 | Set-Content "$Out\report.json" -Encoding UTF8
$md = New-Object System.Text.StringBuilder
[void]$md.AppendLine("# WinPin $version stress test - $($os.Caption) $($os.Version)`n")
[void]$md.AppendLine("WinPin alive at the end: **$alive**. Crash/hang reports: **$($crashes.Count)**.`n")
[void]$md.AppendLine('| phase | result | resources at start | at end | notes |')
[void]$md.AppendLine('|---|---|---|---|---|')
foreach ($p in $phases) {
    $details = @(); foreach ($k in $p.Keys) { if ($k -notin 'name', 'ok', 'start', 'notes', 'res0', 'res1') { $details += "**$k**: $($p[$k])" } }
    $details += @($p['notes'])
    [void]$md.AppendLine("| $($p.name) | $(if ($p.ok) { 'PASS' } else { 'FAIL' }) | $($p.res0) | $($p.res1) | $(($details -join '<br>') -replace '\|', '/') |")
}
[void]$md.AppendLine("`n## Log`n")
foreach ($l in $log) { [void]$md.AppendLine("    $l") }
Set-Content "$Out\report.md" $md.ToString() -Encoding UTF8
Log "Done. Report at $Out\report.md"
