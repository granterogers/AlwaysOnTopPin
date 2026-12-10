# Samples WinPin's resource use and responsiveness every -IntervalMs until -StopFile exists.
# Writes CSV: t (s), phase (read from -PhaseFile), cpu (% of one core), privMB, wsMB, handles,
# gdi, user, threads, overlays, borders, pingMs (WM_NULL round trip to WinPin's main window).
param(
    [Parameter(Mandatory)] [int]$TargetPid,
    [Parameter(Mandatory)] [string]$Csv,
    [Parameter(Mandatory)] [string]$PhaseFile,
    [Parameter(Mandatory)] [string]$StopFile,
    [int]$IntervalMs = 500
)
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
Add-Type -TypeDefinition (Get-Content -Raw "$here\Stress.cs")
't,phase,cpu,privMB,wsMB,handles,gdi,user,threads,overlays,borders,pingMs' | Set-Content $Csv -Encoding ASCII
$sw = [Diagnostics.Stopwatch]::StartNew()
$lastCpu = $null; $lastT = 0.0
while (-not (Test-Path $StopFile)) {
    $t = $sw.Elapsed.TotalSeconds
    $phase = if (Test-Path $PhaseFile) { (Get-Content $PhaseFile -Raw).Trim() } else { '' }
    $r = [S]::Resources($TargetPid)
    if ($null -eq $r) {
        # WinPin was restarted (the click diagnostic does that): follow the new copy.
        $np = Get-Process WinPin -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($np) { $TargetPid = $np.Id; $lastCpu = $null; $r = [S]::Resources($TargetPid) }
    }
    if ($null -eq $r) {
        ('{0:F1},{1},dead,,,,,,,,,' -f $t, $phase) | Add-Content $Csv -Encoding ASCII
    } else {
        $cpu = if ($null -ne $lastCpu -and $t -gt $lastT) { ($r[6] - $lastCpu) / (($t - $lastT) * 1000) * 100 } else { 0 }
        $lastCpu = $r[6]; $lastT = $t
        $ping = [S]::PingMs($TargetPid)
        ('{0:F1},{1},{2:F1},{3:F1},{4:F1},{5},{6},{7},{8},{9},{10},{11}' -f $t, $phase, $cpu, ($r[0] / 1024), ($r[1] / 1024), $r[2], $r[3], $r[4], $r[5],
            [S]::CountVisible('WinPinOverlayWnd'), [S]::CountVisible('WinPinBorderWnd'), $ping) | Add-Content $Csv -Encoding ASCII
    }
    $spent = $sw.Elapsed.TotalSeconds - $t
    $wait = [int]($IntervalMs - $spent * 1000); if ($wait -gt 10) { Start-Sleep -Milliseconds $wait }
}
