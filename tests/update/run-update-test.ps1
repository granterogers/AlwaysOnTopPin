# End-to-end test of WinPin's self-updater and install script, for a throwaway Windows VM
# (.github/workflows/update-test.yml). Never run this on a desktop you care about: it kills
# every WinPin process, installs to %LOCALAPPDATA%\Programs\WinPin and edits the HKCU Run key.
#
#   -Old  : test build (WINPIN_UPDATE_TEST=ON) with an older version, e.g. 0.9.0
#   -New  : test build with the current version (what the fake release serves)
#   -Prod : the real release build
#   -Out  : folder for logs and report.md
param(
    [Parameter(Mandatory)] [string]$Old,
    [Parameter(Mandatory)] [string]$New,
    [Parameter(Mandatory)] [string]$Prod,
    [Parameter(Mandatory)] [string]$Out
)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
New-Item -ItemType Directory -Force -Path $Out | Out-Null
$Out = (Resolve-Path $Out).Path
$work = Join-Path $Out 'work'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$results = New-Object System.Collections.ArrayList
$logLines = New-Object System.Collections.ArrayList
function Log($m) { $line = "[{0:HH:mm:ss}] {1}" -f (Get-Date), $m; Write-Host $line; [void]$logLines.Add($line) }
function Check($scenario, $what, [bool]$ok, $detail = '') {
    [void]$results.Add([pscustomobject]@{ Scenario = $scenario; Check = $what; Ok = $ok; Detail = $detail })
    Log ("  {0} {1} {2}" -f ($(if ($ok) { 'PASS' } else { 'FAIL' })), $what, $detail)
}
# Runs an install command in a child Windows PowerShell; its stderr must not abort this script.
function Install($url) {
    $eap = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        & powershell.exe -NoProfile -Command "irm $url | iex" 2>&1 | ForEach-Object { Log "  | $_" }
        return $LASTEXITCODE
    } finally { $ErrorActionPreference = $eap }
}
function Version($path) { if (Test-Path $path) { (Get-Item $path).VersionInfo.ProductVersion } else { '' } }
function Sha($path) { (Get-FileHash -Algorithm SHA256 $path).Hash.ToLowerInvariant() }
function StopAll {
    Get-Process -Name WinPin -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
    Start-Sleep -Milliseconds 800
}
function WinPinProcs { @(Get-Process -Name WinPin -ErrorAction SilentlyContinue) }
function WaitUntil([scriptblock]$cond, [int]$timeoutSec) {
    $sw = [Diagnostics.Stopwatch]::StartNew()
    while ($sw.Elapsed.TotalSeconds -lt $timeoutSec) {
        try { if (& $cond) { return $true } } catch { } # files can be mid-swap
        Start-Sleep -Milliseconds 500
    }
    try { return [bool](& $cond) } catch { return $false }
}
# WinPin writes nothing next to its exe; its update activity goes to the opt-in trace, kept
# outside the folder so the test can also check the folder holds WinPin.exe alone.
function TracePath($exe) { Join-Path $work ("trace-{0}.log" -f (Split-Path (Split-Path $exe) -Leaf)) }
function OnlyExe($dir) { $n = @(Get-ChildItem -LiteralPath $dir -Force | ForEach-Object Name); return (($n -join ',') -eq 'WinPin.exe') }
function StartWinPin($exe, [hashtable]$envs) {
    $envs = $envs.Clone(); $envs.WINPIN_TRACE = TracePath $exe
    $saved = @{}
    foreach ($k in $envs.Keys) { $saved[$k] = [Environment]::GetEnvironmentVariable($k); [Environment]::SetEnvironmentVariable($k, $envs[$k]) }
    try { return Start-Process -FilePath $exe -WorkingDirectory (Split-Path $exe) -PassThru }
    finally { foreach ($k in $envs.Keys) { [Environment]::SetEnvironmentVariable($k, $saved[$k]) } }
}
function Stage($name, $src) {
    $d = Join-Path $work $name
    New-Item -ItemType Directory -Force -Path $d | Out-Null
    Copy-Item $src (Join-Path $d 'WinPin.exe') -Force
    return (Join-Path $d 'WinPin.exe')
}
function SaveLog($scenario, $exe) {
    $l = TracePath $exe
    if (Test-Path $l) { Copy-Item $l (Join-Path $Out "$scenario-update.log") -Force; return (Get-Content $l -Raw) }
    return ''
}

$newVersion = Version $New
$oldVersion = Version $Old
Log "Old test build: $oldVersion, new test build: $newVersion, release build: $(Version $Prod)"

