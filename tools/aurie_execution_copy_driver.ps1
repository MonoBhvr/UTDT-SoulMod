[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][string] $ExecutablePath,
    [Parameter(Mandatory = $true)][string] $ExecutionRoot,
    [Parameter(Mandatory = $true)][string] $ModulePath,
    [Parameter(Mandatory = $true)][string] $ScreenshotPath,
    [Parameter(Mandatory = $true)][string] $ScenarioEvidencePath,
    [Parameter(Mandatory = $true)][ValidateSet('KO', 'EN')][string] $Scenario,
    [Parameter(Mandatory = $true)][string] $AutomationScriptPath,
    [string] $LanguageConfigurationPath,
    [string] $AurieRoot,
    [ValidateRange(5, 600)][int] $TimeoutSeconds = 180,
    [Int64] $DeadlineTicks
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

Import-Module (Join-Path $PSScriptRoot 'parity_harness.psm1') -Force
$patcher = $null
$exe = $null
$aurieCore = $null
$beforeHash = $null
$prepatchBackup = $null
$process = $null
$automationProcess = $null
$script:DriverStageLogPath = $null

function Fail([string] $Code, [string] $Message) {
    throw [InvalidOperationException]::new("ERROR[$Code] $Message")
}

function New-MonotonicDeadline([int] $Seconds) {
    return [Int64]([Diagnostics.Stopwatch]::GetTimestamp() + ([Diagnostics.Stopwatch]::Frequency * [Int64]$Seconds))
}

function Get-RemainingMilliseconds([Int64] $DeadlineTicks) {
    $remainingTicks = $DeadlineTicks - [Diagnostics.Stopwatch]::GetTimestamp()
    if ($remainingTicks -le 0) { return 0 }
    return [Math]::Min([Int32]::MaxValue, [int][Math]::Ceiling(([double]$remainingTicks * 1000.0) / [double][Diagnostics.Stopwatch]::Frequency))
}

function Require-File([string] $Path, [string] $Name) {
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { Fail 'PREREQUISITE_MISSING' "$Name is missing: $Path" }
    return (Get-Item -LiteralPath $Path).FullName
}

function Require-Directory([string] $Path, [string] $Name) {
    if (-not (Test-Path -LiteralPath $Path -PathType Container)) { Fail 'PREREQUISITE_MISSING' "$Name is missing: $Path" }
    return (Get-Item -LiteralPath $Path).FullName
}

