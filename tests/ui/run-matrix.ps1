# WinPin cross-app UI matrix. Run in a throwaway Windows session (Windows Sandbox or a CI VM),
# never on a desktop someone is using: it moves the mouse, clicks and opens/closes apps.
#
#   powershell.exe -NoProfile -ExecutionPolicy Bypass -File tests\ui\run-matrix.ps1 -Exe build\WinPin.exe -Out out
#
# Produces <Out>\report.md, <Out>\report.json and PNG screenshots (title bars are zoomed 2x,
# nearest-neighbour, so individual pixels are visible).
param(
    [Parameter(Mandatory)] [string]$Exe,
    [Parameter(Mandatory)] [string]$Out,
    [int]$ScaleStep = 0,          # 0 = 100% on the CI VM; 1 = 125%; 2 = 150%
    [string]$Only = '',           # optional regex over scenario names
    [string]$Probe = '',          # optional WinPinProbe.exe: dumps what WinPin's locator sees
    [ValidateSet('light', 'dark', 'accent', 'contrast')]
    [string]$Theme = 'light'      # Windows appearance to test under (applied before anything starts)
)

$ErrorActionPreference = 'Continue'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
New-Item -ItemType Directory -Force -Path $Out | Out-Null
$Out = (Resolve-Path $Out).Path
$Exe = (Resolve-Path $Exe).Path
if ($Probe -and (Test-Path $Probe)) { $Probe = (Resolve-Path $Probe).Path } else { $Probe = '' }
function Probe($h, $file) {
    if (-not $Probe) { return $null }
    $txt = & $Probe ('{0:X}' -f $h.ToInt64()) 2>&1 | Out-String
    Set-Content -Path $file -Value $txt -Encoding UTF8
    return ($txt -split "`n" | Where-Object { $_ -match '^(locate|pin|frame|hit) ' }) -join ' | '
}

Add-Type -AssemblyName System.Drawing, System.Windows.Forms, UIAutomationClient, UIAutomationTypes, WindowsBase
Add-Type -TypeDefinition (Get-Content -Raw "$here\Harness.cs") -ReferencedAssemblies System.Drawing, System.Windows.Forms, UIAutomationClient, UIAutomationTypes, WindowsBase
[H]::PerMonitorAware()

$results = New-Object System.Collections.ArrayList
$log = New-Object System.Collections.ArrayList
function Log($m) { $line = "[{0:HH:mm:ss}] {1}" -f (Get-Date), $m; Write-Host $line; [void]$log.Add($line) }

# ---------------------------------------------------------------- display setup
Log "Display modes: $([H]::ListModes())"
$rc = [H]::SetResolution(1920, 1080); Log "SetResolution(1920x1080) -> $rc"
Start-Sleep 2
if ($ScaleStep -ne 0) { Log "SetScaleStep($ScaleStep) -> $([H]::SetScaleStep($ScaleStep))"; Start-Sleep 3 }
$screen = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
Log "Primary screen $($screen.Width)x$($screen.Height), DPI $([H]::PrimaryDpi())"
$os = Get-CimInstance Win32_OperatingSystem
Log "OS: $($os.Caption) $($os.Version)"
Log ("Icon fonts: Segoe Fluent Icons={0}, Segoe MDL2 Assets={1}" -f (Test-Path "$env:WINDIR\Fonts\SegoeIcons.ttf"), (Test-Path "$env:WINDIR\Fonts\segmdl2.ttf"))