# ---------- fake release server ----------
$port = 8765
$root = "http://127.0.0.1:$port"
$srv = Join-Path $Out 'srv'
foreach ($d in 'api', 'dl', 'dlbad') { New-Item -ItemType Directory -Force -Path (Join-Path $srv $d) | Out-Null }
Copy-Item $New (Join-Path $srv 'dl\WinPin.exe')
Copy-Item $New (Join-Path $srv 'dlbad\WinPin.exe')
$installScript = Join-Path $PSScriptRoot '..\..\scripts\install.ps1'
Copy-Item $installScript (Join-Path $srv 'dl\install.ps1')
Copy-Item $installScript (Join-Path $srv 'dlbad\install.ps1')
$newHash = Sha $New
Set-Content -Path (Join-Path $srv 'dl\WinPin.exe.sha256') -Value "$newHash  WinPin.exe" -Encoding ascii -NoNewline
Set-Content -Path (Join-Path $srv 'dlbad\WinPin.exe.sha256') -Value (('0' * 64) + '  WinPin.exe') -Encoding ascii -NoNewline

function ReleaseJson($digest, [bool]$withChecksumAsset) {
    $assets = @(@{ name = 'WinPin.exe'; browser_download_url = "$root/dl/WinPin.exe" })
    if ($digest) { $assets[0].digest = "sha256:$digest" }
    if ($withChecksumAsset) { $assets += @{ name = 'WinPin.exe.sha256'; browser_download_url = "$root/dl/WinPin.exe.sha256" } }
    @{ tag_name = "v$newVersion"; name = "WinPin v$newVersion"; body = "Test release with `"quotes`", \\ and unicode: caf$([char]0xE9)"; assets = $assets } | ConvertTo-Json -Depth 5
}
$utf8 = New-Object Text.UTF8Encoding $false # no BOM, like GitHub
[IO.File]::WriteAllText((Join-Path $srv 'api\latest.json'), (ReleaseJson $newHash $true), $utf8)
[IO.File]::WriteAllText((Join-Path $srv 'api\badhash.json'), (ReleaseJson ('0' * 64) $false), $utf8)
[IO.File]::WriteAllText((Join-Path $srv 'api\nodigest.json'), (ReleaseJson $null $true), $utf8)

$server = Start-Job -ArgumentList $srv, "$root/" -ScriptBlock {
    param($srv, $prefix)
    $l = New-Object Net.HttpListener
    $l.Prefixes.Add($prefix)
    $l.Start()
    while ($true) {
        $c = $l.GetContext()
        $rel = $c.Request.Url.AbsolutePath.TrimStart('/') -replace '/', '\'
        $p = Join-Path $srv $rel
        Add-Content -Path (Join-Path $srv 'requests.log') -Value ("{0:HH:mm:ss} {1} {2}" -f (Get-Date), $c.Request.HttpMethod, $c.Request.Url.AbsolutePath)
        if ($rel -and (Test-Path $p -PathType Leaf)) {
            $b = [IO.File]::ReadAllBytes($p)
            $c.Response.ContentLength64 = $b.Length
            $c.Response.OutputStream.Write($b, 0, $b.Length)
        } else {
            $c.Response.StatusCode = 404
        }
        $c.Response.Close()
    }
}
$up = WaitUntil { try { (Invoke-WebRequest -UseBasicParsing "$root/api/latest.json").StatusCode -eq 200 } catch { $false } } 20
Check 'setup' 'fake release server is up' $up

$fast = @{ WINPIN_UPDATE_FIRST_MS = '2000'; WINPIN_UPDATE_INTERVAL_MS = '600000' }
function With($url) { $h = $fast.Clone(); $h.WINPIN_UPDATE_URL = $url; return $h }

try {
    # ---------- A: background update from the latest release ----------
    Log '=== A: old version updates itself in the background'
    StopAll
    $exe = Stage 'A' $Old
    $p = StartWinPin $exe (With "$root/api/latest.json")
    $updated = WaitUntil { (Version $exe) -eq $newVersion -and $p.HasExited -and ((WinPinProcs | Where-Object { $_.Path -eq $exe }).Count -eq 1) } 60
    Check 'A' "exe replaced by v$newVersion and restarted" $updated "file v$(Version $exe), old pid exited=$($p.HasExited)"
    Check 'A' 'installed file matches the release hash' ((Sha $exe) -eq $newHash)
    $cleaned = WaitUntil { -not (Test-Path "$exe.old") -and -not (Test-Path "$exe.new") } 30
    Check 'A' 'old exe cleaned up' $cleaned
    Check 'A' 'exactly one WinPin running' ((WinPinProcs).Count -eq 1) "count=$((WinPinProcs).Count)"
    Start-Sleep 4 # the new instance's own first check: must find itself up to date
    $log = SaveLog 'A' $exe
    Check 'A' 'log: installed and restarted' ($log -match "installed v$([regex]::Escape($newVersion))" -and $log -match 'started after update')
    Check 'A' 'new instance does not update again' ($log -match 'up to date' -and (WinPinProcs).Count -eq 1)
    Check 'A' 'folder holds WinPin.exe alone' (OnlyExe (Split-Path $exe)) ((Get-ChildItem (Split-Path $exe) -Force | ForEach-Object Name) -join ', ')

    # ---------- B: tampered download is refused ----------
    Log '=== B: download that fails SHA-256 verification is not installed'
    StopAll
    $exe = Stage 'B' $Old
    $p = StartWinPin $exe (With "$root/api/badhash.json")
    $logged = WaitUntil { (SaveLog 'B' $exe) -match 'failed verification' } 30
    Check 'B' 'verification failure logged' $logged
    Check 'B' 'old version still in place and running' ((Version $exe) -eq $oldVersion -and -not $p.HasExited)
    Check 'B' 'no partial download left behind' (-not (Test-Path "$exe.new"))

    # ---------- C: checksum-file fallback when the API has no digest ----------
    Log '=== C: release without an API digest is verified with WinPin.exe.sha256'
    StopAll
    $exe = Stage 'C' $Old
    # What versions before 2.1.1 left behind: an update log, and an exclusion list with no entries.
    Set-Content (Join-Path (Split-Path $exe) 'winpin-update.log') 'old log'
    Set-Content (Join-Path (Split-Path $exe) 'winpin.exclude.txt') "# WinPin exclusion list`r`n# Lines starting with # are comments."
    $p = StartWinPin $exe (With "$root/api/nodigest.json")
    $updated = WaitUntil { (Version $exe) -eq $newVersion -and $p.HasExited -and ((WinPinProcs | Where-Object { $_.Path -eq $exe }).Count -eq 1) } 60
    Check 'C' "updated to v$newVersion via the checksum asset" $updated
    $clean = WaitUntil { OnlyExe (Split-Path $exe) } 15
    Check 'C' 'old update log and empty exclusion list removed' $clean ((Get-ChildItem (Split-Path $exe) -Force | ForEach-Object Name) -join ', ')
    [void](SaveLog 'C' $exe)

    # ---------- D: already up to date ----------
    Log '=== D: current version stays put'
    StopAll
    $exe = Stage 'D' $New
    $excl = Join-Path (Split-Path $exe) 'winpin.exclude.txt'
    Set-Content $excl "# mine`r`nnotepad.exe"
    $p = StartWinPin $exe (With "$root/api/latest.json")
    $logged = WaitUntil { (SaveLog 'D' $exe) -match 'up to date' } 30
    Check 'D' 'reports up to date and keeps running' ($logged -and -not $p.HasExited)
    Check 'D' 'an exclusion list with entries is kept' ((Test-Path $excl) -and ((Get-Content $excl -Raw) -match 'notepad\.exe'))

    # ---------- E: single instance ----------
    Log '=== E: a second copy exits immediately'
    $exe2 = Stage 'E' $New
    $p2 = StartWinPin $exe2 @{}
    $exited = WaitUntil { $p2.HasExited } 10
    Check 'E' 'second copy exited' $exited
    Check 'E' 'first copy still running' (-not $p.HasExited -and (WinPinProcs).Count -eq 1)

    # ---------- F: the real GitHub API (HTTPS, redirects to the asset host, real digest) ----------
    Log '=== F: old version updates from the real latest GitHub release'
    StopAll
    $api = Invoke-RestMethod -UseBasicParsing -Headers @{ 'User-Agent' = 'winpin-update-test' } 'https://api.github.com/repos/granterogers/AlwaysOnTopPin/releases/latest'
    $asset = $api.assets | Where-Object name -eq 'WinPin.exe' | Select-Object -First 1
    $realHash = if ($asset.digest) { $asset.digest -replace '^sha256:', '' } else { '' }
    Log "  latest real release: $($api.tag_name), digest $realHash"
    $exe = Stage 'F' $Old
    $p = StartWinPin $exe (With 'https://api.github.com/repos/granterogers/AlwaysOnTopPin/releases/latest')
    $updated = WaitUntil { $p.HasExited -and (Test-Path $exe) -and ((Sha $exe) -eq $realHash) } 90
    Check 'F' "replaced by the real $($api.tag_name) WinPin.exe (hash matches GitHub's digest)" $updated "file hash $(if (Test-Path $exe) { Sha $exe })"
    $running = WaitUntil { (WinPinProcs | Where-Object { $_.Path -eq $exe }).Count -eq 1 } 15
    Check 'F' 'downloaded version is running' $running
    [void](SaveLog 'F' $exe)

    # ---------- G: release build talks to GitHub for real ----------
    Log '=== G: release build checks GitHub on its own schedule (first check after 60 s)'
    StopAll
    $exe = Stage 'G' $Prod
    $requestsBefore = @(Get-Content (Join-Path $srv 'requests.log')).Count
    $p = StartWinPin $exe @{ WINPIN_UPDATE_URL = "$root/api/latest.json"; WINPIN_UPDATE_FIRST_MS = '1000' } # must be ignored
    $logged = WaitUntil { (SaveLog 'G' $exe) -match 'check' } 100
    $log = SaveLog 'G' $exe
    $requestsAfter = @(Get-Content (Join-Path $srv 'requests.log')).Count
    Check 'G' 'release build ignores the test overrides' ($requestsAfter -eq $requestsBefore)
    Check 'G' 'release build reached GitHub and is up to date' ($logged -and $log -match 'check: up to date' -and -not $p.HasExited) (($log -split "`n" | Select-Object -Last 2) -join ' ')

    # ---------- H: install script (irm | iex) ----------
    Log '=== H: one-line install'
    StopAll
    $installDir = Join-Path $env:LOCALAPPDATA 'Programs\WinPin'
    $installed = Join-Path $installDir 'WinPin.exe'
    $env:WINPIN_INSTALL_BASE = "$root/dl"
    $code = Install "$root/dl/install.ps1"
    Check 'H' 'install command succeeded' ($code -eq 0)
    Check 'H' 'installed to %LOCALAPPDATA%\Programs\WinPin' ((Test-Path $installed) -and (Sha $installed) -eq $newHash)
    $runValue = (Get-ItemProperty 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run' -Name WinPin -ErrorAction SilentlyContinue).WinPin
    Check 'H' 'Run at Startup entry points at the installed exe' ($runValue -eq "`"$installed`"") $runValue
    $running = WaitUntil { (WinPinProcs | Where-Object { $_.Path -eq $installed }).Count -eq 1 } 10
    Check 'H' 'WinPin started from the install folder' $running
    Start-Sleep 3
    Check 'H' 'install folder holds WinPin.exe alone' (OnlyExe $installDir) ((Get-ChildItem $installDir -Force | ForEach-Object Name) -join ', ')

    Log '=== H2: running the install command again replaces the running copy'
    $code = Install "$root/dl/install.ps1"
    $one = WaitUntil { (WinPinProcs).Count -eq 1 -and (WinPinProcs)[0].Path -eq $installed } 10
    Check 'H2' 'reinstall succeeded, one copy running' ($code -eq 0 -and $one)

    Log '=== H3: a download with the wrong checksum is not installed'
    $before = Sha $installed
    $env:WINPIN_INSTALL_BASE = "$root/dlbad"
    $code = Install "$root/dlbad/install.ps1"
    Check 'H3' 'install refused' ($code -ne 0)
    Check 'H3' 'installed exe untouched' ((Sha $installed) -eq $before)
    Remove-Item Env:\WINPIN_INSTALL_BASE
} finally {
    StopAll
    Stop-Job $server -ErrorAction SilentlyContinue
    Remove-Job $server -Force -ErrorAction SilentlyContinue
    Copy-Item (Join-Path $srv 'requests.log') (Join-Path $Out 'server-requests.log') -ErrorAction SilentlyContinue
}

$failed = @($results | Where-Object { -not $_.Ok })
$md = @("# WinPin updater test", '', "Old $oldVersion -> new $newVersion; release build $(Version $Prod)", '',
        '| scenario | check | result | detail |', '|---|---|---|---|')
foreach ($r in $results) { $md += "| $($r.Scenario) | $($r.Check) | $(if ($r.Ok) { 'PASS' } else { '**FAIL**' }) | $($r.Detail -replace '\|', '/') |" }
$md += ''; $md += '## Log'; $md += ''; $md += ($logLines | ForEach-Object { "    $_" })
Set-Content -Path (Join-Path $Out 'report.md') -Value ($md -join "`n") -Encoding utf8
Log ("{0} checks, {1} failed" -f $results.Count, $failed.Count)
if ($failed.Count -gt 0) { exit 1 }
