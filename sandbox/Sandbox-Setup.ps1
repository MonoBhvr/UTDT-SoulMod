#Requires -Version 5.1
<#
  Sandbox-Setup.ps1 — runs INSIDE Windows Sandbox (via SoulMod-Test.wsb LogonCommand).
  Stages a writable work tree, runs parity_qa KO flow, exports evidence to C:\Results.
  Host screen is untouched: the game window only ever appears inside the sandbox.
#>
$ErrorActionPreference = 'Stop'
Start-Transcript -Path 'C:\Results\setup.log' -Append

$work     = 'C:\Work'
# parity_qa requires the source root to live under steamapps\common\DELTARUNE
# plus the Steam app manifest. Stage layout mirrors a real Steam library.
$game     = 'C:\steamapps\common\DELTARUNE'
$client   = Join-Path $work 'client'
$repo     = 'C:\Repo'
$upstream = 'C:\Upstream'

Write-Output '[sandbox] staging work tree...'
New-Item -ItemType Directory -Force -Path $work, $game, $client | Out-Null

Write-Output '[sandbox] copying game (read-only mount -> writable)...'
robocopy C:\SteamRoot\common\DELTARUNE $game /E /MT:8 /R:2 /W:2 /NJH /NJS /NDL /NP | Out-Null
Copy-Item -LiteralPath 'C:\SteamRoot\appmanifest_1671210.acf' -Destination 'C:\steamapps\appmanifest_1671210.acf' -Force

Write-Output '[sandbox] copying CURRENT repo tree (tools/mods/shared/tests/process)...'
robocopy (Join-Path $repo 'tools')   (Join-Path $client 'tools')   /E /MT:8 /R:2 /W:2 /NJH /NJS /NDL /NP | Out-Null
robocopy (Join-Path $repo 'mods')    (Join-Path $client 'mods')    /E /MT:8 /R:2 /W:2 /NJH /NJS /NDL /NP | Out-Null
robocopy (Join-Path $repo 'shared')  (Join-Path $client 'shared')  /E /MT:8 /R:2 /W:2 /NJH /NJS /NDL /NP | Out-Null
robocopy (Join-Path $repo 'tests')   (Join-Path $client 'tests')   /E /MT:8 /R:2 /W:2 /NJH /NJS /NDL /NP | Out-Null
robocopy (Join-Path $repo 'process') (Join-Path $client 'process') /E /MT:8 /R:2 /W:2 /NJH /NJS /NDL /NP | Out-Null
robocopy (Join-Path $repo 'converter') (Join-Path $client 'converter') /E /MT:8 /R:2 /W:2 /NJH /NJS /NDL /NP /XD bin obj /NJH /NJS /NDL /NP | Out-Null

# Offline NuGet: host package cache is mounted read-only; point the SDK at it.
$env:NUGET_PACKAGES = 'C:\NugetCache'

$dll      = Join-Path $repo 'runtime\build\SoulMod.Runtime\Release\SoulMod.Runtime.dll'
$hostIdentity = Join-Path $repo 'runtime\build\SoulMod.Runtime\SoulMod.Runtime.build-identity-Release.txt'
if (-not (Test-Path -LiteralPath $dll)) { throw "promoted DLL missing: $dll" }

# Sandbox has no network: installers are pre-staged by the host in sandbox/prereqs.
$prereqs = 'C:\SoulMod-Client\sandbox\prereqs'
Write-Output '[sandbox] installing VC++ redistributable (game/Aurie runtime)...'
$vcr = Join-Path $work 'vc_redist.x64.exe'
Copy-Item -LiteralPath (Join-Path $prereqs 'vc_redist.x64.exe') -Destination $vcr -Force
Start-Process -FilePath $vcr -ArgumentList @('/install', '/quiet', '/norestart') -Wait

# EXE installer hangs in Sandbox (no completion signal); use the ZIP layout instead.
Write-Output '[sandbox] extracting .NET 8 SDK ZIP (parity ExecutionCopyManager seam)...'
$dotnetRoot = Join-Path $work 'dotnet'
Copy-Item -LiteralPath (Join-Path $prereqs 'dotnet-sdk-8.zip') -Destination (Join-Path $work 'dotnet-sdk-8.zip') -Force
Expand-Archive -LiteralPath (Join-Path $work 'dotnet-sdk-8.zip') -DestinationPath $dotnetRoot -Force
$env:DOTNET_ROOT = $dotnetRoot
$env:PATH = "$dotnetRoot;" + $env:PATH
& dotnet --list-sdks | Out-String | Write-Output

# Language comes from the SAVE dir (dr.ini InitLang=1), not the exe dir.
# Fresh sandbox profiles default to English, so the epoch condition never fires.
# Pre-seed with the host's save state (exact fidelity with the proven host proof).
Write-Output '[sandbox] pre-seeding save dir with host language state...'
$saveDir = Join-Path $env:LOCALAPPDATA 'DELTARUNE'
New-Item -ItemType Directory -Force -Path $saveDir | Out-Null
robocopy C:\HostSave $saveDir /E /MT:8 /R:2 /W:2 /NJH /NJS /NDL /NP | Out-Null

# The promoted identity names the HOST binary path; remap to the sandbox path.
# Same bytes, only the mount prefix differs.
Write-Output '[sandbox] remapping promoted identity to sandbox path...'
$identity = Join-Path $work 'build-identity-sandbox.txt'
(Get-Content -LiteralPath $hostIdentity -Raw) -replace '(?m)^binary=.*$', ("binary=$dll") | Out-File -LiteralPath $identity -Encoding utf8 -NoNewline

$parityExit = 99
try {
  Write-Output '[sandbox] running parity_qa (KO)...'
  & (Join-Path $client 'tools\parity_qa.ps1') `
    -InstalledGameRoot $game `
    -RuntimeDllPath $dll `
    -RuntimeBuildIdentityPath $identity `
    -AurieRoot (Join-Path $repo 'scratch\AurieFramework') `
    -KoScenarioScriptPath (Join-Path $client 'tools\generic_ko_en_scenario.ps1') `
    -EnScenarioScriptPath (Join-Path $client 'tools\generic_ko_en_scenario.ps1')
  $parityExit = $LASTEXITCODE
} catch {
  $parityExit = 1
  Write-Output ("[sandbox] parity threw: " + $_.Exception.Message)
} finally {
  Write-Output "[sandbox] parity exit: $parityExit"
  Write-Output '[sandbox] exporting evidence to C:\Results...'
  $stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
  $dest = Join-Path 'C:\Results' "parity-$stamp"
  New-Item -ItemType Directory -Force -Path $dest | Out-Null
  $ev = Join-Path $client '.omo\evidence'
  if (Test-Path -LiteralPath $ev) {
    robocopy $ev $dest /E /MT:8 /R:2 /W:2 /NJH /NJS /NDL /NP | Out-Null
  }
  "PARITY_EXIT=$parityExit" | Out-File (Join-Path $dest 'parity-exit.txt') -Encoding utf8
  Write-Output "[sandbox] done. Evidence at $dest"
}
Stop-Transcript
