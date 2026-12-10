# Records the README demo of WinPin on a throwaway CI VM (never on a desktop in use: it changes
# the wallpaper, theme and display scale, and drives the mouse).
#
#   powershell.exe -NoProfile -ExecutionPolicy Bypass -File tests\demo\record-demo.ps1 -Exe build\WinPin.exe -Out demo-out
#
# Output: frames\f*.png + frames.csv (cursor per frame; drawn in afterwards), and stills.
param(
    [Parameter(Mandatory)] [string]$Exe,
    [Parameter(Mandatory)] [string]$Out,
    [int]$ScaleStep = 1
)
$ErrorActionPreference = 'Continue'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
New-Item -ItemType Directory -Force -Path $Out | Out-Null
$Out = (Resolve-Path $Out).Path
$Exe = (Resolve-Path $Exe).Path
$refs = @('System.Drawing', 'System.Windows.Forms', 'UIAutomationClient', 'UIAutomationTypes', 'WindowsBase')
Add-Type -AssemblyName $refs
Add-Type -TypeDefinition (Get-Content -Raw "$here\..\ui\Harness.cs") -ReferencedAssemblies $refs
Add-Type -TypeDefinition (Get-Content -Raw "$here\Recorder.cs") -ReferencedAssemblies System.Drawing
[H]::PerMonitorAware()
function Log($m) { Write-Host ("[{0:HH:mm:ss}] {1}" -f (Get-Date), $m) }

# ------------------------------------------------------------------ desktop
[H]::SetResolution(1920, 1080) | Out-Null; Start-Sleep 2
if ($ScaleStep -ne 0) { [H]::SetScaleStep($ScaleStep) | Out-Null; Start-Sleep 3 }
$screen = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
Log "Screen $($screen.Width)x$($screen.Height) DPI $([H]::PrimaryDpi())"

$tmp = Join-Path $env:TEMP 'winpin-demo'; New-Item -ItemType Directory -Force $tmp | Out-Null

# A soft gradient wallpaper, no desktop icons.
Add-Type -TypeDefinition @'
using System; using System.Drawing; using System.Drawing.Drawing2D; using System.Runtime.InteropServices;
public static class Wall {
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern bool SystemParametersInfo(uint a, uint p, string v, uint f);
    public static void Make(string path, int w, int h, bool dark) {
        using (var bmp = new Bitmap(w, h))
        using (var g = Graphics.FromImage(bmp)) {
            Color a = dark ? Color.FromArgb(20, 24, 48) : Color.FromArgb(198, 214, 255);
            Color b = dark ? Color.FromArgb(58, 30, 86) : Color.FromArgb(255, 214, 232);
            using (var br = new LinearGradientBrush(new Rectangle(0, 0, w, h), a, b, 35f)) g.FillRectangle(br, 0, 0, w, h);
            // Two large soft blobs for depth.
            foreach (var spec in new[] { new { X = 0.22, Y = 0.30, R = 0.55, C = dark ? Color.FromArgb(70, 60, 120, 255) : Color.FromArgb(90, 120, 170, 255) },
                                         new { X = 0.85, Y = 0.85, R = 0.60, C = dark ? Color.FromArgb(60, 200, 80, 160) : Color.FromArgb(80, 255, 170, 120) } }) {
                int r = (int)(spec.R * w), cx = (int)(spec.X * w), cy = (int)(spec.Y * h);
                using (var path2 = new GraphicsPath()) {
                    path2.AddEllipse(cx - r, cy - r, 2 * r, 2 * r);
                    using (var pg = new PathGradientBrush(path2)) {
                        pg.CenterColor = spec.C; pg.SurroundColors = new[] { Color.FromArgb(0, spec.C) };
                        g.FillPath(pg, path2);
                    }
                }
            }
            bmp.Save(path, System.Drawing.Imaging.ImageFormat.Png);
        }
        SystemParametersInfo(0x0014, 0, path, 3); // SPI_SETDESKWALLPAPER, update ini + broadcast
    }
}
'@ -ReferencedAssemblies System.Drawing

