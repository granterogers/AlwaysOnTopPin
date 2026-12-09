# Installs (or reinstalls) the latest WinPin for the current user and starts it.
#
#   irm https://github.com/granterogers/AlwaysOnTopPin/releases/latest/download/install.ps1 | iex
#
# - Downloads WinPin.exe from the latest GitHub release and checks its SHA-256.
# - Installs to %LOCALAPPDATA%\Programs\WinPin (no admin rights needed) and keeps any existing
#   exclusion list there.
# - Turns on "Run at Startup" (tray menu toggles it), then starts WinPin.
# - WinPin then keeps itself up to date (checks every 15 minutes, installs silently).
#
# Optional environment variables: WINPIN_INSTALL_DIR (install folder), WINPIN_NO_STARTUP=1
# (don't add the startup entry), WINPIN_INSTALL_BASE (download base URL; used by tests).

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
[Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12

$base = if ($env:WINPIN_INSTALL_BASE) { $env:WINPIN_INSTALL_BASE.TrimEnd('/') } else { 'https://github.com/granterogers/AlwaysOnTopPin/releases/latest/download' }
$dir = if ($env:WINPIN_INSTALL_DIR) { $env:WINPIN_INSTALL_DIR } else { Join-Path $env:LOCALAPPDATA 'Programs\WinPin' }
$exe = Join-Path $dir 'WinPin.exe'

Write-Host "Downloading WinPin..."
$tmp = Join-Path ([IO.Path]::GetTempPath()) ("winpin-" + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $tmp | Out-Null
try {
    $newExe = Join-Path $tmp 'WinPin.exe'
    Invoke-WebRequest -UseBasicParsing -Uri "$base/WinPin.exe" -OutFile $newExe
    $sums = (Invoke-WebRequest -UseBasicParsing -Uri "$base/WinPin.exe.sha256").Content
    if ($sums -is [byte[]]) { $sums = [Text.Encoding]::ASCII.GetString($sums) }
    $expected = ([string]$sums).Trim().Split(' ')[0].ToLowerInvariant()
    $actual = (Get-FileHash -Algorithm SHA256 -Path $newExe).Hash.ToLowerInvariant()
    if ($expected -notmatch '^[0-9a-f]{64}$' -or $actual -ne $expected) {
        throw "Checksum mismatch for WinPin.exe (expected $expected, got $actual). Nothing was installed."
    }

    # Stop a running copy (pinned windows stay pinned) and wait for it to exit.
    $running = Get-Process -Name WinPin -ErrorAction SilentlyContinue
    if ($running) {
        $running | Stop-Process -Force
        $running | Wait-Process -Timeout 10 -ErrorAction SilentlyContinue
    }

    New-Item -ItemType Directory -Path $dir -Force | Out-Null
    Move-Item -Path $newExe -Destination $exe -Force
    Remove-Item -Path "$exe.old", "$exe.new" -Force -ErrorAction SilentlyContinue
    Unblock-File -Path $exe -ErrorAction SilentlyContinue
} finally {
    Remove-Item -Path $tmp -Recurse -Force -ErrorAction SilentlyContinue
}

if ($env:WINPIN_NO_STARTUP -ne '1') {
    $run = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
    if (-not (Test-Path $run)) { New-Item -Path $run | Out-Null } # never -Force: it would wipe the key
    Set-ItemProperty -Path $run -Name 'WinPin' -Value "`"$exe`""
}

Start-Process -FilePath $exe -WorkingDirectory $dir
$version = (Get-Item $exe).VersionInfo.ProductVersion
Write-Host "WinPin $version is installed in $dir and running (look for the pin in the tray)."
Write-Host "It updates itself automatically."