# ---------------------------------------------------------------- theme
$pers = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Themes\Personalize'
$dwmKey = 'HKCU:\Software\Microsoft\Windows\DWM'
foreach ($k in $pers, $dwmKey) { if (-not (Test-Path $k)) { New-Item -Path $k | Out-Null } }
switch ($Theme) {
    'dark' {
        # System + apps dark mode (Explorer, browsers and Win11 title bars follow it).
        Set-ItemProperty $pers -Name AppsUseLightTheme -Value 0 -Type DWord
        Set-ItemProperty $pers -Name SystemUsesLightTheme -Value 0 -Type DWord
    }
    'accent' {
        # "Show accent colour on title bars and window borders", with a strong accent (ABGR).
        Set-ItemProperty $dwmKey -Name ColorPrevalence -Value 1 -Type DWord
        # The default Windows blue (#0078D4): the hardest case for the blue pinned glyph.
        Set-ItemProperty $dwmKey -Name AccentColor -Value ([int32]-2852864) -Type DWord            # ABGR 0xFFD47800
        Set-ItemProperty $dwmKey -Name ColorizationColor -Value ([int32]-1006602028) -Type DWord      # ARGB 0xC40078D4
        Set-ItemProperty $dwmKey -Name ColorizationAfterglow -Value ([int32]-1006602028) -Type DWord
    }
    'contrast' {
        Log "SetHighContrast -> $([H]::SetHighContrast($true, 'High Contrast Black'))"
    }
}
if ($Theme -ne 'light') {
    [H]::BroadcastSettingChange('ImmersiveColorSet')
    [H]::BroadcastSettingChange('WindowsThemeElement')
    Start-Sleep 4
}
Log "Theme: $Theme"

Log "Minimized $([H]::ClearDesktop()) pre-existing windows"
Start-Sleep 1
# Desktop baseline screenshot, before anything is launched.
[H]::Shot(0, 0, $screen.Width, $screen.Height, "$Out\00-desktop.png", 1)

# ---------------------------------------------------------------- start WinPin
$winpin = Start-Process -FilePath $Exe -PassThru
Start-Sleep 2
Log "WinPin pid $($winpin.Id), alive=$(-not $winpin.HasExited)"

$tmp = Join-Path $env:TEMP "winpin-ui"; New-Item -ItemType Directory -Force $tmp | Out-Null
$page = "$tmp\page.html"
Set-Content $page '<html><head><title>WinPin test page</title></head><body style="font:20px Segoe UI;margin:40px">WinPin browser test page</body></html>'

