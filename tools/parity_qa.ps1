[CmdletBinding()]
param(
    [string] $RepoRoot,
    [string] $InstalledGameRoot,
    [string] $ExecutableRelativePath = 'DELTARUNE.exe',
    [string] $DataWinRelativePath = 'data.win',
    [string] $RuntimeDllPath,
    [string] $RuntimeBuildIdentityPath,
    [string] $AurieRoot,
    [string] $KoScenarioScriptPath,
    [string] $EnScenarioScriptPath,
    [ValidateRange(5, 600)]
    [int] $ScenarioTimeoutSeconds = 180,
    [ValidateRange(1800, 3600)]
    [int] $OverallTimeoutSeconds = 2700,
    [ValidateRange(30, 300)]
    [int] $CleanupTimeoutSeconds = 120,
    [ValidateRange(60, 1200)]
    [int] $StageTimeoutSeconds = 300,
    [switch] $CopyOnly,
    [switch] $KeepExecutionCopy
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

Import-Module (Join-Path $PSScriptRoot 'parity_harness.psm1') -Force

function Fail([string] $Code, [string] $Message) {
    throw [InvalidOperationException]::new("ERROR[$Code] $Message")
}

function Resolve-ExistingDirectory([string] $Path, [string] $Name) {
    if ([string]::IsNullOrWhiteSpace($Path)) { Fail 'CONFIGURATION' "$Name must be supplied." }
    $item = Get-Item -LiteralPath $Path -ErrorAction SilentlyContinue
    if ($null -eq $item -or -not $item.PSIsContainer) { Fail 'PREREQUISITE_MISSING' "$Name does not exist: $Path" }
    return $item.FullName
}

function Resolve-ExistingFile([string] $Path, [string] $Name) {
    if ([string]::IsNullOrWhiteSpace($Path)) { Fail 'CONFIGURATION' "$Name must be supplied." }
    $item = Get-Item -LiteralPath $Path -ErrorAction SilentlyContinue
    if ($null -eq $item -or $item.PSIsContainer) { Fail 'PREREQUISITE_MISSING' "$Name is missing: $Path" }
    return $item.FullName
}

function Write-Json([string] $Path, [object] $Value) {
    ConvertTo-SafeJson $Value | Set-Content -LiteralPath $Path -Encoding UTF8
}

function Get-LastStageFile([string[]] $Roots) {
    $best = $null
    foreach ($root in $Roots) {
        if ([string]::IsNullOrWhiteSpace($root) -or -not (Test-Path -LiteralPath $root -PathType Container)) { continue }
        $candidate = Get-ChildItem -LiteralPath $root -File -Recurse -Force -ErrorAction SilentlyContinue | Sort-Object LastWriteTimeUtc -Descending | Select-Object -First 1
        if ($null -ne $candidate -and ($null -eq $best -or $candidate.LastWriteTimeUtc -gt $best.LastWriteTimeUtc)) { $best = $candidate }
    }
    if ($null -eq $best) { return 'no-files-observed' }
    return ('{0} @ {1:O}' -f $best.FullName, $best.LastWriteTimeUtc)
}

function Assert-StageTimeout([string] $Context) {
    $elapsedSeconds = ([Diagnostics.Stopwatch]::GetTimestamp() - $script:StageStartedTicks) / [Diagnostics.Stopwatch]::Frequency
    if ($elapsedSeconds -gt $script:StageTimeoutSeconds) {
        $lastFile = Get-LastStageFile @($script:StageHarnessRoot, $script:StageExecutionRoot, $script:StageEvidencePath)
        Fail 'STAGE_TIMEOUT' ("Stage '{0}' exceeded its {1}s hard bound at '{2}' (elapsed {3:N1}s). Last file: {4}." -f $script:StageName, $script:StageTimeoutSeconds, $Context, $elapsedSeconds, $lastFile)
    }
}

function Enter-Stage([string] $Stage, [string] $Detail) {
    Assert-StageTimeout ("enter-stage:$Stage")
    $script:StageName = $Stage
    $script:StageStartedTicks = [Diagnostics.Stopwatch]::GetTimestamp()
    $line = ('{0:O} stage={1} {2}' -f [DateTime]::UtcNow, $Stage, $Detail)
    Add-Content -LiteralPath $script:StageLogPath -Value $line -Encoding UTF8
}

function New-MonotonicDeadline([int] $Seconds) {
    return [Int64]([Diagnostics.Stopwatch]::GetTimestamp() + ([Diagnostics.Stopwatch]::Frequency * [Int64]$Seconds))
}

function Get-RemainingMilliseconds([Int64] $DeadlineTicks) {
    $remainingTicks = $DeadlineTicks - [Diagnostics.Stopwatch]::GetTimestamp()
    if ($remainingTicks -le 0) { return 0 }
    return [Math]::Min([Int32]::MaxValue, [int][Math]::Ceiling(([double]$remainingTicks * 1000.0) / [double][Diagnostics.Stopwatch]::Frequency))
}

function Assert-Deadline([Int64] $DeadlineTicks, [string] $Code, [string] $Stage) {
    if ((Get-RemainingMilliseconds $DeadlineTicks) -le 0) { Fail $Code "The monotonic parity deadline expired before $Stage." }
}

function Assert-AuthoritativeSteamInstallRoot([string] $Root) {
    $normalized = [IO.Path]::GetFullPath($Root).TrimEnd('\')
    $scratchRoot = [IO.Path]::GetFullPath((Join-Path $repo 'scratch/test_game')).TrimEnd('\')
    if ($normalized.StartsWith($scratchRoot + '\', [StringComparison]::OrdinalIgnoreCase) -or
        [string]::Equals($normalized, $scratchRoot, [StringComparison]::OrdinalIgnoreCase)) {
        Fail 'SOURCE_ROOT_FORBIDDEN' "Parity QA refuses the scratch/test_game fixture as a Steam source: $normalized"
    }
    if ($normalized -notmatch '(?i)\\steamapps\\common\\deltarune$') {
        Fail 'SOURCE_ROOT_NOT_STEAM' "InstalledGameRoot must be the authoritative Steam DELTARUNE install under steamapps\\common\\DELTARUNE: $normalized"
    }
    $steamApps = Split-Path -Parent (Split-Path -Parent $normalized)
    $appManifest = Join-Path $steamApps 'appmanifest_1671210.acf'
    if (-not (Test-Path -LiteralPath $appManifest -PathType Leaf)) {
        Fail 'SOURCE_ROOT_NOT_STEAM' "Steam app manifest for DELTARUNE (1671210) is missing: $appManifest"
    }
    return $normalized
}

function Stop-ProcessTreeBounded([Diagnostics.Process] $Process, [Int64] $DeadlineTicks, [string] $Name) {
    if ($null -eq $Process -or $Process.HasExited) { return }
    $remaining = Get-RemainingMilliseconds $DeadlineTicks
    if ($remaining -le 0) { Fail 'PROCESS_CLEANUP_TIMEOUT' "The deadline expired before terminating $Name." }
    $taskkill = Start-ManagedProcess 'taskkill.exe' @('/PID', "$($Process.Id)", '/T', '/F') $null
    try {
        if (-not $taskkill.WaitForExit($remaining)) { Fail 'PROCESS_CLEANUP_TIMEOUT' "taskkill.exe exceeded the deadline while terminating $Name." }
        if ((Get-ProcessExitCode $taskkill 'taskkill.exe') -ne 0) { Fail 'PROCESS_CLEANUP_FAILED' "taskkill.exe could not terminate $Name process tree $($Process.Id)." }
    } finally { $taskkill.Dispose() }
    $remaining = Get-RemainingMilliseconds $DeadlineTicks
    if ($remaining -le 0 -or -not $Process.WaitForExit($remaining)) { Fail 'PROCESS_CLEANUP_TIMEOUT' "$Name process tree did not exit before the deadline." }
}

function Remove-OwnedDirectoryBounded([string] $Path, [Int64] $DeadlineTicks, [string] $Name) {
    if (-not (Test-Path -LiteralPath $Path -PathType Container)) { return [ordered]@{ path = $Path; removed = $false; reason = 'already-absent' } }
    $remaining = Get-RemainingMilliseconds $DeadlineTicks
    if ($remaining -le 0) { Fail 'CLEANUP_TIMEOUT' "The deadline expired before removing $Name." }
    Remove-Item -LiteralPath $Path -Recurse -Force -ErrorAction Stop
    if ((Get-RemainingMilliseconds $DeadlineTicks) -le 0) { Fail 'CLEANUP_TIMEOUT' "$Name removal exceeded the deadline." }
    if (Test-Path -LiteralPath $Path) { Fail 'CLEANUP_FAILED' "$Name remains after bounded cleanup: $Path" }
    return [ordered]@{ path = $Path; removed = $true; reason = 'owned-root-removed' }
}

function Write-JsonBounded([string] $Path, [object] $Value, [Int64] $DeadlineTicks) {
    $remaining = Get-RemainingMilliseconds $DeadlineTicks
    if ($remaining -le 0) { Fail 'SUMMARY_WRITE_TIMEOUT' 'The deadline expired before summary persistence.' }
    Write-Json $Path $Value
    if ((Get-RemainingMilliseconds $DeadlineTicks) -le 0) { Fail 'SUMMARY_WRITE_TIMEOUT' 'Summary persistence exceeded the deadline.' }
    Get-Content -LiteralPath $Path -Raw | ConvertFrom-Json | Out-Null
}

function Get-Hashes([string] $Root, [string] $ExeRelative, [string] $DataRelative) {
    $exe = Join-Path $Root $ExeRelative
    $data = Join-Path $Root $DataRelative
    return [ordered]@{
        executable = [ordered]@{ path = $exe; sha256 = (Get-FileHash -LiteralPath $exe -Algorithm SHA256).Hash }
        dataWin = [ordered]@{ path = $data; sha256 = (Get-FileHash -LiteralPath $data -Algorithm SHA256).Hash }
        sourceLanguageConfiguration = [ordered]@{ path = (Join-Path $Root 'config.ini'); exists = (Test-Path -LiteralPath (Join-Path $Root 'config.ini') -PathType Leaf); sha256 = if (Test-Path -LiteralPath (Join-Path $Root 'config.ini') -PathType Leaf) { (Get-FileHash -LiteralPath (Join-Path $Root 'config.ini') -Algorithm SHA256).Hash } else { $null } }
    }
}

function Assert-HashesEqual([object] $Before, [object] $After, [string] $Stage) {
    if ($Before.executable.sha256 -ne $After.executable.sha256 -or $Before.dataWin.sha256 -ne $After.dataWin.sha256 -or $Before.sourceLanguageConfiguration.exists -ne $After.sourceLanguageConfiguration.exists -or $Before.sourceLanguageConfiguration.sha256 -ne $After.sourceLanguageConfiguration.sha256) {
        Fail 'SOURCE_MUTATED' "Installed EXE/data.win/config.ini hashes changed after $Stage."
    }
}

function Assert-Dotnet8([string] $Dotnet) {
    $sdks = & $Dotnet '--list-sdks' 2>&1
    if ($LASTEXITCODE -ne 0 -or -not (($sdks | Out-String) -match '(?m)^8\.')) {
        Fail 'DOTNET8_MISSING' '.NET 8 SDK is required to run the production ExecutionCopyManager seam.'
    }
}

function ConvertTo-ProcessArgument([string] $Value) {
    if ($Value.Contains('"')) { Fail 'INVALID_PROCESS_ARGUMENT' 'Process arguments cannot contain double quotes.' }
    if ($Value -notmatch '[\s"]') { return $Value }
    return '"' + $Value + '"'
}

function Assert-PromotedIdentity([string] $Dll, [string] $Identity) {
    $identityText = Get-Content -LiteralPath $Identity -Raw
    $binaryMatch = [Regex]::Match($identityText, '(?m)^binary=(.+)$')
    if (-not $binaryMatch.Success) { Fail 'BUILD_IDENTITY_INVALID' "Identity file does not name a binary: $Identity" }
    $identityBinary = [IO.Path]::GetFullPath($binaryMatch.Groups[1].Value.Trim())
    if (-not [string]::Equals($identityBinary, [IO.Path]::GetFullPath($Dll), [StringComparison]::OrdinalIgnoreCase)) {
        Fail 'BUILD_IDENTITY_MISMATCH' "Identity binary '$identityBinary' is not the supplied promoted DLL '$Dll'."
    }
    if ($identityText -notmatch '(?m)^target=SoulMod\.Runtime\r?$' -or
        $identityText -notmatch '(?m)^core_objects=.+\r?$' -or
        $identityText -match 'PocHook\.cpp|SoulModEngine\.cpp|HookRegistry\.cpp') {
        Fail 'BUILD_IDENTITY_INVALID' "Identity file does not prove the promoted SoulMod.Runtime graph: $Identity"
    }
}

function Get-TreeProgress([string] $Root) {
    $files = 0
    $bytes = [Int64]0
    $reparsePoints = @()
    if (-not (Test-Path -LiteralPath $Root -PathType Container)) {
        return [ordered]@{ exists = $false; fileCount = 0; bytes = 0; reparsePoints = @() }
    }
    Get-ChildItem -LiteralPath $Root -Force -Recurse -ErrorAction Stop | ForEach-Object {
        if (($_.Attributes -band [IO.FileAttributes]::ReparsePoint) -ne 0) { $reparsePoints += $_.FullName }
        if (-not $_.PSIsContainer) { $files++; $bytes += $_.Length }
    }
    return [ordered]@{ exists = $true; fileCount = $files; bytes = $bytes; reparsePoints = $reparsePoints }
}

function Write-CopyProgress([string] $Path, [string] $Stage, [object] $Source, [object] $Staging, [Diagnostics.Process] $Process) {
    $entry = [ordered]@{
        timestampUtc = [DateTime]::UtcNow.ToString('o')
        stage = $Stage
        source = $Source
        staging = $Staging
        runner = if ($null -eq $Process) { $null } else { [ordered]@{ id = $Process.Id; hasExited = $Process.HasExited; cpuSeconds = if ($Process.HasExited) { $null } else { $Process.TotalProcessorTime.TotalSeconds } } }
    }
    $entry | ConvertTo-SafeJson -Compress | Add-Content -LiteralPath $Path -Encoding UTF8
}

function Copy-CopyDiagnosticsToEvidence([string] $HarnessRoot, [string] $EvidenceRoot) {
    foreach ($name in @('execution-copy.progress.jsonl', 'execution-copy.stdout.log', 'execution-copy.stderr.log')) {
        $source = Join-Path $HarnessRoot $name
        if (Test-Path -LiteralPath $source -PathType Leaf) { Copy-Item -LiteralPath $source -Destination (Join-Path $EvidenceRoot $name) -Force }
    }
}

function New-ExecutionCopy([string] $Dotnet, [string] $Repo, [string] $SourceRoot, [string] $ExeRelative, [string] $DataRelative, [string] $ManagedRoot, [string] $HarnessRoot, [string] $PackageSource, [Int64] $DeadlineTicks, [bool] $CopyOnly) {
    $runnerRoot = Join-Path $HarnessRoot 'execution-copy-runner'
    New-Item -ItemType Directory -Path $runnerRoot -Force | Out-Null
    $projectPath = Join-Path $runnerRoot 'ParityExecutionCopy.csproj'
    $programPath = Join-Path $runnerRoot 'Program.cs'
    @"
<Project Sdk="Microsoft.NET.Sdk">
  <PropertyGroup><OutputType>Exe</OutputType><TargetFramework>net8.0</TargetFramework><ImplicitUsings>enable</ImplicitUsings><Nullable>enable</Nullable></PropertyGroup>
  <ItemGroup>
    <ProjectReference Include="$([Security.SecurityElement]::Escape((Join-Path $Repo 'converter/SoulMod.ExecutionCopy/SoulMod.ExecutionCopy.csproj')))" />
    <ProjectReference Include="$([Security.SecurityElement]::Escape((Join-Path $Repo 'converter/SoulMod.Package/SoulMod.Package.csproj')))" />
  </ItemGroup>
</Project>
"@ | Set-Content -LiteralPath $projectPath -Encoding UTF8
    @'
using SoulMod.ExecutionCopy;
using SoulMod.Package;

string? exitCodePath = Environment.GetEnvironmentVariable("SOULMOD_PARITY_EXITCODE_PATH");
int Complete(int code)
{
    if (!string.IsNullOrWhiteSpace(exitCodePath)) { File.WriteAllText(exitCodePath, code.ToString()); }
    return code;
}

if (args.Length != 5) return Complete(64);
DateTime startedUtc = DateTime.UtcNow;
Console.Error.WriteLine($"COPY_RUNNER|{startedUtc:O}|program-started");
string? sourceRoot = Environment.GetEnvironmentVariable("SOULMOD_PARITY_STEAM_SOURCE_ROOT");
if (string.IsNullOrWhiteSpace(sourceRoot)) {
    Console.Error.WriteLine("SOURCE_ROOT_MISSING: SOULMOD_PARITY_STEAM_SOURCE_ROOT is required.");
    return Complete(65);
}
string sourceFullPath = Path.GetFullPath(sourceRoot);
if (sourceFullPath.Contains("\\scratch\\test_game", StringComparison.OrdinalIgnoreCase)) {
    Console.Error.WriteLine($"SOURCE_ROOT_FORBIDDEN: {sourceFullPath}");
    return Complete(66);
}
var outcome = new ExecutionCopyManager().PrepareCopy(new GameInstall(sourceFullPath, args[0], args[1]), args[2]);
if (outcome is PrepareOutcome.Failed failed) {
    Console.Error.WriteLine($"COPY_RUNNER|{DateTime.UtcNow:O}|prepare-failed|{failed.Failure.Reason}");
    Console.Error.WriteLine($"{failed.Failure.Reason}: {failed.Failure.Message}");
    return Complete(1);
}
var copy = ((PrepareOutcome.Prepared)outcome).Copy;
Console.Error.WriteLine($"COPY_RUNNER|{DateTime.UtcNow:O}|prepare-complete|{copy.RunId}");
if (bool.Parse(args[4])) {
    Console.WriteLine(copy.ManagedRootPath);
    return Complete(0);
}
string packageArchive = Path.Combine(copy.ManagedRootPath, "SoulMod", "runtime-proof.soulmod");
Directory.CreateDirectory(Path.GetDirectoryName(packageArchive)!);
PackageBuilder.PackDirectory(args[3], packageArchive);
PackageCacheOutcome package = new PackageArchiveCache(
    Path.Combine(copy.ManagedRootPath, "mods", "aurie", "mods")).Resolve(packageArchive);
File.Delete(packageArchive);
if (package is PackageCacheOutcome.Failed packageFailure) {
    Console.Error.WriteLine($"{packageFailure.Failure.Reason}: {packageFailure.Failure.Message}");
    return Complete(2);
}
Console.WriteLine(copy.ManagedRootPath);
return Complete(0);
'@ | Set-Content -LiteralPath $programPath -Encoding UTF8
    $outputPath = Join-Path $HarnessRoot 'execution-copy.stdout.log'
    $errorPath = Join-Path $HarnessRoot 'execution-copy.stderr.log'
    $progressPath = Join-Path $HarnessRoot 'execution-copy.progress.jsonl'
    $sourceProgress = Get-TreeProgress $SourceRoot
    if ($sourceProgress.reparsePoints.Count -ne 0) { Fail 'SOURCE_REPARSE_POINT' "Steam source contains reparse point(s): $($sourceProgress.reparsePoints -join ', ')" }
    Write-CopyProgress $progressPath 'source-enumerated' $sourceProgress (Get-TreeProgress (Join-Path (Split-Path -Parent $ManagedRoot) '.soulmod-staging-pending')) $null
    $runnerArguments = @('run', '--project', $projectPath, '--configuration', 'Release', '--', $ExeRelative, $DataRelative, $ManagedRoot, $PackageSource, $CopyOnly.ToString().ToLowerInvariant()) |
        ForEach-Object { ConvertTo-ProcessArgument $_ }
    $priorSourceRoot = $env:SOULMOD_PARITY_STEAM_SOURCE_ROOT
    $env:SOULMOD_PARITY_STEAM_SOURCE_ROOT = $SourceRoot
    $priorExitCodePath = $env:SOULMOD_PARITY_EXITCODE_PATH
    $env:SOULMOD_PARITY_EXITCODE_PATH = Join-Path $HarnessRoot 'execution-copy.exitcode'
    $runner = $null
    try {
        $runner = Start-Process -FilePath $Dotnet -ArgumentList ($runnerArguments -join ' ') -WorkingDirectory $runnerRoot -RedirectStandardOutput $outputPath -RedirectStandardError $errorPath -PassThru
        $stagingRoot = $null
        $lastStage = 'runner-started'
        Write-CopyProgress $progressPath $lastStage $sourceProgress (Get-TreeProgress (Join-Path (Split-Path -Parent $ManagedRoot) '.soulmod-staging-pending')) $runner
        while (-not $runner.WaitForExit(2000)) {
            $stagingCandidates = @(Get-ChildItem -LiteralPath (Split-Path -Parent $ManagedRoot) -Directory -Filter '.soulmod-staging-*' -ErrorAction SilentlyContinue | Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName '.soulmod-ownership.json') -PathType Leaf })
            if ($stagingCandidates.Count -eq 1) { $stagingRoot = $stagingCandidates[0].FullName }
            $stagingProgress = if ($null -eq $stagingRoot) { Get-TreeProgress (Join-Path (Split-Path -Parent $ManagedRoot) '.soulmod-staging-pending') } else { Get-TreeProgress $stagingRoot }
            $stage = if ($null -eq $stagingRoot) { 'manager-pre-copy-validation-or-staging-create' } elseif ($stagingProgress.fileCount -lt $sourceProgress.fileCount -or $stagingProgress.bytes -lt $sourceProgress.bytes) { 'copy-tree' } elseif (-not (Test-Path -LiteralPath $ManagedRoot -PathType Container)) { 'post-copy-source-or-copy-manifest-hashing-or-promotion' } else { 'managed-root-promoted' }
            Write-CopyProgress $progressPath $stage $sourceProgress $stagingProgress $runner
            $lastStage = $stage
            Assert-StageTimeout 'execution-copy-monitor'
            if ((Get-RemainingMilliseconds $DeadlineTicks) -le 0) {
                Stop-ProcessTreeBounded $runner $DeadlineTicks 'ExecutionCopyManager'
                Fail 'OUTER_DEADLINE_EXCEEDED' "ExecutionCopyManager exceeded the single monotonic parity deadline at '$lastStage'; see $progressPath."
            }
        }
        $runner.WaitForExit()
        $exitCodeText = Get-Content -LiteralPath (Join-Path $HarnessRoot 'execution-copy.exitcode') -Raw -ErrorAction SilentlyContinue
        if ([string]::IsNullOrWhiteSpace($exitCodeText) -or $exitCodeText.Trim() -notmatch '^\d+$') {
            Fail 'EXECUTION_COPY_FAILED' 'ExecutionCopyManager runner exited without writing its exit-code receipt.'
        }
        $runnerExitCode = [int]$exitCodeText.Trim()
        if ($runnerExitCode -ne 0) {
            $finalProgressRoot = if ($null -eq $stagingRoot) { $ManagedRoot } else { $stagingRoot }
            Write-CopyProgress $progressPath "runner-exited-$runnerExitCode-after-$lastStage" $sourceProgress (Get-TreeProgress $finalProgressRoot) $runner
        }
        $remaining = Get-RemainingMilliseconds $DeadlineTicks
        if ($remaining -le 0) {
            Stop-ProcessTreeBounded $runner $DeadlineTicks 'ExecutionCopyManager'
            Fail 'OUTER_DEADLINE_EXCEEDED' 'ExecutionCopyManager exceeded the single monotonic parity deadline; its complete process tree was terminated.'
        }
        $output = ((Get-Content -LiteralPath $outputPath -Raw -ErrorAction SilentlyContinue), (Get-Content -LiteralPath $errorPath -Raw -ErrorAction SilentlyContinue) | Out-String)
        $copyManifest = Join-Path $ManagedRoot '.soulmod-copy-manifest.json'
        $copyExecutable = Join-Path $ManagedRoot $ExeRelative
        $copyDataWin = Join-Path $ManagedRoot $DataRelative
        if ($runnerExitCode -ne 0) {
            Fail 'EXECUTION_COPY_FAILED' "ExecutionCopyManager rejected the disposable copy: $output"
        }
        if (-not (Test-Path -LiteralPath $copyManifest -PathType Leaf) -or -not (Test-Path -LiteralPath $copyExecutable -PathType Leaf) -or -not (Test-Path -LiteralPath $copyDataWin -PathType Leaf)) {
            Fail 'EXECUTION_COPY_FAILED' 'ExecutionCopyManager returned success without a complete owned execution copy.'
        }
    } finally {
        if ($null -ne $runner) {
            if (-not $runner.HasExited) { Stop-ProcessTreeBounded $runner $DeadlineTicks 'ExecutionCopyManager' }
            $runner.Dispose()
        }
        $env:SOULMOD_PARITY_STEAM_SOURCE_ROOT = $priorSourceRoot
        $env:SOULMOD_PARITY_EXITCODE_PATH = $priorExitCodePath
    }
    if (-not (Test-Path -LiteralPath $ManagedRoot -PathType Container)) { Fail 'EXECUTION_COPY_FAILED' 'ExecutionCopyManager returned success without a managed root.' }
}

function Invoke-Scenario([string] $Name, [string] $ScenarioScriptPath, [string] $ExecutionRoot, [string] $ExeRelative, [string] $ModulePath, [string] $ScenarioEvidence, [string] $ScreenshotPath, [string] $RuntimeLog, [string] $CrashDumpRoot, [object] $ExpectedHashes, [string] $DriverPath, [string] $AurieRoot, [Int64] $DeadlineTicks) {
    if ([string]::IsNullOrWhiteSpace($ScenarioScriptPath)) {
        Fail 'SCENARIO_RUNNER_MISSING' "$Name scenario script path is required. It must drive only the disposable EXE, capture the checkpoint, close it cleanly, and write $ScenarioEvidence."
    }
    $script = Resolve-ExistingFile $ScenarioScriptPath "$Name scenario script"
    $driver = Resolve-ExistingFile $DriverPath 'managed execution-copy driver'
    Enter-Stage ("invoke-scenario-" + $Name.ToLowerInvariant() + "-enter") ("driver=$driver")
    $scenarioRoot = Join-Path $ExecutionRoot ("SoulMod/scenario-evidence/" + $Name.ToLowerInvariant())
    New-Item -ItemType Directory -Path $scenarioRoot -Force | Out-Null
    $copyScreenshot = Join-Path $scenarioRoot 'checkpoint.png'
    $copyEvidence = Join-Path $scenarioRoot 'receipt.json'

    Remove-Item -LiteralPath $RuntimeLog -Force -ErrorAction SilentlyContinue
    Remove-Item -LiteralPath $ScreenshotPath -Force -ErrorAction SilentlyContinue
    Remove-Item -LiteralPath $ScenarioEvidence -Force -ErrorAction SilentlyContinue
    $crashBefore = @(Get-ChildItem -LiteralPath $CrashDumpRoot -Filter '*.dmp' -File -ErrorAction SilentlyContinue | Select-Object -ExpandProperty FullName)
    $runner = Start-ManagedProcess 'powershell.exe' @('-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-File', $driver, '-ExecutablePath', (Join-Path $ExecutionRoot $ExeRelative), '-ExecutionRoot', $ExecutionRoot, '-ModulePath', $ModulePath, '-ScreenshotPath', $copyScreenshot, '-ScenarioEvidencePath', $copyEvidence, '-Scenario', $Name, '-AutomationScriptPath', $script, '-AurieRoot', $AurieRoot, '-TimeoutSeconds', "$ScenarioTimeoutSeconds", '-DeadlineTicks', "$DeadlineTicks") $ExecutionRoot
    Enter-Stage ("driver-spawned-" + $Name.ToLowerInvariant()) ("pid=" + $runner.Id)
    $remaining = Get-RemainingMilliseconds $DeadlineTicks
    if ($remaining -le 0 -or -not $runner.WaitForExit($remaining)) {
        Stop-ProcessTreeBounded $runner $DeadlineTicks "$Name runner"
        Fail 'OUTER_DEADLINE_EXCEEDED' "$Name runner exceeded the single monotonic parity deadline and was terminated."
    }
    $driverExitCode = Get-ProcessExitCode $runner ("$Name runner")
    Enter-Stage ("driver-exited-" + $Name.ToLowerInvariant()) ("exit=" + $driverExitCode)
    if ($driverExitCode -ne 0) {
        if (Test-Path -LiteralPath $copyEvidence -PathType Leaf) { Copy-Item -LiteralPath $copyEvidence -Destination $ScenarioEvidence -Force }
        if (Test-Path -LiteralPath $copyScreenshot -PathType Leaf) { Copy-Item -LiteralPath $copyScreenshot -Destination $ScreenshotPath -Force }
        if (Test-Path -LiteralPath $RuntimeLog -PathType Leaf) {
            Copy-Item -LiteralPath $RuntimeLog -Destination (Join-Path (Split-Path -Parent $ScenarioEvidence) ("{0}-runtime.log" -f $Name.ToLowerInvariant())) -Force
        }
        foreach ($diag in @('driver-transcript.log', 'driver-stage.log')) {
            $src = Join-Path $scenarioRoot $diag
            if (Test-Path -LiteralPath $src -PathType Leaf) { Copy-Item -LiteralPath $src -Destination (Join-Path (Split-Path -Parent $ScenarioEvidence) ("{0}-{1}" -f $Name.ToLowerInvariant(), $diag)) -Force }
        }
        Fail 'SCENARIO_FAILED' "$Name runner exited with code $driverExitCode."
    }
    if (-not (Test-Path -LiteralPath $copyEvidence -PathType Leaf)) { Fail 'SCENARIO_EVIDENCE_MISSING' "$Name runner did not write its evidence receipt." }
    if (-not (Test-Path -LiteralPath $copyScreenshot -PathType Leaf)) { Fail 'SCREENSHOT_MISSING' "$Name runner did not write the required checkpoint screenshot." }
    if (-not (Test-Path -LiteralPath $RuntimeLog -PathType Leaf)) { Fail 'PROMOTED_RUNTIME_NOT_OBSERVED' "$Name did not produce the promoted runtime log at $RuntimeLog." }

    Copy-Item -LiteralPath $copyEvidence -Destination $ScenarioEvidence -Force
    Copy-Item -LiteralPath $copyScreenshot -Destination $ScreenshotPath -Force
    $expectedLanguage = if ($Name -eq 'KO') { 'ja' } else { 'en' }
    $expectedConfiguration = Join-Path $ExecutionRoot 'config.ini'
    $minimumHits = if ($Name -eq 'KO') { 1 } else { -1 }
    $receipt = Assert-ScenarioReceipt -Name $Name -ReceiptPath $ScenarioEvidence -ModulePath $ModulePath -ExpectedLanguage $expectedLanguage -ExpectedLanguageConfigPath $expectedConfiguration -MinimumTranslationHit $minimumHits -RequireCheckpointIdentification
    $log = Get-Content -LiteralPath $RuntimeLog -Raw
    $scenarioRuntimeLog = Join-Path (Split-Path -Parent $ScenarioEvidence) ("{0}-runtime.log" -f $Name.ToLowerInvariant())
    Copy-Item -LiteralPath $RuntimeLog -Destination $scenarioRuntimeLog -Force
    $restartCount = [Regex]::Matches($log, 'restart requested builtin=game_restart reason=global-json-and-font-ready').Count
    $expectedRestartCount = if ($Name -eq 'KO') { 1 } else { 0 }
    if ($restartCount -ne $expectedRestartCount) { Fail 'RESTART_COUNT_MISMATCH' "$Name expected $expectedRestartCount guarded restart(s), observed $restartCount." }
    if ($Name -eq 'KO') {
        $independentHit = Measure-TranslationHit $log
        if ([int]$independentHit.translationHit -le 0) { Fail 'TRANSLATION_HIT_NOT_OBSERVED' "KO runtime log shows no StringManager or draw-text replacement hits (redirectHits=$([int]$independentHit.redirectHits), epochAppliedEvents=$([int]$independentHit.epochAppliedEvents))." }
    }
    if ($Name -eq 'KO' -and [string]::IsNullOrWhiteSpace([string]$receipt.observedText)) { Fail 'KOREAN_NOT_OBSERVED' 'KO receipt has no checkpoint text.' }
    if ($Name -eq 'EN' -and ([string]$receipt.observedText -match '[가-힣]')) { Fail 'EN_NOT_VANILLA' 'EN receipt contains Hangul instead of the vanilla English checkpoint.' }
    $crashAfter = @(Get-ChildItem -LiteralPath $CrashDumpRoot -Filter '*.dmp' -File -ErrorAction SilentlyContinue | Select-Object -ExpandProperty FullName)
    $newDumps = @($crashAfter | Where-Object { $crashBefore -notcontains $_ })
    if ($newDumps.Count -ne 0) { Fail 'CRASH_DUMP_CREATED' "$Name created crash dump(s): $($newDumps -join ', ')" }
    Assert-HashesEqual $ExpectedHashes (Get-Hashes $InstalledGameRoot $ExecutableRelative $DataWinRelativePath) "$Name scenario"
    return [ordered]@{ restartCount = $restartCount; observedText = $receipt.observedText; screenshot = $ScreenshotPath; runtimeLog = $scenarioRuntimeLog; crashDumpDelta = $newDumps; receipt = $ScenarioEvidence }
}

$script:ExecutableRelativePath = $ExecutableRelativePath
$script:DataWinRelativePath = $DataWinRelativePath
$script:ScenarioTimeoutSeconds = $ScenarioTimeoutSeconds
$script:StageTimeoutSeconds = $StageTimeoutSeconds
$script:StageName = 'init'
$script:StageStartedTicks = [Diagnostics.Stopwatch]::GetTimestamp()
$script:StageLogPath = $null
$script:StageHarnessRoot = $null
$script:StageExecutionRoot = $null
$script:StageEvidencePath = $null
$executionRoot = $null
$harnessRoot = $null
$evidence = $null
$deadlineTicks = $null
$summary = [ordered]@{ startedUtc = [DateTime]::UtcNow.ToString('o'); status = 'BLOCKED'; oracleRetirement = 'NOT_ATTEMPTED'; gates = @(); cleanup = @() }

try {
    if ([string]::IsNullOrWhiteSpace($RepoRoot)) { $RepoRoot = Join-Path $PSScriptRoot '..' }
    $repo = Resolve-ExistingDirectory $RepoRoot 'RepoRoot'
    $evidence = Join-Path $repo '.omo/evidence/task-7-soulmod-completion'
    New-Item -ItemType Directory -Path $evidence -Force | Out-Null
    $script:StageEvidencePath = $evidence
    $script:StageLogPath = Join-Path $evidence 'parity-stage.log'
    $script:StageName = 'harness-start'
    $script:StageStartedTicks = [Diagnostics.Stopwatch]::GetTimestamp()
    Enter-Stage 'harness-start' ("overall=$OverallTimeoutSeconds cleanupReserve=$CleanupTimeoutSeconds stage=$StageTimeoutSeconds")
    if ([string]::IsNullOrWhiteSpace($InstalledGameRoot)) { $InstalledGameRoot = $env:SOULMOD_STEAM_GAME_ROOT }
    if ([string]::IsNullOrWhiteSpace($InstalledGameRoot)) { Fail 'SOURCE_ROOT_REQUIRED' 'InstalledGameRoot or SOULMOD_STEAM_GAME_ROOT must name the authoritative Steam DELTARUNE install.' }
    $script:InstalledGameRoot = Assert-AuthoritativeSteamInstallRoot (Resolve-ExistingDirectory $InstalledGameRoot 'InstalledGameRoot')
    Resolve-ExistingFile (Join-Path $script:InstalledGameRoot $ExecutableRelativePath) 'installed executable' | Out-Null
    Resolve-ExistingFile (Join-Path $script:InstalledGameRoot $DataWinRelativePath) 'installed data.win' | Out-Null
    if ([string]::IsNullOrWhiteSpace($RuntimeDllPath)) { $RuntimeDllPath = Join-Path $repo 'runtime/build/SoulMod.Runtime/Release/SoulMod.Runtime.dll' }
    if ([string]::IsNullOrWhiteSpace($RuntimeBuildIdentityPath)) { $RuntimeBuildIdentityPath = Join-Path $repo 'runtime/build/SoulMod.Runtime/SoulMod.Runtime.build-identity-Release.txt' }
    $runtimeDll = Resolve-ExistingFile $RuntimeDllPath 'promoted CMake SoulMod.Runtime.dll'
    $identity = Resolve-ExistingFile $RuntimeBuildIdentityPath 'promoted CMake build identity'
    Assert-PromotedIdentity $runtimeDll $identity
    $dotnet = (Get-Command 'dotnet.exe' -CommandType Application -ErrorAction SilentlyContinue)
    if ($null -eq $dotnet) { $dotnet = Get-Command 'dotnet' -CommandType Application -ErrorAction SilentlyContinue }
    if ($null -eq $dotnet) { Fail 'DOTNET_MISSING' '.NET SDK host is not on PATH.' }
    Assert-Dotnet8 $dotnet.Source
    if ($CleanupTimeoutSeconds -ge $OverallTimeoutSeconds) { Fail 'CONFIGURATION' 'CleanupTimeoutSeconds must be smaller than OverallTimeoutSeconds.' }
    $totalDeadlineTicks = New-MonotonicDeadline $OverallTimeoutSeconds
    $deadlineTicks = $totalDeadlineTicks - ([Diagnostics.Stopwatch]::Frequency * [Int64]$CleanupTimeoutSeconds)
    $summary.source = [ordered]@{ root = $script:InstalledGameRoot; policy = 'Steam app 1671210 manifest required; scratch/test_game forbidden' }
    $summary.deadline = [ordered]@{ clock = 'Stopwatch'; overallTimeoutSeconds = $OverallTimeoutSeconds; workTimeoutSeconds = $OverallTimeoutSeconds - $CleanupTimeoutSeconds; cleanupReserveSeconds = $CleanupTimeoutSeconds; workDeadlineTicks = $deadlineTicks; totalDeadlineTicks = $totalDeadlineTicks; scenarioTimeoutSeconds = $ScenarioTimeoutSeconds }
    $baseline = Get-Hashes $script:InstalledGameRoot $ExecutableRelativePath $DataWinRelativePath
    Write-Json (Join-Path $evidence 'installed-hashes-pre.json') $baseline
    $summary.gates += 'prerequisites:PASS'
    $summary.gates += 'promoted-build-identity:PASS'
    Enter-Stage 'prerequisites-pass' ("source=$script:InstalledGameRoot")

    $harnessRoot = Join-Path ([IO.Path]::GetTempPath()) ("soulmod-parity-" + [Guid]::NewGuid().ToString('N'))
    $executionRoot = Join-Path $harnessRoot 'execution-copy'
    $script:StageHarnessRoot = $harnessRoot
    $script:StageExecutionRoot = $executionRoot
    New-Item -ItemType Directory -Path $harnessRoot -Force | Out-Null
    $fixtureRoot = Resolve-ExistingDirectory (Join-Path $repo 'mods/runtime-proof') 'runtime proof fixture'
    Enter-Stage 'copy-start' ("harnessRoot=$harnessRoot")
    New-ExecutionCopy $dotnet.Source $repo $script:InstalledGameRoot $ExecutableRelativePath $DataWinRelativePath $executionRoot $harnessRoot $fixtureRoot $deadlineTicks $CopyOnly
    Enter-Stage 'copy-returned' 'execution-copy-runner exited; diagnostics follow'
    Copy-CopyDiagnosticsToEvidence $harnessRoot $evidence
    $summary.copyProbe = [ordered]@{ progress = (Join-Path $evidence 'execution-copy.progress.jsonl'); stdout = (Join-Path $evidence 'execution-copy.stdout.log'); stderr = (Join-Path $evidence 'execution-copy.stderr.log'); copyOnly = [bool]$CopyOnly }
    if ($CopyOnly) {
        Enter-Stage 'copy-only-complete' 'skipping Aurie deploy and scenarios'
        $after = Get-Hashes $script:InstalledGameRoot $ExecutableRelativePath $DataWinRelativePath
        Assert-HashesEqual $baseline $after 'copy-only probe'
        Write-Json (Join-Path $evidence 'installed-hashes-post.json') $after
        $summary.gates += 'production-execution-copy:PASS'
        $summary.status = 'PASS'
        $summary.oracleRetirement = 'NOT_ATTEMPTED_COPY_ONLY'
        return
    }
    if ([string]::IsNullOrWhiteSpace($AurieRoot)) { $AurieRoot = Join-Path $repo 'scratch/AurieFramework' }
    $aurieRoot = Resolve-ExistingDirectory $AurieRoot 'AurieRoot'
    $driverPath = Resolve-ExistingFile (Join-Path $repo 'tools/aurie_execution_copy_driver.ps1') 'managed execution-copy driver'
    $moduleDirectory = Join-Path $executionRoot 'mods/aurie'
    $nativeModuleDirectory = Join-Path $executionRoot 'mods/native'
    $modulePath = Join-Path $moduleDirectory 'SoulMod.Runtime.dll'
    $aurieCore = Resolve-ExistingFile (Join-Path $aurieRoot 'Aurie/x64/Release/AurieCore.dll') 'AurieCore runtime DLL'
    $yyToolkit = Resolve-ExistingFile (Join-Path $aurieRoot 'YYToolkit/x64/Release/YYToolkit.dll') 'YYToolkit Aurie module'
    New-Item -ItemType Directory -Path $moduleDirectory -Force | Out-Null
    New-Item -ItemType Directory -Path $nativeModuleDirectory -Force | Out-Null
    Enter-Stage 'deploy-start' ("moduleDirectory=$moduleDirectory")
    Copy-Item -LiteralPath $runtimeDll -Destination $modulePath -Force
    Enter-Stage 'deploy-runtime-landed' ("deployed=$modulePath")
    Copy-Item -LiteralPath $aurieCore -Destination (Join-Path $nativeModuleDirectory 'AurieCore.dll') -Force
    Enter-Stage 'deploy-auriecore-landed' 'AurieCore deployed to owned mods/native'
    Copy-Item -LiteralPath $yyToolkit -Destination (Join-Path $moduleDirectory 'YYToolkit.dll') -Force
    Enter-Stage 'deploy-yytoolkit-landed' 'YYToolkit deployed to owned mods/aurie'
    if ((Get-FileHash -LiteralPath $runtimeDll -Algorithm SHA256).Hash -ne (Get-FileHash -LiteralPath $modulePath -Algorithm SHA256).Hash) { Fail 'DEPLOYMENT_HASH_MISMATCH' 'The deployed module does not match the promoted CMake DLL.' }
    Enter-Stage 'deploy-hash-verified' 'deployed module hash matches promoted DLL'
    Write-Json (Join-Path $evidence 'promoted-dll-identity.json') ([ordered]@{ source = $runtimeDll; deployed = $modulePath; sha256 = (Get-FileHash -LiteralPath $runtimeDll -Algorithm SHA256).Hash; buildIdentity = $identity; identity = [string](Get-Content -LiteralPath $identity -Raw) })
    Enter-Stage 'identity-written' 'promoted-dll-identity.json persisted'
    $summary.gates += 'production-execution-copy:PASS'
    $summary.gates += 'promoted-dll-deployment:PASS'

    $crashDumpRoot = Join-Path $env:LOCALAPPDATA 'CrashDumps'
    New-Item -ItemType Directory -Path $crashDumpRoot -Force | Out-Null
    Enter-Stage 'scenario-setup' ("crashDumpRoot=$crashDumpRoot")
    $ko = Invoke-Scenario 'KO' $KoScenarioScriptPath $executionRoot $ExecutableRelativePath $modulePath (Join-Path $evidence 'ko-scenario.json') (Join-Path $evidence 'ko-checkpoint.png') (Join-Path $moduleDirectory 'SoulMod.Runtime.log') $crashDumpRoot $baseline $driverPath $aurieRoot $deadlineTicks
    Enter-Stage 'ko-complete' 'KO scenario returned'
    $summary.gates += 'ko-parity:PASS'
    $en = Invoke-Scenario 'EN' $EnScenarioScriptPath $executionRoot $ExecutableRelativePath $modulePath (Join-Path $evidence 'en-scenario.json') (Join-Path $evidence 'en-checkpoint.png') (Join-Path $moduleDirectory 'SoulMod.Runtime.log') $crashDumpRoot $baseline $driverPath $aurieRoot $deadlineTicks
    $summary.gates += 'en-control:PASS'
    $after = Get-Hashes $script:InstalledGameRoot $ExecutableRelativePath $DataWinRelativePath
    Assert-HashesEqual $baseline $after 'all parity scenarios'
    Write-Json (Join-Path $evidence 'installed-hashes-post.json') $after
    $summary.status = 'PASS'
    $summary.oracleRetirement = 'ELIGIBLE_ONLY_AFTER_HUMAN_REVIEW'
    $summary.ko = $ko
    $summary.en = $en
}
catch {
    $summary.status = 'BLOCKED'
    $summary.blocker = $_.Exception.Message
    $summary.oracleRetirement = 'RETAINED'
}
finally {
    if ($null -ne $harnessRoot -and $null -ne $evidence) {
        Copy-CopyDiagnosticsToEvidence $harnessRoot $evidence
    }
    if ($null -ne $executionRoot -and -not $KeepExecutionCopy) {
        try {
            $receipt = Remove-OwnedDirectoryBounded $executionRoot $totalDeadlineTicks 'execution copy'
            $summary.cleanup += [ordered]@{ stage = 'execution-copy'; status = 'PASS'; receipt = $receipt }
        } catch {
            $summary.status = 'BLOCKED'
            $summary.oracleRetirement = 'RETAINED'
            $summary.cleanup += [ordered]@{ stage = 'execution-copy'; status = 'FAIL'; error = $_.Exception.Message; path = $executionRoot }
        }
    }
    if ($null -ne $harnessRoot -and -not $KeepExecutionCopy) {
        try {
            $receipt = Remove-OwnedDirectoryBounded $harnessRoot $totalDeadlineTicks 'harness root'
            $summary.cleanup += [ordered]@{ stage = 'harness-root'; status = 'PASS'; receipt = $receipt }
        } catch {
            $summary.status = 'BLOCKED'
            $summary.oracleRetirement = 'RETAINED'
            $summary.cleanup += [ordered]@{ stage = 'harness-root'; status = 'FAIL'; error = $_.Exception.Message; path = $harnessRoot }
        }
    }
    if ($null -ne $evidence) {
        $summary.finishedUtc = [DateTime]::UtcNow.ToString('o')
        try {
            Write-JsonBounded (Join-Path $evidence 'parity-summary.json') $summary $totalDeadlineTicks
        } catch {
            $summary.status = 'BLOCKED'
            $summary.oracleRetirement = 'RETAINED'
            $summary.summaryPersistence = [ordered]@{ status = 'FAIL'; error = $_.Exception.Message }
            Write-Json (Join-Path $evidence 'parity-summary.json') $summary
        }
    }
}

if ($summary.status -ne 'PASS') {
    Write-Error $summary.blocker
    exit 1
}
Write-Host "[PASS] promoted runtime parity passed. Oracle retirement remains a separately reviewed destructive action."
exit 0