$adv = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced'
Set-ItemProperty $adv -Name HideIcons -Value 1 -Type DWord
Set-ItemProperty $adv -Name TaskbarAl -Value 1 -Type DWord -ErrorAction SilentlyContinue
Stop-Process -Name explorer -Force; Start-Sleep 4
if (-not (Get-Process explorer -ErrorAction SilentlyContinue)) { Start-Process explorer.exe; Start-Sleep 4 }
[Wall]::Make("$tmp\wall-light.png", $screen.Width, $screen.Height, $false)
[H]::ClearDesktop() | Out-Null; Start-Sleep 1

$pers = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Themes\Personalize'
if (-not (Test-Path $pers)) { New-Item -Path $pers | Out-Null }
function SetTheme($dark) {
    $v = if ($dark) { 0 } else { 1 }
    Set-ItemProperty $pers -Name AppsUseLightTheme -Value $v -Type DWord
    Set-ItemProperty $pers -Name SystemUsesLightTheme -Value $v -Type DWord
    [H]::BroadcastSettingChange('ImmersiveColorSet'); [H]::BroadcastSettingChange('WindowsThemeElement')
    [Wall]::Make("$tmp\wall-$(if ($dark) {'dark'} else {'light'}).png", $screen.Width, $screen.Height, $dark)
    Start-Sleep 4
}
SetTheme $false

# ------------------------------------------------------------------ apps
$page = "$tmp\article.html"
Copy-Item "$here\article.html" $page
$notes = "$tmp\Meeting notes.txt"
Set-Content $notes -Encoding UTF8 -Value @"
Weekly sync

- Ship the onboarding flow by Friday
- Review the pricing page copy
- Book the offsite venue
- Follow up with design on icons

Questions
- Who owns the release notes?
- Do we need a beta flag?
"@

$winpin = Start-Process -FilePath $Exe -PassThru
Start-Sleep 2
$edgeExe = "${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe"
Start-Process $edgeExe -ArgumentList @('--no-first-run', '--no-default-browser-check', '--disable-sync', '--new-window',
    '--disable-features=msEdgeSidebarV2,msHubApps,msUndersideButton,EdgeCollections,msEdgeWelcomePage',
    "--user-data-dir=$tmp\edge", $page) | Out-Null
$edge = [H]::WaitFind('msedge', 'Field notes', $null, 60000)
Start-Process notepad.exe -ArgumentList "`"$notes`"" | Out-Null
$np = [H]::WaitFind('notepad', 'Meeting notes', $null, 20000)
Log "edge=$edge notepad=$np"
if ($edge -eq [IntPtr]::Zero -or $np -eq [IntPtr]::Zero) { Log "Windows:`n$([H]::ListTopLevel())" }

# Physical pixels at 125 %.
$cropX = 100; $cropY = 30; $cropW = 1680; $cropH = 940
function Stage() {
    [H]::Place($edge, 150, 80, 1180, 820); [H]::Activate($edge); Start-Sleep -Milliseconds 600
    [H]::Place($np, 1060, 360, 660, 480); [H]::Activate($np); Start-Sleep 2
    [H]::MoveMouse(1500, 960); Start-Sleep 3
}
Stage

function Center($r) { return @([int](($r.Left + $r.Right) / 2), [int](($r.Top + $r.Bottom) / 2)) }
$pin = [H]::PinFor($np); Log "notepad pin $pin"
$pc = Center $pin