function TestWin($kind, $title) {
    Start-Process powershell.exe -ArgumentList @('-NoProfile', '-WindowStyle', 'Hidden', '-ExecutionPolicy', 'Bypass', '-File', "`"$here\TestWindow.ps1`"", '-Kind', $kind, '-Title', "`"$title`"") -PassThru
}

$edge = "${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe"
$chrome = "$env:ProgramFiles\Google\Chrome\Application\chrome.exe"
$firefox = "$env:ProgramFiles\Mozilla Firefox\firefox.exe"
$code = "$env:ProgramFiles\Microsoft VS Code\Code.exe"
$browserArgs = @('--no-first-run', '--no-default-browser-check', '--disable-sync', '--new-window')

# name, launch {}, find {} -> hwnd
$scenarios = @(
    @{ Name = 'winforms-light';  Launch = { TestWin light 'WinPin light' };          Find = { [H]::WaitFind('powershell', 'WinPin light', $null, 20000) } }
    @{ Name = 'winforms-longtitle'; Launch = { TestWin light ('WinPin long title ' + ('- lorem ipsum dolor sit amet ' * 8)) }; Find = { [H]::WaitFind('powershell', 'WinPin long title', $null, 20000) } }
    @{ Name = 'winforms-dark';   Launch = { TestWin dark 'WinPin dark' };            Find = { [H]::WaitFind('powershell', 'WinPin dark', $null, 20000) } }
    @{ Name = 'winforms-unaware';Launch = { TestWin unaware 'WinPin unaware' };      Find = { [H]::WaitFind('powershell', 'WinPin unaware', $null, 20000) } }
    @{ Name = 'dialog-closeonly';Launch = { TestWin dialog 'WinPin dialog' };        Find = { [H]::WaitFind('powershell', 'WinPin dialog', $null, 20000) } }
    @{ Name = 'toolwindow';      Launch = { TestWin toolwindow 'WinPin toolwindow' };Find = { [H]::WaitFind('powershell', 'WinPin toolwindow', $null, 20000) } }
    @{ Name = 'nomaximize';      Launch = { TestWin nomax 'WinPin nomax' };          Find = { [H]::WaitFind('powershell', 'WinPin nomax', $null, 20000) } }
    @{ Name = 'wpf';             Launch = { TestWin wpf 'WinPin wpf' };              Find = { [H]::WaitFind('powershell', 'WinPin wpf', $null, 30000) } }
    @{ Name = 'notepad';         Launch = { Start-Process notepad.exe -PassThru };   Find = { [H]::WaitFind('notepad', $null, $null, 15000) } }
    @{ Name = 'cmd-console';     Launch = { Start-Process cmd.exe -ArgumentList '/k title WinPin console' -WindowStyle Normal -PassThru }; Find = { [H]::WaitFind($null, 'WinPin console', $null, 15000) } }
    @{ Name = 'explorer';        Launch = { Start-Process explorer.exe -ArgumentList 'C:\Windows\Fonts' -PassThru }; Find = { [H]::WaitFind('explorer', $null, 'CabinetWClass', 15000) } }
    @{ Name = 'regedit';         Launch = { Start-Process regedit.exe -PassThru };   Find = { [H]::WaitFind('regedit', $null, $null, 15000) } }
    @{ Name = 'taskmgr';         Launch = { Start-Process taskmgr.exe -PassThru };   Find = { [H]::WaitFind('Taskmgr', $null, $null, 15000) } }
    @{ Name = 'edge';            Launch = { Start-Process $edge -ArgumentList ($browserArgs + @("--user-data-dir=$tmp\edge", $page)) -PassThru }; Find = { [H]::WaitFind('msedge', 'WinPin test page', $null, 40000) } }
    @{ Name = 'chrome';          Launch = { Start-Process $chrome -ArgumentList ($browserArgs + @("--user-data-dir=$tmp\chrome", $page)) -PassThru }; Find = { [H]::WaitFind('chrome', 'WinPin test page', $null, 40000) } }
    @{ Name = 'firefox';         Launch = { Start-Process $firefox -ArgumentList @('-no-remote', '-profile', "$tmp\ff", '-new-window', $page) -PassThru }; Find = { [H]::WaitFind('firefox', 'WinPin test page', $null, 40000) } }
    @{ Name = 'vscode';          Launch = { Start-Process $code -ArgumentList @("--user-data-dir=$tmp\code", '--extensions-dir', "$tmp\codeext", '--disable-workspace-trust', '--new-window', $page) -PassThru }; Find = { [H]::WaitFind('Code', $null, $null, 40000) }; Prep = { param($h) Start-Sleep 5; [H]::Activate($h); [H]::Key(0x1B); Start-Sleep -Milliseconds 400; [H]::Key(0x1B); Start-Sleep 2 } }
    @{ Name = 'web-captionhost'; Launch = { TestWin webhost 'WinPin webhost' };     Find = { [H]::WaitFind('powershell', 'WinPin webhost', $null, 20000) } }
    @{ Name = 'web-uiabuttons';  Launch = { TestWin webuia 'WinPin webuia' };       Find = { [H]::WaitFind('powershell', 'WinPin webuia', $null, 20000) } }
    @{ Name = 'web-drawnbuttons'; Launch = { TestWin webdrawn 'WinPin webdrawn' };  Find = { [H]::WaitFind('powershell', 'WinPin webdrawn', $null, 20000) } }
    @{ Name = 'terminal';        Launch = { Start-Process wt.exe -ArgumentList @('--title', 'WinPin terminal') -PassThru }; Find = { [H]::WaitFind('WindowsTerminal', $null, $null, 20000) } }
)

# A neutral foreground window used to make targets inactive and as the "other window" in
# overlap tests.
TestWin blocker 'WinPin blocker' | Out-Null
$blocker = [H]::WaitFind('powershell', 'WinPin blocker', $null, 20000)
[H]::Place($blocker, 1100, 650, 700, 380)

function Settle() { Start-Sleep -Milliseconds 900 }
function Center($r) { return @{ X = [int](($r.Left + $r.Right) / 2); Y = [int](($r.Top + $r.Bottom) / 2) } }
function TitleShot($h, $path, $extraLeft = 330) {
    $f = [H]::Frame($h)
    $x = [Math]::Max(0, $f.Right - $extraLeft); $y = [Math]::Max(0, $f.Top - 8)
    $w = [Math]::Min($screen.Width - $x, $f.Right - $x + 8); $hh = 64
    [H]::Shot($x, $y, $w, $hh, $path, 2)
}
function Measure-Pin($h, $tag) {
    $f = [H]::Frame($h)
    $pin = [H]::PinFor($h)
    $uiaMin = [H]::UiaMinimize($h)
    $m = [ordered]@{
        tag = $tag
        frame = "$f"; zoomed = [H]::IsZoomed($h); dpi = [H]::GetDpiForWindow($h)
        pin = "$pin"; pinW = $pin.Right - $pin.Left; pinH = $pin.Bottom - $pin.Top
        uiaMin = "$uiaMin"
        gapPinToMin = if ($uiaMin.Right -gt 0 -and $pin.Right -gt 0) { $uiaMin.Left - $pin.Right } else { $null }
        topDelta = if ($uiaMin.Right -gt 0 -and $pin.Right -gt 0) { $pin.Top - $uiaMin.Top } else { $null }
        heightDelta = if ($uiaMin.Right -gt 0 -and $pin.Right -gt 0) { ($pin.Bottom - $pin.Top) - ($uiaMin.Bottom - $uiaMin.Top) } else { $null }
        titleBarInfo = [H]::TitleBarInfo($h)
        dwmCaptionButtons = [H]::CaptionButtonBounds($h)
        pinInk = if ($pin.Right -gt 0) { [H]::InkBox($pin, 40) } else { $null }
        minInk = if ($uiaMin.Right -gt 0) { [H]::InkBox($uiaMin, 40) } else { $null }
        # What the app itself says is under the pin: CAPTION = empty title bar, CLIENT = one of its controls.
        pinCenterHit = if ($pin.Right -gt 0) { [H]::HitAt($h, [int](($pin.Left + $pin.Right) / 2), [int](($pin.Top + $pin.Bottom) / 2)) } else { $null }
        pinBgPixel = if ($pin.Right -gt 0) { [H]::Pixel($pin.Left + 2, $pin.Top + 2) } else { $null }
        pinCenterScreen = if ($pin.Right -gt 0) { [H]::Pixel([int](($pin.Left + $pin.Right) / 2), [int](($pin.Top + $pin.Bottom) / 2)) } else { $null }
        pinCenterGdi = if ($pin.Right -gt 0) { [H]::GdiPixel([int](($pin.Left + $pin.Right) / 2), [int](($pin.Top + $pin.Bottom) / 2)) } else { $null }
    }
    $midY = if ($uiaMin.Right -gt 0) { [int](($uiaMin.Top + $uiaMin.Bottom) / 2) } else { $f.Top + 15 }
    $m.hitRow = [H]::HitTestRow($h, $midY, 300)
    return $m
}

$idx = 0
foreach ($s in $scenarios) {
    $idx++
    if ($Only -and $s.Name -notmatch $Only) { continue }
    $name = "{0:D2}-{1}" -f $idx, $s.Name
    Log "=== $name"
    $r = [ordered]@{ name = $s.Name; ok = $false; notes = @() }
    $h = [IntPtr]::Zero
    try {
        $proc = & $s.Launch
        $h = & $s.Find
        if ($h -eq [IntPtr]::Zero) { $r.notes += 'window not found'; Log "window not found. Visible windows:`n$([H]::ListTopLevel())"; continue }
        if ($s.Prep) { & $s.Prep $h }
        $r.class = [H]::ClassOf($h); $r.title = [H]::TitleOf($h)
        $r.style = '0x{0:X}' -f [H]::Style($h); $r.exstyle = '0x{0:X}' -f [H]::ExStyle($h)
        Start-Sleep 1
        [H]::Place($h, 120, 120, 900, 560); [H]::Activate($h); Settle
        if (-not [H]::IsForeground($h)) { [H]::Activate($h); Settle }
        $r.foreground = [H]::IsForeground($h)
        [H]::MoveMouse(10, $screen.Height - 300); Settle
        # WinPin re-checks a window's layout 1 s and 3 s after it appears or changes size.
        Start-Sleep -Milliseconds 2500

        $r.normal = Measure-Pin $h 'normal'
        $r.UiaButtons = [H]::UiaButtons($h, 80, 400)
        $r.probe = Probe $h "$Out\$name-probe.txt"
        TitleShot $h "$Out\$name-a-unpinned.png"

        $pin = [H]::PinFor($h)
        if ($pin.Right -le 0) {
            # Distinguish "slow to appear" from "never appears".
            $sw = [Diagnostics.Stopwatch]::StartNew()
            while ($pin.Right -le 0 -and $sw.ElapsedMilliseconds -lt 10000) { Start-Sleep -Milliseconds 250; $pin = [H]::PinFor($h) }
            if ($pin.Right -gt 0) {
                $r.notes += "pin appeared late (+$($sw.ElapsedMilliseconds) ms)"
                Log "pin appeared late. Visible windows:`n$([H]::ListTopLevel())"
                $r.normal = Measure-Pin $h 'normal'
                TitleShot $h "$Out\$name-a-unpinned.png"
            } else {
                Log "no pin. Visible windows:`n$([H]::ListTopLevel())"
            }
        }
        if ($pin.Right -le 0) { $r.notes += 'no pin overlay found' }
        else {
            $c = Center $pin
            [H]::MoveMouse($c.X, $c.Y); Start-Sleep -Milliseconds 500
            TitleShot $h "$Out\$name-b-hover.png"
            # Native minimize hover for comparison.
            $um = [H]::UiaMinimize($h)
            if ($um.Right -gt 0) { $mc = Center $um; [H]::MoveMouse($mc.X, $mc.Y); Start-Sleep -Milliseconds 600; TitleShot $h "$Out\$name-c-nativehover.png" }

            $before = [H]::IsTopmost($h)
            [H]::Click($c.X, $c.Y); Start-Sleep -Milliseconds 600
            $after1 = [H]::IsTopmost($h)
            [H]::MoveMouse(10, $screen.Height - 300); Settle
            TitleShot $h "$Out\$name-d-pinned.png"
            $f = [H]::Frame($h)
            [H]::Shot([Math]::Max(0, $f.Left - 12), [Math]::Max(0, $f.Top - 12), [Math]::Min($screen.Width, $f.Right - $f.Left + 24), [Math]::Min($screen.Height, $f.Bottom - $f.Top + 24), "$Out\$name-e-pinned-window.png", 1)
            $r.pinned = Measure-Pin $h 'pinned'
            $c = Center ([H]::PinFor($h))
            [H]::Click($c.X, $c.Y); Start-Sleep -Milliseconds 600
            $after2 = [H]::IsTopmost($h)
            $r.toggle = "before=$before afterClick1=$after1 afterClick2=$after2"
            $r.toggleOk = (-not $before) -and $after1 -and (-not $after2)

            # Inactive: put the blocker in front (not overlapping the title bar).
            [H]::MoveMouse(10, $screen.Height - 300)
            [H]::Activate($blocker); Settle
            TitleShot $h "$Out\$name-f-inactive.png"
            $r.inactive = Measure-Pin $h 'inactive'

            # Maximized.
            [H]::Activate($h); [H]::ShowWindow($h, 3) | Out-Null; Start-Sleep 1; Settle; Start-Sleep -Milliseconds 2500
            $r.maximized = Measure-Pin $h 'maximized'
            $r.probeMax = Probe $h "$Out\$name-probe-max.txt"
            TitleShot $h "$Out\$name-g-maximized.png"
            [H]::ShowWindow($h, 9) | Out-Null; Start-Sleep 1
            [H]::Place($h, 120, 120, 900, 560); Settle
        }
        $r.ok = $true
    } catch {
        $r.notes += "error: $_"; Log "error: $_"
    } finally {
        [void]$results.Add($r)
        if ($h -and $h -ne [IntPtr]::Zero) {
            [H]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null  # WM_CLOSE
            Start-Sleep 1
            if ([H]::IsWindow($h)) { try { Stop-Process -Id ([H]::PidOf($h)) -Force } catch {} }
        }
        Start-Sleep 1
    }
}

# ---------------------------------------------------------------- whole-desktop scenarios
if (-not $Only -or 'overlap' -match $Only) {
    Log '=== overlap (pin of a covered window must not float over the covering window)'
    TestWin light 'WinPin covered' | Out-Null
    $a = [H]::WaitFind('powershell', 'WinPin covered', $null, 20000)
    [H]::Place($a, 100, 100, 800, 500); [H]::Activate($a); Settle
    [H]::Place($blocker, 500, 60, 600, 400); [H]::Activate($blocker); Settle
    [H]::MoveMouse(10, $screen.Height - 300); Settle
    [H]::Shot(60, 20, 1100, 560, "$Out\90-overlap-covered.png", 1)
    $p = [H]::PinFor($a); $ph = [H]::PinHwndFor($a)
    $wfp = New-Object H+POINT; $wfp.X = [int](($p.Left + $p.Right) / 2); $wfp.Y = [int](($p.Top + $p.Bottom) / 2)
    $hit = [H]::WindowFromPoint($wfp)
    $o = [ordered]@{ name = 'overlap'; coveredPin = "$p"; windowAtPinCenter = [H]::ClassOf($hit) + ' / ' + [H]::TitleOf($hit)
        ok = ($hit -ne $ph) }
    # Now bring the covered window forward: its pin must reappear on top of it.
    [H]::Activate($a); Settle
    [H]::Shot(60, 20, 1100, 560, "$Out\91-overlap-front.png", 1)
    $hit2 = [H]::WindowFromPoint($wfp)
    $o.afterActivate = [H]::ClassOf($hit2)
    $o.ok2 = ([H]::ClassOf($hit2) -eq 'WinPinOverlayWnd')
    [void]$results.Add($o)
    [H]::PostMessage($a, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
    Start-Sleep 1
}

if (-not $Only -or 'twomax' -match $Only) {
    Log '=== two maximized windows (second one opens maximized over the first)'
    $np = Start-Process notepad.exe -PassThru
    $a = [H]::WaitFind('notepad', $null, $null, 15000)
    [H]::Activate($a); [H]::ShowWindow($a, 3) | Out-Null; Settle
    TestWin maximized 'WinPin second maximized' | Out-Null
    $b = [H]::WaitFind('powershell', 'WinPin second maximized', $null, 20000)
    Settle; Settle
    $pa = [H]::PinFor($a); $pb = [H]::PinFor($b)
    [H]::Shot($screen.Width - 400, 0, 400, 70, "$Out\93-twomax-second.png", 2)
    # Both maximized windows sit at the same place, so count pins at the top-right corner.
    $atCorner = @([H]::WindowsOfClass('WinPinOverlayWnd') | Where-Object { $rr = New-Object H+RECT; [void][H]::GetWindowRect($_, [ref]$rr); $rr.Top -le 2 -and $rr.Right -gt ($screen.Width - 300) }).Count
    [void]$results.Add([ordered]@{ name = 'two-maximized'; secondZoomed = [H]::IsZoomed($b); pinsAtCorner = $atCorner; ok = ($atCorner -ge 2) })
    foreach ($w in @($a, $b)) { [H]::PostMessage($w, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null }
    Start-Sleep 1
    try { Stop-Process -Id $np.Id -Force } catch {}
}

if (-not $Only -or 'minimize' -match $Only) {
    Log '=== minimize/restore'
    TestWin light 'WinPin minrestore' | Out-Null
    $a = [H]::WaitFind('powershell', 'WinPin minrestore', $null, 20000)
    [H]::Place($a, 100, 100, 800, 500); [H]::Activate($a); Settle
    $n0 = [H]::OverlayCount('WinPinOverlayWnd')
    [H]::ShowWindow($a, 6) | Out-Null; Settle
    $n1 = [H]::OverlayCount('WinPinOverlayWnd')
    [H]::ShowWindow($a, 9) | Out-Null; Settle
    $n2 = [H]::OverlayCount('WinPinOverlayWnd')
    $p = [H]::PinFor($a)
    [void]$results.Add([ordered]@{ name = 'minimize-restore'; visibleOverlays = "$n0 -> minimized $n1 -> restored $n2"; pinAfterRestore = "$p"; ok = ($n1 -eq $n0 - 1 -and $n2 -eq $n0 -and $p.Right -gt 0) })
    [H]::PostMessage($a, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
    Start-Sleep 1
}

if ((-not $Only -or 'fullscreen' -match $Only) -and (Test-Path $edge)) {
    Log '=== browser fullscreen (F11): no pin should float over full-screen content'
    $proc = Start-Process $edge -ArgumentList ($browserArgs + @("--user-data-dir=$tmp\edge2", $page)) -PassThru
    $h = [H]::WaitFind('msedge', 'WinPin test page', $null, 40000)
    if ($h -ne [IntPtr]::Zero) {
        [H]::Activate($h); Settle
        [H]::Key(0x7A); Start-Sleep 2; Settle
        [H]::Shot($screen.Width - 400, 0, 400, 80, "$Out\92-fullscreen-topright.png", 2)
        $p = [H]::PinFor($h)
        [void]$results.Add([ordered]@{ name = 'fullscreen'; style = ('0x{0:X}' -f [H]::Style($h)); frame = "$([H]::Frame($h))"; pin = "$p"; ok = ($p.Right -le 0) })
        [H]::Key(0x7A); Start-Sleep 1
        try { Stop-Process -Id ([H]::PidOf($h)) -Force } catch {}
    }
}

# Resource check: WinPin should be idle when nothing changes.
$wp = Get-Process -Id $winpin.Id -ErrorAction SilentlyContinue
if ($wp) {
    $cpu0 = $wp.TotalProcessorTime.TotalMilliseconds; Start-Sleep 5; $wp.Refresh()
    $cpu1 = $wp.TotalProcessorTime.TotalMilliseconds
    [void]$results.Add([ordered]@{ name = 'idle-cpu'; cpuMsPer5s = [int]($cpu1 - $cpu0); workingSetMB = [int]($wp.WorkingSet64 / 1MB); handles = $wp.HandleCount; ok = $true })
    Log "WinPin idle CPU over 5 s: $([int]($cpu1 - $cpu0)) ms, WS $([int]($wp.WorkingSet64/1MB)) MB"
} else {
    [void]$results.Add([ordered]@{ name = 'winpin-alive'; ok = $false; notes = 'WinPin exited during the run' })
}

[H]::Shot(0, 0, $screen.Width, $screen.Height, "$Out\99-desktop-end.png", 1)
try { Stop-Process -Id $winpin.Id -Force } catch {}

# ---------------------------------------------------------------- report
$results | ConvertTo-Json -Depth 6 | Set-Content "$Out\report.json" -Encoding UTF8
$md = New-Object System.Text.StringBuilder
[void]$md.AppendLine("# WinPin UI matrix - $($os.Caption) $($os.Version) - DPI $([H]::PrimaryDpi())`n")
[void]$md.AppendLine('| scenario | ok | toggle | pin | uia min | gap | dTop | dH | max: gap/dTop/dH | notes |')
[void]$md.AppendLine('|---|---|---|---|---|---|---|---|---|---|')
foreach ($r in $results) {
    $n = $r.normal; $mx = $r.maximized
    $maxs = if ($mx) { "$($mx.gapPinToMin)/$($mx.topDelta)/$($mx.heightDelta)" } else { '' }
    [void]$md.AppendLine("| $($r.name) | $($r.ok) | $($r.toggleOk) | $($n.pin) | $($n.uiaMin) | $($n.gapPinToMin) | $($n.topDelta) | $($n.heightDelta) | $maxs | $(($r.notes -join '; ')) |")
}
[void]$md.AppendLine("`n## Log`n")
foreach ($l in $log) { [void]$md.AppendLine("    $l") }
Set-Content "$Out\report.md" $md.ToString() -Encoding UTF8
Log "Done. Report at $Out\report.md"