function Assert-ContainedPath([string] $Path, [string] $Root, [string] $Name) {
    $fullPath = [IO.Path]::GetFullPath($Path)
    $fullRoot = [IO.Path]::GetFullPath($Root).TrimEnd('\') + '\'
    if (-not $fullPath.StartsWith($fullRoot, [StringComparison]::OrdinalIgnoreCase)) {
        Fail 'MANAGED_COPY_PATH_REQUIRED' "$Name must be inside the managed execution root."
    }
    return $fullPath
}

function Assert-ManagedExecutionCopy([string] $Root, [string] $Executable) {
    $manifestPath = Join-Path $Root '.soulmod-copy-manifest.json'
    $manifest = Get-Content -LiteralPath (Require-File $manifestPath 'managed execution-copy manifest') -Raw | ConvertFrom-Json
    if ($manifest.ownedBy -ne 'SoulMod.ExecutionCopyManager' -or $null -eq $manifest.source -or [string]::IsNullOrWhiteSpace([string]$manifest.source.root)) {
        Fail 'MANAGED_COPY_PATH_REQUIRED' 'Execution root is not an owned SoulMod execution copy.'
    }
    $sourceRoot = [IO.Path]::GetFullPath([string]$manifest.source.root).TrimEnd('\')
    $executionRoot = [IO.Path]::GetFullPath($Root).TrimEnd('\')
    if ([string]::Equals($sourceRoot, $executionRoot, [StringComparison]::OrdinalIgnoreCase) -or
        [IO.Path]::GetFullPath($Executable).StartsWith($sourceRoot + '\', [StringComparison]::OrdinalIgnoreCase)) {
        Fail 'MANAGED_COPY_PATH_REQUIRED' 'Source-install paths cannot be patch targets.'
    }
}

function Set-OwnedLanguageConfiguration([string] $Root, [string] $ScenarioName, [string] $RequestedPath) {
    $path = if ([string]::IsNullOrWhiteSpace($RequestedPath)) { Join-Path $Root 'config.ini' } else { $RequestedPath }
    $path = Assert-ContainedPath $path $Root 'Language configuration'
    $language = if ($ScenarioName -eq 'KO') { 'ja' } else { 'en' }
    $existing = if (Test-Path -LiteralPath $path -PathType Leaf) { Get-Content -LiteralPath $path -Raw } else { '' }
    $withoutLanguage = [Regex]::Replace($existing, '(?im)^\s*lang\s*=.*(?:\r?\n|$)', '')
    $content = "[General]`r`nlang=$language`r`n" + $withoutLanguage.TrimStart("`r", "`n")
    [IO.File]::WriteAllText($path, $content, [Text.UTF8Encoding]::new($false))
    $verified = [Regex]::Match((Get-Content -LiteralPath $path -Raw), '(?im)^\s*lang\s*=\s*([^\s;]+)\s*$')
    if (-not $verified.Success -or $verified.Groups[1].Value -ne $language) {
        Fail 'LANGUAGE_CONFIGURATION_NOT_VERIFIED' "Could not establish '$language' in owned language configuration $path."
    }
    return [ordered]@{ path = $path; requestedLanguage = $language; observedLanguage = $verified.Groups[1].Value; sha256 = (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash }
}

function Stop-ProcessTree([Diagnostics.Process] $Process, [string] $Name, [Int64] $DeadlineTicks) {
    if ($null -eq $Process -or $Process.HasExited) { return }
    $remaining = Get-RemainingMilliseconds $DeadlineTicks
    if ($remaining -le 0) { Fail 'PROCESS_CLEANUP_TIMEOUT' "The deadline expired before terminating the $Name process tree." }
    $taskkill = Start-ManagedProcess 'taskkill.exe' @('/PID', "$($Process.Id)", '/T', '/F') $null
    try {
        if (-not $taskkill.WaitForExit($remaining)) { Fail 'PROCESS_CLEANUP_TIMEOUT' "taskkill.exe exceeded the deadline for the $Name process tree." }
        if ((Get-ProcessExitCode $taskkill 'taskkill.exe') -ne 0) { Fail 'PROCESS_CLEANUP_FAILED' "Could not terminate the $Name process tree." }
    } finally { $taskkill.Dispose() }
    $remaining = Get-RemainingMilliseconds $DeadlineTicks
    if ($remaining -le 0 -or -not $Process.WaitForExit($remaining)) { Fail 'PROCESS_CLEANUP_TIMEOUT' "The $Name process tree did not exit before the deadline." }
}

function Invoke-AuriePatcherBounded([string] $Patcher, [string] $Executable, [string] $AurieCore, [string] $Action, [Int64] $DeadlineTicks) {
    $remaining = Get-RemainingMilliseconds $DeadlineTicks
    if ($remaining -le 0) { Fail 'OUTER_DEADLINE_EXCEEDED' "The deadline expired before AuriePatcher $Action." }
    $patchProcess = Start-ManagedProcess $Patcher @($Executable, $AurieCore, $Action) $null
    try {
        if (-not $patchProcess.WaitForExit($remaining)) {
            Stop-ProcessTree $patchProcess "AuriePatcher $Action" $DeadlineTicks
            Fail 'AURIE_PATCH_FAILED' "AuriePatcher $Action exceeded the parent monotonic deadline."
        }
        if ((Get-ProcessExitCode $patchProcess "AuriePatcher $Action") -ne 0) { Fail 'AURIE_PATCH_FAILED' "AuriePatcher $Action exited with code $($patchProcess.ExitCode)." }
    } finally { $patchProcess.Dispose() }
}

function Write-DriverStageLog([string] $Stage, [string] $Detail) {
    if ([string]::IsNullOrWhiteSpace($script:DriverStageLogPath)) { return }
    $line = ('{0:O} stage={1} {2}' -f [DateTime]::UtcNow, $Stage, $Detail)
    Add-Content -LiteralPath $script:DriverStageLogPath -Value $line -Encoding UTF8
}

function Assert-ScenarioOutputs([string] $Screenshot, [string] $Evidence, [string] $Module, [string] $Name, [object] $LanguageState) {
    if (-not (Test-Path -LiteralPath $Screenshot -PathType Leaf) -or (Get-Item -LiteralPath $Screenshot).Length -eq 0) {
        Fail 'SCREENSHOT_MISSING' "$Name scenario did not create a non-empty screenshot."
    }
    if (-not (Test-Path -LiteralPath $Evidence -PathType Leaf)) { Fail 'SCENARIO_EVIDENCE_MISSING' "$Name scenario did not create $Evidence." }
    try { $receipt = Get-Content -LiteralPath $Evidence -Raw | ConvertFrom-Json } catch { Fail 'SCENARIO_EVIDENCE_INVALID' "$Name scenario receipt is not valid JSON." }
    foreach ($property in @('checkpointReached', 'cleanExit', 'loadedModulePath', 'languageState')) {
        if ($null -eq $receipt.PSObject.Properties[$property]) { Fail 'SCENARIO_EVIDENCE_INVALID' "$Name scenario receipt is missing '$property'." }
    }
    if (-not $receipt.checkpointReached -or -not $receipt.cleanExit -or -not [string]::Equals([IO.Path]::GetFullPath([string]$receipt.loadedModulePath), [IO.Path]::GetFullPath($Module), [StringComparison]::OrdinalIgnoreCase)) {
        Fail 'SCENARIO_ASSERTION_FAILED' "$Name scenario receipt did not prove its managed-copy checkpoint and clean exit."
    }
    if (-not [string]::Equals([IO.Path]::GetFullPath([string]$receipt.languageState.path), [string]$LanguageState.path, [StringComparison]::OrdinalIgnoreCase) -or
        [string]$receipt.languageState.observedLanguage -ne [string]$LanguageState.observedLanguage -or
        [string]$receipt.languageState.sha256 -ne [string]$LanguageState.sha256) {
        Fail 'LANGUAGE_CONFIGURATION_NOT_VERIFIED' "$Name scenario receipt did not preserve the verified owned language state."
    }
}

try {
    if ($DeadlineTicks -le 0) { $DeadlineTicks = New-MonotonicDeadline $TimeoutSeconds }
    $exe = Require-File $ExecutablePath 'disposable executable'
    $root = Require-Directory $ExecutionRoot 'disposable execution root'
    $module = Require-File $ModulePath 'promoted Aurie module'
    $automationScript = Require-File $AutomationScriptPath 'caller-supplied scenario script'
    Assert-ContainedPath $exe $root 'Disposable executable' | Out-Null
    Assert-ContainedPath $module $root 'Promoted module' | Out-Null
    Assert-ContainedPath $ScreenshotPath $root 'Screenshot path' | Out-Null
    Assert-ContainedPath $ScenarioEvidencePath $root 'Scenario evidence path' | Out-Null
    Assert-ManagedExecutionCopy $root $exe
    $script:DriverStageLogPath = Join-Path $root ("SoulMod/scenario-evidence/" + $Scenario.ToLowerInvariant() + "/driver-stage.log")
    New-Item -ItemType Directory -Path (Split-Path -Parent $script:DriverStageLogPath) -Force | Out-Null
    Write-DriverStageLog 'driver-start' ("scenario=$Scenario exe=$exe")
    if (-not $AurieRoot) { $AurieRoot = Join-Path $PSScriptRoot '../scratch/AurieFramework' }
    $aurie = Require-Directory $AurieRoot 'AurieRoot'
    $patcher = Require-File (Join-Path $aurie 'Aurie/x64/Release/AuriePatcher.exe') 'AuriePatcher'
    $aurieCore = Require-File (Join-Path $root 'mods/native/AurieCore.dll') 'deployed AurieCore runtime'
    Require-File (Join-Path $root 'mods/aurie/YYToolkit.dll') 'deployed YYToolkit module' | Out-Null
    if (-not [IO.Path]::GetFullPath($module).StartsWith([IO.Path]::GetFullPath((Join-Path $root 'mods/aurie')), [StringComparison]::OrdinalIgnoreCase)) {
        Fail 'MODULE_LAYOUT_INVALID' 'The promoted module must be deployed under the disposable mods\\aurie directory.'
    }
    $languageState = Set-OwnedLanguageConfiguration $root $Scenario $LanguageConfigurationPath
    Write-DriverStageLog 'language-configured' ("lang=" + $languageState.observedLanguage + " sha256=" + $languageState.sha256)
    $beforeHash = (Get-FileHash -LiteralPath $exe -Algorithm SHA256).Hash
    $prepatchBackup = Join-Path $root '.soulmod-prepatch-backup.exe'
    Copy-Item -LiteralPath $exe -Destination $prepatchBackup -Force
    Invoke-AuriePatcherBounded $patcher $exe $aurieCore 'install' $DeadlineTicks
    if ((Get-FileHash -LiteralPath $exe -Algorithm SHA256).Hash -eq $beforeHash) { Fail 'AURIE_PATCH_FAILED' 'AuriePatcher reported success without changing the disposable executable.' }
    Write-DriverStageLog 'patcher-installed' 'disposable executable patched for Aurie load'

    $process = Start-ManagedProcess $exe @() $root
    Write-DriverStageLog 'game-launched' ("pid=" + $process.Id)
    $automationProcess = Start-ManagedProcess 'powershell.exe' @('-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-File', $automationScript, '-Pid', "$($process.Id)", '-ExecutablePath', $exe, '-ExecutionRoot', $root, '-ModulePath', $module, '-ScreenshotPath', $ScreenshotPath, '-ScenarioEvidencePath', $ScenarioEvidencePath, '-Scenario', $Scenario, '-LanguageConfigurationPath', $languageState.path, '-TimeoutSeconds', "$TimeoutSeconds") $root
    $remaining = Get-RemainingMilliseconds $DeadlineTicks
    if ($remaining -le 0 -or -not $automationProcess.WaitForExit($remaining)) {
        Stop-ProcessTree $automationProcess 'scenario automation' $DeadlineTicks
        Fail 'OUTER_DEADLINE_EXCEEDED' "$Scenario automation exceeded the parent monotonic deadline and its process tree was terminated."
    }
    if ((Get-ProcessExitCode $automationProcess "$Scenario automation") -ne 0) { Fail 'AUTOMATION_FAILED' "$Scenario automation exited with code $($automationProcess.ExitCode)." }
    $remaining = Get-RemainingMilliseconds $DeadlineTicks
    if ($remaining -le 0 -or -not $process.WaitForExit($remaining)) {
        Stop-ProcessTree $process 'disposable game' $DeadlineTicks
        Fail 'OUTER_DEADLINE_EXCEEDED' 'The disposable game did not exit before the parent monotonic deadline.'
    }
    Assert-ScenarioOutputs $ScreenshotPath $ScenarioEvidencePath $module $Scenario $languageState
}
finally {
    if ($null -ne $automationProcess -and -not $automationProcess.HasExited) {
        Stop-ProcessTree $automationProcess 'scenario automation' $DeadlineTicks
    }
    if ($null -ne $automationProcess) { $automationProcess.Dispose() }
    if ($null -ne $process -and -not $process.HasExited) {
        Stop-ProcessTree $process 'disposable game' $DeadlineTicks
    }
    if ($null -ne $process) { $process.Dispose() }
    if ($patcher -and $exe -and $aurieCore) {
        Invoke-AuriePatcherBounded $patcher $exe $aurieCore 'remove' $DeadlineTicks
        if ($prepatchBackup -and (Test-Path -LiteralPath $prepatchBackup -PathType Leaf)) {
            Copy-Item -LiteralPath $prepatchBackup -Destination $exe -Force
            Remove-Item -LiteralPath $prepatchBackup -Force
        }
        if ($beforeHash -and (Test-Path -LiteralPath $exe -PathType Leaf) -and (Get-FileHash -LiteralPath $exe -Algorithm SHA256).Hash -ne $beforeHash) {
            Fail 'AURIE_UNPATCH_FAILED' 'AuriePatcher did not restore the disposable executable hash.'
        }
    }
}