# ------------------------------------------------------------------ the recording
[Rec]::Start($cropX, $cropY, $cropW, $cropH, 40, "$Out\frames")
Start-Sleep -Milliseconds 900
[Rec]::Glide($pc[0] - 6, $pc[1] + 4, 1100); Start-Sleep -Milliseconds 700           # hover the pin
[Rec]::Click(); Start-Sleep -Milliseconds 900                                       # pin Notepad
Log "notepad topmost after click: $([H]::IsTopmost($np))"
[Rec]::Glide(560, 520, 1000); Start-Sleep -Milliseconds 250
[Rec]::Click(); Start-Sleep -Milliseconds 500                                       # click into Edge: Notepad stays on top
[Rec]::Wheel(4, 140); Start-Sleep -Milliseconds 600
$ef = [H]::Frame($edge)
[Rec]::Glide($ef.Left + 420, $ef.Top + 22, 900); Start-Sleep -Milliseconds 200
[Rec]::Drag(140, 40, 900); Start-Sleep -Milliseconds 700                            # move Edge underneath
$pin = [H]::PinFor($np); $pc = Center $pin
[Rec]::Glide($pc[0] - 6, $pc[1] + 4, 1000); Start-Sleep -Milliseconds 500
[Rec]::Click(); Start-Sleep -Milliseconds 900                                       # unpin
Log "notepad topmost after second click: $([H]::IsTopmost($np))"
[Rec]::Glide(600, 600, 900); Start-Sleep -Milliseconds 250
[Rec]::Click(); Start-Sleep -Milliseconds 1200                                      # Edge covers Notepad again
[Rec]::Wheel(-4, 140); Start-Sleep -Milliseconds 400
[Rec]::Glide(1500, 960, 900); Start-Sleep -Milliseconds 600
[Rec]::Stop("$Out\frames.csv")
Log "frames: $((Get-ChildItem "$Out\frames").Count)"

# ------------------------------------------------------------------ stills
function Stills($tag) {
    Stage
    [H]::Activate($np); Start-Sleep 1
    $pin = [H]::PinFor($np); $pc = Center $pin
    [H]::Click($pc[0], $pc[1]); Start-Sleep 1
    [H]::Click(560, 520); Start-Sleep 1
    [H]::MoveMouse(1500, 960); Start-Sleep 2
    [Rec]::Still($cropX, $cropY, $cropW, $cropH, "$Out\still-$tag.png")
    $f = [H]::Frame($np); $pin = [H]::PinFor($np)
    [Rec]::Still($f.Right - 420, $f.Top - 10, 430, 90, "$Out\titlebar-$tag-pinned.png")
    [H]::MoveMouse($pc[0], $pc[1]); Start-Sleep 1
    [Rec]::Still($f.Right - 420, $f.Top - 10, 430, 90, "$Out\titlebar-$tag-pinned-hover.png")
    [H]::Click($pc[0], $pc[1]); Start-Sleep 1
    [H]::MoveMouse(1500, 960); Start-Sleep 1
    [Rec]::Still($f.Right - 420, $f.Top - 10, 430, 90, "$Out\titlebar-$tag-unpinned.png")
    [H]::MoveMouse($pc[0], $pc[1]); Start-Sleep 1
    [Rec]::Still($f.Right - 420, $f.Top - 10, 430, 90, "$Out\titlebar-$tag-hover.png")
    [H]::MoveMouse(1500, 960); Start-Sleep 1
}
Stills 'light'
SetTheme $true
Start-Sleep 3
Stills 'dark'

# The glyphs WinPin draws, for artwork.
foreach ($f in @(@{ N = 'Segoe Fluent Icons'; T = 'fluent' }, @{ N = 'Segoe MDL2 Assets'; T = 'mdl2' })) {
    [Rec]::Glyph([char]0xE718, $f.N, 256, [System.Drawing.Color]::Black, "$Out\glyph-$($f.T)-pin.png")
    [Rec]::Glyph([char]0xE840, $f.N, 256, [System.Drawing.Color]::Black, "$Out\glyph-$($f.T)-pinned.png")
}
[H]::Shot(0, 0, $screen.Width, $screen.Height, "$Out\desktop.png", 1)
Stop-Process -Id $winpin.Id -Force -ErrorAction SilentlyContinue
