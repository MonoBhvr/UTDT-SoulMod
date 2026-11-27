[CmdletBinding()]
param(
    [string] $RepoRoot,
    [string] $EvidenceDirectory,
    [string] $RuntimeBuildDirectory,
    [string] $LauncherOutputDirectory,
    [string] $RuntimeDllPath,
    [string] $RuntimeBuildIdentityPath,
    [string] $UmtWorkerPath,
    [string] $InstalledGameRoot,
    [string] $KoScenarioScriptPath,
    [string] $EnScenarioScriptPath,
    [string] $VisualScenarioCommand
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

function Fail([string] $Code, [string] $Message) {
    throw [InvalidOperationException]::new("ERROR[$Code] $Message")
}

function Add-Gate([string] $Name, [string] $Status, [string] $Detail, [string] $Log) {
    $script:Gates.Add([PSCustomObject]@{
            gate = $Name
            status = $Status
            detail = $Detail
            log = $Log
        }) | Out-Null
}

function Invoke-Gate([string] $Name, [scriptblock] $Action) {
    $log = Join-Path $script:RunDirectory ("{0}.log" -f $Name)
    try {
        $output = & $Action 2>&1
        $exitCode = $LASTEXITCODE
        $output | Out-File -LiteralPath $log -Encoding utf8
        if ($exitCode -ne 0) { Fail 'GATE_COMMAND_FAILED' "exit=$exitCode" }
        Add-Gate $Name 'PASS' 'command exited 0' $log
    } catch {
        $_ | Out-String | Out-File -LiteralPath $log -Append -Encoding utf8
        Add-Gate $Name 'FAIL' $_.Exception.Message $log
    }
}

function Invoke-NegativeGate([string] $Name, [scriptblock] $Action, [string] $RequiredDiagnostic) {
    $log = Join-Path $script:RunDirectory ("{0}.log" -f $Name)
    try {
        $output = & $Action 2>&1
        $exitCode = $LASTEXITCODE
        $text = $output | Out-String
        $text | Out-File -LiteralPath $log -Encoding utf8
        if ($exitCode -eq 0) { Fail 'NEGATIVE_GATE_ACCEPTED' 'expected command failure but it exited 0' }
        if ($text -notmatch [Regex]::Escape($RequiredDiagnostic)) {
            Fail 'NEGATIVE_GATE_DIAGNOSTIC_MISSING' "expected diagnostic: $RequiredDiagnostic"
        }
        Add-Gate $Name 'PASS' "rejected with $RequiredDiagnostic" $log
    } catch {
        $text = $_ | Out-String
        $text | Out-File -LiteralPath $log -Append -Encoding utf8
        if ($text -match [Regex]::Escape($RequiredDiagnostic)) {
            Add-Gate $Name 'PASS' "rejected with $RequiredDiagnostic" $log
        } else {
            Add-Gate $Name 'FAIL' $_.Exception.Message $log
        }
    }
}

function Add-BlockedGate([string] $Name, [string] $Detail) {
    $log = Join-Path $script:RunDirectory ("{0}.log" -f $Name)
    $Detail | Out-File -LiteralPath $log -Encoding utf8
    Add-Gate $Name 'BLOCKED' $Detail $log
}

function Get-InstallHashes([string] $Root) {
    $exe = Join-Path $Root 'DELTARUNE.exe'
    $data = Join-Path $Root 'data.win'
    if (-not (Test-Path -LiteralPath $exe -PathType Leaf) -or -not (Test-Path -LiteralPath $data -PathType Leaf)) {
        Fail 'GAME_FILES_MISSING' "expected DELTARUNE.exe and data.win under $Root"
    }
    return [ordered]@{
        root = (Get-Item -LiteralPath $Root).FullName
        executable = [ordered]@{ path = $exe; sha256 = (Get-FileHash -LiteralPath $exe -Algorithm SHA256).Hash }
        dataWin = [ordered]@{ path = $data; sha256 = (Get-FileHash -LiteralPath $data -Algorithm SHA256).Hash }
    }
}

try {
    if ([string]::IsNullOrWhiteSpace($RepoRoot)) { $RepoRoot = Join-Path $PSScriptRoot '..' }
    $script:RepoRoot = (Get-Item -LiteralPath $RepoRoot -ErrorAction Stop).FullName
    if ([string]::IsNullOrWhiteSpace($EvidenceDirectory)) { $EvidenceDirectory = Join-Path $script:RepoRoot '.omo/evidence/release-qualification' }
    if ([string]::IsNullOrWhiteSpace($RuntimeBuildDirectory)) { $RuntimeBuildDirectory = Join-Path $script:RepoRoot 'runtime/build-task27' }
    if ([string]::IsNullOrWhiteSpace($LauncherOutputDirectory)) { $LauncherOutputDirectory = Join-Path $script:RepoRoot 'converter/SoulMod.Launcher/bin/Release/net8.0-windows' }
    if ([string]::IsNullOrWhiteSpace($RuntimeDllPath)) { $RuntimeDllPath = Join-Path $RuntimeBuildDirectory 'SoulMod.Runtime/Release/SoulMod.Runtime.dll' }
    $script:RunDirectory = Join-Path $EvidenceDirectory ([DateTime]::UtcNow.ToString('yyyyMMddTHHmmssZ'))
    New-Item -ItemType Directory -Path $script:RunDirectory -Force | Out-Null
    $script:Gates = [System.Collections.Generic.List[object]]::new()
    $runStarted = [DateTime]::UtcNow.ToString('o')

    $hashesBefore = $null
    if ([string]::IsNullOrWhiteSpace($InstalledGameRoot)) {
        Add-BlockedGate 'installed-source-integrity' 'InstalledGameRoot was not supplied; provide a read-only install root to record EXE/data.win hashes before and after all gates.'
    } elseif (-not (Test-Path -LiteralPath $InstalledGameRoot -PathType Container)) {
        Add-BlockedGate 'installed-source-integrity' "InstalledGameRoot does not exist: $InstalledGameRoot"
    } else {
        try {
            $hashesBefore = Get-InstallHashes $InstalledGameRoot
            $hashesBefore | ConvertTo-Json -Depth 5 | Out-File -LiteralPath (Join-Path $script:RunDirectory 'installed-hashes-before.json') -Encoding utf8
            Add-Gate 'installed-source-integrity-before' 'PASS' 'recorded immutable installed EXE/data.win SHA-256 values' (Join-Path $script:RunDirectory 'installed-hashes-before.json')
        } catch {
            Add-BlockedGate 'installed-source-integrity' $_.Exception.Message
        }
    }

    $python = Get-Command 'python3.exe' -CommandType Application -ErrorAction SilentlyContinue
    if ($null -eq $python) { $python = Get-Command 'python.exe' -CommandType Application -ErrorAction SilentlyContinue }
    $pythonVersion = ''
    if ($null -ne $python) {
        try { $pythonVersion = (& $python.Source '--version' 2>&1 | Out-String) } catch { $pythonVersion = '' }
    }
    if ($null -eq $python -or $pythonVersion -notmatch '^Python ') {
        Add-BlockedGate 'package-contract' 'A usable Python 3 interpreter is unavailable on Windows PATH.'
        Add-BlockedGate 'runtime-source-map-and-negative-fixtures' 'A usable Python 3 interpreter is unavailable on Windows PATH.'
        Add-BlockedGate 'execution-copy-integrity-and-negative-fixtures' 'A usable Python 3 interpreter is unavailable on Windows PATH.'
        Add-BlockedGate 'execution-copy-hardening-and-negative-fixtures' 'A usable Python 3 interpreter is unavailable on Windows PATH.'
        Add-BlockedGate 'windows-build-contract' 'A usable Python 3 interpreter is unavailable on Windows PATH.'
    } else {
        Invoke-Gate 'package-contract' { & $python.Source (Join-Path $script:RepoRoot 'tools/package_contract_test.py') }
        Invoke-Gate 'runtime-source-map-and-negative-fixtures' { & $python.Source (Join-Path $script:RepoRoot 'tools/runtime_source_map_test.py') }
        Invoke-Gate 'execution-copy-integrity-and-negative-fixtures' { & $python.Source (Join-Path $script:RepoRoot 'tools/execution_copy_contract_test.py') }
        Invoke-Gate 'execution-copy-hardening-and-negative-fixtures' { & $python.Source (Join-Path $script:RepoRoot 'tools/execution_copy_hardening_test.py') }
        Invoke-Gate 'windows-build-contract' { & $python.Source (Join-Path $script:RepoRoot 'tools/build_windows_test.py') }
    }

    $dotnet = Get-Command 'dotnet.exe' -CommandType Application -ErrorAction SilentlyContinue
    if ($null -eq $dotnet) { $dotnet = Get-Command 'dotnet' -CommandType Application -ErrorAction SilentlyContinue }
    if ($null -eq $dotnet) {
        Add-BlockedGate 'managed-package-compatibility-cache' '.NET SDK host is unavailable.'
        Add-BlockedGate 'converter-deterministic-package-fixtures' '.NET SDK host is unavailable.'
        Add-BlockedGate 'managed-launcher-fail-closed' '.NET SDK host is unavailable.'
        Add-BlockedGate 'managed-csx-fail-closed' '.NET SDK host is unavailable.'
    } else {
        $converterTests = Join-Path $script:RepoRoot 'converter/SoulMod.Converter.Tests/SoulMod.Converter.Tests.csproj'
        $launcherTests = Join-Path $script:RepoRoot 'converter/SoulMod.Launcher.Tests/SoulMod.Launcher.Tests.csproj'
        if ([string]::IsNullOrWhiteSpace($UmtWorkerPath) -or -not (Test-Path -LiteralPath $UmtWorkerPath -PathType Leaf)) {
            Add-BlockedGate 'managed-package-compatibility-cache' 'Publish SoulMod.UmtWorker and supply -UmtWorkerPath; the converter test project fails closed without it.'
            Add-BlockedGate 'converter-deterministic-package-fixtures' 'Publish SoulMod.UmtWorker and supply -UmtWorkerPath; the converter test project fails closed without it.'
        } else {
            Invoke-Gate 'managed-package-compatibility-cache' {
                & $dotnet.Source test $converterTests -c Release --no-restore "-p:SoulModUmtWorkerPath=$UmtWorkerPath" --filter 'FullyQualifiedName~PackageArchiveCacheTests|FullyQualifiedName~CompatibilityResolverTests|FullyQualifiedName~RuntimeProofPackageTests'
            }
            Invoke-Gate 'converter-deterministic-package-fixtures' {
                & $dotnet.Source test $converterTests -c Release --no-restore "-p:SoulModUmtWorkerPath=$UmtWorkerPath" --filter 'FullyQualifiedName~CodeSemanticDiffTests'
            }
        }
        Invoke-Gate 'managed-launcher-fail-closed' { & $dotnet.Source test $launcherTests -c Release --no-restore }
        Invoke-Gate 'managed-csx-fail-closed' { & $dotnet.Source test $converterTests -c Release --no-restore --filter 'FullyQualifiedName~CsxImporterTests' }
    }

    if (-not (Test-Path -LiteralPath (Join-Path $RuntimeBuildDirectory 'CMakeCache.txt') -PathType Leaf)) {
        Add-BlockedGate 'native-runtime-conflict-and-profile' "CMake build directory is unavailable: $RuntimeBuildDirectory. Supply a fresh Release/x64 build directory."
    } else {
        $ctest = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\ctest.exe'
        if (-not (Test-Path -LiteralPath $ctest -PathType Leaf)) { $ctest = 'ctest.exe' }
        Invoke-Gate 'native-runtime-conflict-and-profile' {
            & $ctest --test-dir $RuntimeBuildDirectory -C Release --output-on-failure
        }
    }

    $releaseReady = (Test-Path -LiteralPath (Join-Path $LauncherOutputDirectory 'SoulMod.Launcher.exe') -PathType Leaf) -and (Test-Path -LiteralPath $RuntimeDllPath -PathType Leaf)
    if (-not $releaseReady) {
        Add-BlockedGate 'release-package-reproducibility' "Release inputs are missing. Require launcher output '$LauncherOutputDirectory' and runtime DLL '$RuntimeDllPath'."
        Add-BlockedGate 'release-package-leakage-negative' 'Skipped because a release archive could not be safely generated.'
    } else {
        $releaseOne = Join-Path $script:RunDirectory 'release-one'
        $releaseTwo = Join-Path $script:RunDirectory 'release-two'
        Invoke-Gate 'release-package-reproducibility' {
            New-Item -ItemType Directory -Path $releaseOne -Force | Out-Null
            New-Item -ItemType Directory -Path $releaseTwo -Force | Out-Null
            $makeRelease = Join-Path $script:RepoRoot 'tools/make_release.ps1'
            $validateRelease = Join-Path $script:RepoRoot 'tools/validate_release.ps1'
            & $makeRelease -RepoRoot $script:RepoRoot -OutputDirectory $releaseOne -Version '0.1.0' -LauncherOutputDirectory $LauncherOutputDirectory -RuntimeDllPath $RuntimeDllPath
            if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
            & $makeRelease -RepoRoot $script:RepoRoot -OutputDirectory $releaseTwo -Version '0.1.0' -LauncherOutputDirectory $LauncherOutputDirectory -RuntimeDllPath $RuntimeDllPath
            if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
            $one = Join-Path $releaseOne 'SoulMod-0.1.0.zip'
            $two = Join-Path $releaseTwo 'SoulMod-0.1.0.zip'
            $oneHash = (Get-FileHash -LiteralPath $one -Algorithm SHA256).Hash
            $twoHash = (Get-FileHash -LiteralPath $two -Algorithm SHA256).Hash
            if ($oneHash -ne $twoHash) { Fail 'REPRODUCIBILITY_FAILED' "identical inputs produced different archive hashes: $oneHash / $twoHash" }
            & $validateRelease -BundlePath $one -InstallDirectory (Join-Path $script:RunDirectory 'release-install-one')
            if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
            & $validateRelease -BundlePath $two -InstallDirectory (Join-Path $script:RunDirectory 'release-install-two')
            if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
            [ordered]@{ first = $oneHash; second = $twoHash; archive = $one } | ConvertTo-Json | Out-File -LiteralPath (Join-Path $script:RunDirectory 'reproducibility-hashes.json') -Encoding utf8
        }
        Invoke-NegativeGate 'release-package-leakage-negative' {
            $original = Join-Path $releaseOne 'SoulMod-0.1.0.zip'
            $tampered = Join-Path $script:RunDirectory 'leakage-negative.zip'
            Copy-Item -LiteralPath $original -Destination $tampered -Force
            Add-Type -AssemblyName System.IO.Compression.FileSystem
            $archive = [System.IO.Compression.ZipFile]::Open($tampered, [System.IO.Compression.ZipArchiveMode]::Update)
            try {
                $root = $archive.Entries[0].FullName.Split('/')[0]
                $entry = $archive.CreateEntry("$root/data.win")
                $writer = [System.IO.StreamWriter]::new($entry.Open())
                try { $writer.Write('forbidden-fixture') } finally { $writer.Dispose() }
            } finally { $archive.Dispose() }
            $hash = (Get-FileHash -LiteralPath $tampered -Algorithm SHA256).Hash.ToLowerInvariant()
            $companion = "$tampered.sha256"
            [System.IO.File]::WriteAllText($companion, "$hash  leakage-negative.zip`n")
            & (Join-Path $script:RepoRoot 'tools/validate_release.ps1') -BundlePath $tampered -ArchiveSha256Path $companion -InstallDirectory (Join-Path $script:RunDirectory 'leakage-negative-install')
        } 'ERROR[LEAKAGE_GAME_FILE]'
    }

    $genericScenario = Join-Path $script:RepoRoot 'tools/generic_ko_en_scenario.ps1'
    if ([string]::IsNullOrWhiteSpace($KoScenarioScriptPath)) { $KoScenarioScriptPath = $genericScenario }
    if ([string]::IsNullOrWhiteSpace($EnScenarioScriptPath)) { $EnScenarioScriptPath = $genericScenario }
    if (-not (Test-Path -LiteralPath $KoScenarioScriptPath -PathType Leaf) -or -not (Test-Path -LiteralPath $EnScenarioScriptPath -PathType Leaf)) {
        Add-BlockedGate 'live-ko-en-parity-and-clean-exit' "Repository-native KO/EN scenario scripts are unavailable: KO=$KoScenarioScriptPath EN=$EnScenarioScriptPath"
    } elseif ([string]::IsNullOrWhiteSpace($InstalledGameRoot) -or -not (Test-Path -LiteralPath $InstalledGameRoot -PathType Container) -or -not (Test-Path -LiteralPath $RuntimeDllPath -PathType Leaf)) {
        Add-BlockedGate 'live-ko-en-parity-and-clean-exit' 'InstalledGameRoot and RuntimeDllPath must identify available real-game prerequisites before parity can run.'
    } else {
        if ([string]::IsNullOrWhiteSpace($RuntimeBuildIdentityPath)) { $RuntimeBuildIdentityPath = Join-Path (Split-Path -Parent (Split-Path -Parent $RuntimeDllPath)) 'SoulMod.Runtime.build-identity-Release.txt' }
        if (-not (Test-Path -LiteralPath $RuntimeBuildIdentityPath -PathType Leaf)) {
            Add-BlockedGate 'live-ko-en-parity-and-clean-exit' "Runtime build identity is missing: $RuntimeBuildIdentityPath"
        } else {
            Invoke-Gate 'live-ko-en-parity-and-clean-exit' {
                & (Join-Path $script:RepoRoot 'tools/parity_qa.ps1') -RepoRoot $script:RepoRoot -InstalledGameRoot $InstalledGameRoot -RuntimeDllPath $RuntimeDllPath -RuntimeBuildIdentityPath $RuntimeBuildIdentityPath -KoScenarioScriptPath $KoScenarioScriptPath -EnScenarioScriptPath $EnScenarioScriptPath
            }
        }
    }
    if ([string]::IsNullOrWhiteSpace($VisualScenarioCommand)) {
        Add-BlockedGate 'named-checkpoint-visual-regression' 'No authentic visual scenario command or reference screenshots are available. Provide named-checkpoint capture and comparison inputs; synthetic screenshots are forbidden.'
    } else {
        Add-BlockedGate 'named-checkpoint-visual-regression' 'A scenario command alone is insufficient: provide authentic reference screenshots and a reviewed visual comparison command.'
    }
    $parityGate = $script:Gates | Where-Object { $_.gate -eq 'live-ko-en-parity-and-clean-exit' } | Select-Object -Last 1
    if ($null -ne $parityGate -and $parityGate.status -eq 'PASS') {
        Add-Gate 'safe-aurie-launcher-deployment' 'PASS' 'ManagedLauncherRuntime routes only a managed copy to the repository-owned scenario driver; no installed executable is a patch target.' (Join-Path $script:RunDirectory 'live-ko-en-parity-and-clean-exit.log')
    } else {
        Add-BlockedGate 'safe-aurie-launcher-deployment' 'Managed-copy deployment remains unverified until the explicit KO and EN scenario scripts complete through the repository-owned driver.'
    }

    if ($null -ne $hashesBefore) {
        try {
            $hashesAfter = Get-InstallHashes $InstalledGameRoot
            $hashesAfter | ConvertTo-Json -Depth 5 | Out-File -LiteralPath (Join-Path $script:RunDirectory 'installed-hashes-after.json') -Encoding utf8
            if ($hashesBefore.executable.sha256 -ne $hashesAfter.executable.sha256 -or $hashesBefore.dataWin.sha256 -ne $hashesAfter.dataWin.sha256) {
                Add-Gate 'installed-source-integrity-after' 'FAIL' 'installed EXE/data.win hash changed during qualification' (Join-Path $script:RunDirectory 'installed-hashes-after.json')
            } else {
                Add-Gate 'installed-source-integrity-after' 'PASS' 'installed EXE/data.win hashes are unchanged across all locally executed gates' (Join-Path $script:RunDirectory 'installed-hashes-after.json')
            }
        } catch {
            Add-BlockedGate 'installed-source-integrity-after' $_.Exception.Message
        }
    }

    $summary = [ordered]@{
        startedUtc = $runStarted
        finishedUtc = [DateTime]::UtcNow.ToString('o')
        status = if (($script:Gates | Where-Object { $_.status -ne 'PASS' }).Count -eq 0) { 'PASS' } else { 'NOT_QUALIFIED' }
        gates = $script:Gates
        cleanup = @('No game process, installed game file, scratch oracle, or execution-copy deployment was created by this matrix runner.')
    }
    $summary | ConvertTo-Json -Depth 6 | Out-File -LiteralPath (Join-Path $script:RunDirectory 'summary.json') -Encoding utf8
    $script:Gates | Format-Table gate, status, detail -AutoSize
    Write-Host "EVIDENCE_DIRECTORY|$script:RunDirectory"
    if ($summary.status -ne 'PASS') { exit 1 }
    exit 0
} catch {
    Write-Error $_.Exception.Message
    exit 1
}
