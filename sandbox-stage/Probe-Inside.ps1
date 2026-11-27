# Runs INSIDE the sandbox: VC++ prereq, menu probe, export evidence. No host impact.
$ErrorActionPreference = 'Stop'
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$work = Join-Path 'C:\Results' ("probe-" + $stamp)
New-Item -ItemType Directory -Path $work -Force | Out-Null
Start-Transcript -LiteralPath (Join-Path $work 'probe-inside.log') -Force | Out-Null
try {
    Write-Output '[probe] installing VC++ redist...'
    Start-Process -FilePath 'C:\Stage\vc_redist.x64.exe' -ArgumentList '/install','/quiet','/norestart' -Wait
    Write-Output '[probe] preflight...'
    'exe_exists=' + (Test-Path -LiteralPath 'C:\Stage\game\DELTARUNE.exe') | Out-File (Join-Path $work 'probe-stdout.log') -Encoding utf8
    'probe_bytes=' + (Get-Item -LiteralPath 'C:\Stage\probe-tmp.ps1').Length | Out-File (Join-Path $work 'probe-stdout.log') -Encoding utf8 -Append
    Write-Output '[probe] running menu probe...'
    $global:LASTEXITCODE = 0
    try {
        $shots = Join-Path $work 'shots'
        & powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -File 'C:\Stage\probe-tmp.ps1' 'C:\Stage\game\DELTARUNE.exe' $shots *>&1 | Out-String -Width 1000 | Out-File (Join-Path $work 'probe-stdout.log') -Encoding utf8 -Append
        'child_exit=' + $global:LASTEXITCODE | Out-File (Join-Path $work 'probe-stdout.log') -Encoding utf8 -Append
    } catch {
        'child_threw=' + $_.Exception.Message | Out-File (Join-Path $work 'probe-stdout.log') -Encoding utf8 -Append
    }
    Write-Output '[probe] exporting...'
    # (shots land directly in $work\shots; nothing to copy)
    foreach ($log in @('SoulMod.Runtime.log','aurie.log','YYToolkit.log')) {
        foreach ($root in @('C:\Stage\game','C:\Stage\game\mods\aurie')) {
            $src = Join-Path $root $log
            if (Test-Path -LiteralPath $src -PathType Leaf) { Copy-Item -LiteralPath $src -Destination (Join-Path $work $log) -Force }
        }
    }
    Get-ChildItem -LiteralPath ([Environment]::GetFolderPath('LocalApplicationData')) -Directory -Filter 'DELTARUNE*' | ForEach-Object {
        $d = Join-Path $work 'save-profile'
        New-Item -ItemType Directory -Path $d -Force | Out-Null
        Copy-Item -Path (Join-Path $_.FullName '*') -Destination $d -Recurse -Force
    }
    Write-Output ("[probe] done: " + $work)
} finally { try { Stop-Transcript | Out-Null } catch { } }
