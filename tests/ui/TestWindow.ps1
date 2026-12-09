# Opens one throwaway test window of a given kind and runs its message loop until closed.
# Windows PowerShell 5.1:  powershell.exe -NoProfile -File TestWindow.ps1 -Kind light -Title "..."
param(
    [ValidateSet('light', 'dark', 'dialog', 'toolwindow', 'nomax', 'wpf', 'blocker', 'unaware', 'maximized')]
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
