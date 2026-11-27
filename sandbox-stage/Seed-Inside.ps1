# Runs INSIDE the sandbox: seed true_config.ini LANG=ja, boot, wait, kill, export.
$ErrorActionPreference = 'Stop'
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$work = Join-Path 'C:\Results' ("seed-" + $stamp)
New-Item -ItemType Directory -Path $work -Force | Out-Null
Start-Transcript -LiteralPath (Join-Path $work 'seed-inside.log') -Force | Out-Null
try {
    $save = Join-Path ([Environment]::GetFolderPath('LocalApplicationData')) 'DELTARUNE'
    New-Item -ItemType Directory -Path $save -Force | Out-Null
    $ini = "[LANG]`r`nLANG=`"ja`"`r`n"
    [System.IO.File]::WriteAllText((Join-Path $save 'true_config.ini'), $ini, [Text.UTF8Encoding]::new($false))
    Write-Output '[seed] true_config.ini written (no BOM, CRLF)'
    $exe = 'C:\Stage\game\DELTARUNE.exe'
    $game = Start-Process -FilePath $exe -WorkingDirectory (Split-Path -Parent $exe) -PassThru
    Write-Output ("[seed] game started pid=" + $game.Id)
    Start-Sleep -Seconds 90
    $game.Refresh()
    Write-Output ("[seed] exited_early=" + $game.HasExited)
    foreach ($p in @(Get-Process DELTARUNE -ErrorAction SilentlyContinue)) {
        try { Stop-Process -Id $p.Id -Force } catch { }
    }
    Start-Sleep -Seconds 3
    $rtlog = 'C:\Stage\game\mods\aurie\SoulMod.Runtime.log'
    if (Test-Path -LiteralPath $rtlog) {
        Copy-Item -LiteralPath $rtlog -Destination (Join-Path $work 'SoulMod.Runtime.log') -Force
        $hits = @(Select-String -LiteralPath $rtlog -Pattern 'epoch applied' -SimpleMatch).Count
        $restarts = @(Select-String -LiteralPath $rtlog -Pattern 'restart requested' -SimpleMatch).Count
        'epoch_applied=' + $hits + ' restart_requested=' + $restarts | Out-File (Join-Path $work 'verdict.txt') -Encoding utf8
        Write-Output ("[seed] epoch_applied=" + $hits + " restart_requested=" + $restarts)
    } else { Write-Output '[seed] NO_RUNTIME_LOG'; 'NO_RUNTIME_LOG' | Out-File (Join-Path $work 'verdict.txt') -Encoding utf8 }
    foreach ($f in @(Get-ChildItem -LiteralPath $save -File)) {
        Copy-Item -LiteralPath $f.FullName -Destination (Join-Path $work ("save-" + $f.Name)) -Force
    }
    Write-Output ("[seed] done: " + $work)
} finally { try { Stop-Transcript | Out-Null } catch { } }
