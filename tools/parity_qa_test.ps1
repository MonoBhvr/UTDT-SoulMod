[CmdletBinding()]
param()

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$repoRoot = Split-Path -Parent $PSScriptRoot
$modulePath = Join-Path $PSScriptRoot 'parity_harness.psm1'
$tempRoots = @()

function Assert-True([bool] $Condition, [string] $Message) {
    if (-not $Condition) { throw $Message }
}

function Assert-ThrowsCode([scriptblock] $Action, [string] $Code) {
    try {
        & $Action
    } catch {
        Assert-True $_.Exception.Message.Contains("ERROR[$Code]") "Expected ERROR[$Code], got: $($_.Exception.Message)"
        return
    }
    throw "Expected ERROR[$Code], but the action succeeded."
}

try {
    Import-Module $modulePath -Force

    $identityRoot = Join-Path ([IO.Path]::GetTempPath()) ("soulmod-parity-harness-test-" + [Guid]::NewGuid().ToString('N'))
    $tempRoots += $identityRoot
    New-Item -ItemType Directory -Path $identityRoot | Out-Null
    $runtimeDll = Join-Path $identityRoot 'SoulMod.Runtime.dll'
    $staleIdentity = Join-Path $identityRoot 'stale-identity.txt'
    Set-Content -LiteralPath $runtimeDll -Value 'fixture' -Encoding ASCII
    Set-Content -LiteralPath $staleIdentity -Value @("binary=$(Join-Path $identityRoot 'Old.Runtime.dll')", 'target=SoulMod.Runtime', 'core_objects=fixture.obj') -Encoding ASCII

    Assert-ThrowsCode { Assert-PromotedIdentity -DllPath $runtimeDll -IdentityPath $staleIdentity } 'BUILD_IDENTITY_MISMATCH'

    Assert-True ((Get-Command Remove-JsonDecoration -ErrorAction SilentlyContinue) -ne $null) 'Harness module must export the JSON ETS-decoration sanitizer.'
    Assert-True ((Get-Command ConvertTo-SafeJson -ErrorAction SilentlyContinue) -ne $null) 'Harness module must export the bounded JSON writer.'
    Assert-True ((Get-Command Start-ManagedProcess -ErrorAction SilentlyContinue) -ne $null) 'Harness module must export the handle-valid spawn seam.'
    Assert-True ((Get-Command Get-ProcessExitCode -ErrorAction SilentlyContinue) -ne $null) 'Harness module must export the fail-closed exit-code reader.'
    $moduleText = Get-Content -LiteralPath $modulePath -Raw
    Assert-True ($moduleText -notmatch 'Start-Process') 'Harness module must not use hollow Start-Process handles for exit-code decisions.'
    $jsonRoot = Join-Path ([IO.Path]::GetTempPath()) ("soulmod-json-regression-" + [Guid]::NewGuid().ToString('N'))
    $tempRoots += $jsonRoot
    New-Item -ItemType Directory -Path $jsonRoot | Out-Null
    $identityFixture = Join-Path $jsonRoot 'build-identity-fixture.txt'
    Set-Content -LiteralPath $identityFixture -Value @('target=SoulMod.Runtime', 'binary=D:/UTDT-SoulMod/runtime/build/SoulMod.Runtime/Release/SoulMod.Runtime.dll', 'core_objects=D:/a.obj;D:/b.obj;D:/c/d.obj', 'sources=src/dllmain.cpp;src/ModLoader.cpp') -Encoding ASCII
    $decoratedRaw = Get-Content -LiteralPath $identityFixture -Raw
    $decoratedFirst = (Get-Content -LiteralPath $identityFixture)[0]
    Assert-True (@($decoratedRaw.PSObject.Properties).Count -gt 0) 'Regression fixture must carry the provider ETS decoration that triggers the ConvertTo-Json spin.'
    Assert-True (@($decoratedFirst.PSObject.Properties).Count -gt 0) 'Regression fixture line must carry the ETS decoration that triggers the ConvertTo-Json spin.'
    $regressionValue = [ordered]@{ source = 'D:/x.dll'; deployed = 'C:/y.dll'; sha256 = '27DAF760'; identity = $decoratedRaw; firstLine = $decoratedFirst }
    $safeJson = ConvertTo-SafeJson $regressionValue
    Assert-True ($safeJson -match 'target=SoulMod\.Runtime') 'Safe JSON must preserve the decorated identity content.'
    $pureJson = [ordered]@{ source = 'D:/x.dll'; deployed = 'C:/y.dll'; sha256 = '27DAF760'; identity = [string]$decoratedRaw; firstLine = [string]$decoratedFirst } | ConvertTo-Json -Depth 8
    Assert-True ($safeJson -eq $pureJson) 'Safe JSON must equal pure-string JSON exactly.'
    $roundTrip = $safeJson | ConvertFrom-Json
    Assert-True ($roundTrip.identity.Contains('core_objects=D:/a.obj')) 'Safe JSON must round-trip the decorated identity content.'
    $safeCompact = ConvertTo-SafeJson $regressionValue -Compress
    Assert-True ($safeCompact -notmatch "`r?`n") 'Safe JSON -Compress must stay single-line for JSONL progress receipts.'

    $missingReceipt = Join-Path $identityRoot 'missing-scenario.json'
    Assert-ThrowsCode { Assert-ScenarioReceipt -Name 'KO' -ReceiptPath $missingReceipt -ModulePath $runtimeDll } 'SCENARIO_EVIDENCE_MISSING'

    $driver = Join-Path $repoRoot 'tools/aurie_execution_copy_driver.ps1'
    $driverParseTokens = $null
    $driverParseErrors = $null
    [System.Management.Automation.Language.Parser]::ParseFile($driver, [ref]$driverParseTokens, [ref]$driverParseErrors) | Out-Null
    Assert-True ($driverParseErrors.Count -eq 0) 'Aurie execution-copy driver has PowerShell syntax errors.'
    $driverText = Get-Content -LiteralPath $driver -Raw
    Assert-True ($driverText -notmatch 'AutomationCommand') 'Aurie execution-copy driver must not execute caller-supplied command text.'
    Assert-True ($driverText -match 'AutomationScriptPath') 'Aurie execution-copy driver must require a caller-supplied scenario script path.'
    Assert-True ($driverText -match '\[string\]\s*\$ExecutionRoot') 'Aurie execution-copy driver must require an explicit execution root.'
    Assert-True ($driverText -match "'-ExecutionRoot'") 'Aurie execution-copy driver must pass the execution root to the scenario script.'
    Assert-True ($driverText -match 'Assert-ManagedExecutionCopy') 'Aurie execution-copy driver must prove execution-copy ownership before patching.'
    Assert-True ($driverText -match 'Stop-ProcessTree') 'Aurie execution-copy driver must clean process trees after a scenario failure or timeout.'
    Assert-True ($driverText -match 'DeadlineTicks') 'Aurie execution-copy driver must receive the parent monotonic deadline.'
    Assert-True ($driverText -match 'Get-RemainingMilliseconds') 'Aurie execution-copy driver must consume parent remaining time for automation and exit.'
    Assert-True ($driverText -match "Fail 'AURIE_UNPATCH_FAILED'") 'Aurie execution-copy driver must fail if removal does not restore the copy executable hash.'
    Assert-True ($driverText -match 'prepatch-backup') 'Aurie execution-copy driver must retain a managed-copy-only byte backup before patching.'
    Assert-True ($driverText -match 'Copy-Item -LiteralPath \$prepatchBackup -Destination \$exe -Force') 'Aurie execution-copy driver must byte-restore the disposable executable after mandatory unpatch.'
    Assert-True ($driverText -match 'Set-OwnedLanguageConfiguration') 'Aurie execution-copy driver must establish scenario language state before launching the disposable game.'
    Assert-True ($driverText -match 'Join-Path \$Root ''config\.ini''') 'Aurie execution-copy driver must write language configuration only under the owned execution root.'
    Assert-True ($driverText -match "'ja'") 'Aurie execution-copy driver must establish ja for the KO runtime-proof selector.'
    Assert-True ($driverText -match "'-LanguageConfigurationPath'") 'Aurie execution-copy driver must pass the verified owned configuration path to the scenario receipt contract.'
    $parityText = Get-Content -LiteralPath (Join-Path $repoRoot 'tools/parity_qa.ps1') -Raw
    $parityParseTokens = $null
    $parityParseErrors = $null
    [System.Management.Automation.Language.Parser]::ParseFile((Join-Path $repoRoot 'tools/parity_qa.ps1'), [ref]$parityParseTokens, [ref]$parityParseErrors) | Out-Null
    Assert-True ($parityParseErrors.Count -eq 0) 'Parity runner has PowerShell syntax errors.'
    Assert-True ($parityText -notmatch 'KoScenarioCommand|EnScenarioCommand') 'Parity runner must not accept caller-supplied command text.'
    Assert-True ($parityText -match 'KoScenarioScriptPath|EnScenarioScriptPath') 'Parity runner must require explicit scenario script paths.'
    Assert-True ($parityText -match "'-ExecutionRoot'") 'Parity runner must pass the execution root to the generic scenario contract.'
    Assert-True ($parityText -match 'OUTER_DEADLINE_EXCEEDED') 'Parity runner must bound the managed execution-copy process tree with the outer deadline.'
    Assert-True ($parityText -match 'New-MonotonicDeadline') 'Parity runner must create one monotonic deadline for the complete managed-copy run.'
    Assert-True ($parityText -match 'Get-RemainingMilliseconds') 'Parity runner must consume remaining deadline time rather than reset stage budgets.'
    Assert-True ($parityText -match 'OverallTimeoutSeconds = 2700') 'Parity runner must default to a materially longer 45-minute overall bound.'
    Assert-True ($parityText -match 'CleanupTimeoutSeconds = 120') 'Parity runner must reserve a bounded cleanup interval from the total deadline.'
    Assert-True ($parityText -match 'totalDeadlineTicks') 'Parity runner must use the total deadline for cleanup and summary persistence.'
    Assert-True ($parityText -match 'Assert-AuthoritativeSteamInstallRoot') 'Parity runner must validate Steam provenance before copying.'
    Assert-True ($parityText -match 'SOURCE_ROOT_FORBIDDEN') 'Parity runner must reject scratch/test_game as a parity source.'
    Assert-True ($parityText -match 'appmanifest_1671210\.acf') 'Parity runner must require the Steam DELTARUNE app manifest.'
    Assert-True ($parityText -match 'SOULMOD_PARITY_STEAM_SOURCE_ROOT') 'The child copy runner must consume the parent-bound authoritative Steam source.'
    Assert-True ($parityText -match 'SOULMOD_PARITY_EXITCODE_PATH') 'The child copy runner must persist its exit code through an explicit parent-bound receipt path.'
    Assert-True ($parityText -notmatch '\$InstalledGameRoot = Join-Path \$repo ''scratch/test_game''') 'Parity runner must not default InstalledGameRoot to scratch/test_game.'
    Assert-True ($parityText -match 'OUTER_DEADLINE_EXCEEDED') 'Parity runner must persist structured outer-deadline failure evidence.'
    Assert-True ($parityText -match '\.soulmod-copy-manifest\.json') 'Parity runner must require execution-copy ownership proof after its managed process exits.'
    Assert-True ($parityText -match 'ConvertTo-ProcessArgument') 'Parity runner must quote execution-copy arguments containing spaces.'
    Assert-True ($parityText -match 'PackageBuilder\.PackDirectory') 'Parity runner must pack the runtime proof through the canonical archive contract.'
    Assert-True ($parityText -match 'PackageArchiveCache') 'Parity runner must deploy the verified package cache root consumed by ModLoader.'
    Assert-True ($parityText -match '\[switch\]\s*\$CopyOnly') 'Parity runner must expose a copy-only probe that skips package/deployment and scenarios.'
    Assert-True ($parityText -match 'Get-TreeProgress') 'Parity runner must enumerate source and staging tree progress during copy diagnosis.'
    Assert-True ($parityText -match 'execution-copy\.progress\.jsonl') 'Parity runner must persist timestamped copy-stage progress receipts.'
    Assert-True ($parityText -match 'COPY_RUNNER\|') 'Generated copy runner must emit startup and PrepareCopy outcome markers.'
    Assert-True ($parityText -notmatch '\(if \(') 'Parity runner must not use invalid inline if expressions at PowerShell command argument positions.'
    Assert-True ($parityText -match 'execution-copy\.exitcode') 'Parity runner must read the copy-runner exit-code receipt instead of a hollow Start-Process handle.'
    Assert-True ($parityText -match 'return Complete\(') 'Generated copy runner must persist its exit code receipt on every return path.'
    Assert-True ($parityText -match 'without writing its exit-code receipt') 'Parity runner must fail closed when the copy-runner receipt is absent.'
    Assert-True ($parityText -match '\$runner\.WaitForExit\(\)') 'Parity runner must complete redirected child streams before reading its exit code.'
    Assert-True ($parityText -match '\(Get-RemainingMilliseconds \$DeadlineTicks\) -le 0') 'Parity runner must parenthesize deadline comparisons rather than pass comparison tokens as function arguments.'
    Assert-True ($parityText -match 'Start-ManagedProcess') 'Parity runner must spawn bounded children through the handle-valid .NET seam.'
    Assert-True ($parityText -match 'Get-ProcessExitCode') 'Parity runner must fail closed instead of trusting a hollow exit-code read.'
    Assert-True ($driverText -match 'Start-ManagedProcess') 'Aurie driver must spawn patcher and game through the handle-valid .NET seam.'
    Assert-True ($driverText -match 'Get-ProcessExitCode') 'Aurie driver must fail closed instead of trusting a hollow exit-code read.'
    Assert-True ($driverText -notmatch 'Start-Process') 'Aurie driver must not use hollow Start-Process handles for exit-code decisions.'
    Assert-True ($parityText -match 'Copy-CopyDiagnosticsToEvidence') 'Parity runner must retain copy diagnostics outside the cleaned harness root.'
    Assert-True ($parityText -match 'Remove-Item -LiteralPath \$Path -Recurse -Force -ErrorAction Stop') 'Parity runner must deterministically remove its owned copy root.'
    Assert-True ($parityText -match 'Write-Json \$Path \$Value') 'Parity runner must persist its summary without a PowerShell child argument-flattening seam.'
    Assert-True ($parityText -match 'manager-pre-copy-validation-or-staging-create') 'Parity runner must distinguish pre-copy validation from staging/copy progression.'
    Assert-True ($parityText -match 'post-copy-source-or-copy-manifest-hashing-or-promotion') 'Parity runner must distinguish completed file transfer from post-copy hashing or promotion.'
    Assert-True ($parityText -notmatch 'Copy-Item -LiteralPath \$fixtureRoot') 'Parity runner must not deploy a raw package directory without canonical archive identity.'
    Assert-True ($parityText -match 'sourceLanguageConfiguration') 'Parity runner must hash any source-root language configuration before and after the probe.'
    Assert-True ($parityText -match 'ConvertTo-SafeJson') 'Parity runner must serialize JSON through the ETS-decoration-safe writer.'
    Assert-True ($parityText -match 'Import-Module \(Join-Path \$PSScriptRoot ''parity_harness\.psm1''\) -Force') 'Parity runner must import the shared harness guards without narrowing module exports.'
    Assert-True ($driverText -match 'Import-Module \(Join-Path \$PSScriptRoot ''parity_harness\.psm1''\) -Force') 'Aurie driver must import the shared harness guards without narrowing module exports.'
    Assert-True ($parityText -match '\[string\]\(Get-Content -LiteralPath \$identity -Raw\)') 'Parity runner must store a pure string for the promoted build identity.'
    Assert-True ($parityText -match 'StageTimeoutSeconds = 300') 'Parity runner must default to a 300-second hard stage bound.'
    Assert-True ($parityText -match "Fail 'STAGE_TIMEOUT'") 'Parity runner must fail closed with STAGE_TIMEOUT instead of spinning.'
    Assert-True ($parityText -match 'Get-LastStageFile') 'Stage timeout evidence must name the last written file.'
    Assert-True ($parityText -match 'parity-stage\.log') 'Parity runner must persist UTC stage markers outside the cleaned harness root.'
    Assert-True ($parityText -match "Enter-Stage 'deploy-runtime-landed'") 'Parity runner must mark each Aurie deploy landing.'
    Assert-True ($parityText -match "Enter-Stage 'identity-written'") 'Parity runner must mark identity persistence between deploy and scenario.'
    Assert-True ($parityText -match "Enter-Stage 'scenario-setup'") 'Parity runner must mark scenario setup before driver spawn.'
    Assert-True ($parityText -match 'driver-spawned-') 'Parity runner must mark driver spawn between setup and game launch.'
    Assert-True ($driverText -match 'driver-stage\.log') 'Aurie driver must persist UTC start markers inside the owned root.'
    Assert-True ($driverText -match "'game-launched'") 'Aurie driver must mark game launch between patch install and automation.'
    $runtimeProofManifest = Get-Content -LiteralPath (Join-Path $repoRoot 'mods/runtime-proof/manifest.json') -Raw | ConvertFrom-Json
    Assert-True ($runtimeProofManifest.targetFile -eq 'data.win') 'Runtime-proof package must target the execution-copy data.win consumed by ModLoader.'
    Assert-True ($runtimeProofManifest.targetDataSha256 -eq '82a7041a530407c5f17e439a97bdf53e4a24e30775a7ecbc2879369b9d2441d6') 'Runtime-proof package must fingerprint the immutable Steam-source data.win used by parity QA.'
    $genericScenario = Join-Path $repoRoot 'tools/generic_ko_en_scenario.ps1'
    Assert-True (Test-Path -LiteralPath $genericScenario -PathType Leaf) 'Repository-native generic KO/EN scenario script is missing.'
    $scenarioParseTokens = $null
    $scenarioParseErrors = $null
    [System.Management.Automation.Language.Parser]::ParseFile($genericScenario, [ref]$scenarioParseTokens, [ref]$scenarioParseErrors) | Out-Null
    Assert-True ($scenarioParseErrors.Count -eq 0) 'Generic KO/EN scenario script has PowerShell syntax errors.'
    $scenarioText = Get-Content -LiteralPath $genericScenario -Raw
    Assert-True ($scenarioText -match 'CopyFromScreen') 'Generic KO/EN scenario must capture a real window screenshot.'
    Assert-True ($scenarioText -match 'Windows\.Media\.Ocr\.OcrEngine') 'Generic KO/EN scenario must probe the installed Windows OCR runtime.'
    Assert-True ($scenarioText -match 'UIAutomationClient') 'Generic KO/EN scenario must probe the game accessibility tree.'
    Assert-True ($scenarioText -match 'GetWindowRect') 'Generic KO/EN scenario must capture the game window bounds rather than the whole desktop.'
    Assert-True ($scenarioText -match 'GetWindowThreadProcessId') 'Generic KO/EN scenario must bind its captured top-level window to the disposable game PID.'
    Assert-True ($scenarioText -match 'YYGameMakerYY') 'Generic KO/EN scenario must select the GameMaker render window rather than a toolkit console.'
    Assert-True ($scenarioText -match 'KO_GUARDED_RESTART_NOT_OBSERVED') 'Generic KO/EN scenario must not authenticate incidental Hangul without the KO runtime readiness restart.'
    Assert-True ($scenarioText -match '\[string\]\s*\$LanguageConfigurationPath') 'Generic KO/EN scenario must receive the owned pre-launch language configuration path.'
    Assert-True ($scenarioText -match 'languageState') 'Generic KO/EN scenario must record the requested and verified language state in its receipt.'
    Assert-True ($scenarioText -match 'LANGUAGE_CONFIGURATION_NOT_VERIFIED') 'Generic KO/EN scenario must fail closed when owned language configuration cannot be read back.'
    Assert-True ($parityText -match '\$expectedLanguage = if \(\$Name -eq ''KO''\) \{ ''ja'' \}') 'Parity runner must require ja language-state evidence for KO.'
    Assert-True ($parityText -match 'Assert-ScenarioReceipt') 'Parity runner must validate receipts through the shared receipt contract.'
    Assert-True ($moduleText -match "Fail 'LANGUAGE_CONFIGURATION_NOT_VERIFIED'") 'Shared receipt contract must reject receipts without verified owned language state.'
    Assert-True ($scenarioText -match 'observationStatus') 'Generic KO/EN scenario must emit a structured observation status.'
    Assert-True ($scenarioText -match 'probeResults') 'Generic KO/EN scenario must retain concrete machine-verifiable probe results.'
    Assert-True ($scenarioText -match 'loadedModulePaths') 'Generic KO/EN scenario must retain exact loaded-module paths.'
    Assert-True ($scenarioText -match 'aurie\.log') 'Generic KO/EN scenario must retain the Aurie loader log.'
    Assert-True ($scenarioText -match 'OcrTimeoutSeconds') 'Generic KO/EN scenario must declare a dedicated OCR timeout.'
    Assert-True ($scenarioText -match 'taskkill\.exe') 'Generic KO/EN scenario must terminate a timed-out OCR process tree.'
    Assert-True ($scenarioText -match 'OCR_TIMEOUT') 'Generic KO/EN scenario must report bounded OCR timeout distinctly.'
    Assert-True ($scenarioText -match 'OCR_LANGUAGE_UNAVAILABLE') 'Generic KO/EN scenario must report unavailable OCR language distinctly.'
    Assert-True ($scenarioText -notmatch '\$task\.Wait\(\)') 'Generic KO/EN scenario must not wait indefinitely on WinRT operations.'
    Assert-True ($scenarioText -notmatch '\$worker\.WaitForExit\(\)') 'Generic KO/EN scenario must not wait indefinitely after terminating a timed-out OCR worker.'
    Assert-True ($scenarioText -match 'MODULE_PROBE_TIMEOUT') 'Generic KO/EN scenario must report a bounded module-probe timeout distinctly.'
    Assert-True ($scenarioText -match 'FILE_READ_TIMEOUT') 'Generic KO/EN scenario must bound runtime and loader log reads.'
    Assert-True ($scenarioText -match 'RECEIPT_WRITE_TIMEOUT') 'Generic KO/EN scenario must bound receipt persistence.'
    Assert-True ($scenarioText -match 'Stopwatch') 'Generic KO/EN scenario must retain elapsed-time evidence for bounded operations.'
    Assert-True ($scenarioText -match "'ModuleProbe'|'CloseGame'") 'Generic KO/EN scenario must isolate native process inspection and close requests in killable workers.'
    Assert-True ($scenarioText.IndexOf('function Invoke-WindowsOcr', [StringComparison]::Ordinal) -lt $scenarioText.IndexOf('if ($OcrWorker)', [StringComparison]::Ordinal)) 'Generic KO/EN scenario must define its OCR routine before the worker entry point invokes it.'
    Assert-True ($scenarioText.IndexOf('$receipt.probeResults.module =', [StringComparison]::Ordinal) -lt $scenarioText.IndexOf('$receipt.probeResults.ocr =', [StringComparison]::Ordinal)) 'Generic KO/EN scenario must capture module evidence before optional OCR.'
    Assert-True ($scenarioText -match 'blockedReasons') 'Generic KO/EN scenario must explain why authentication was blocked.'
    Assert-True ($scenarioText -notmatch "Fail 'OBSERVED_TEXT_UNAVAILABLE'") 'Generic KO/EN scenario must not retain an unconditional observed-text failure.'
    Assert-True ($scenarioText -match 'SendKeys') 'Generic KO/EN scenario must implement the documented Enter/Z checkpoint-entry action.'
    Assert-True ($scenarioText -match 'Import-Module \(Join-Path \$PSScriptRoot ''parity_harness\.psm1''\) -Force') 'Generic KO/EN scenario must import the shared managed-spawn guards.'
    Assert-True ($scenarioText -match '''-LanguageConfigurationPath'', \$LanguageConfigurationPath') 'Generic KO/EN scenario must pass -LanguageConfigurationPath through every internal worker invocation.'
    Assert-True ($scenarioText -match 'Start-ManagedProcess') 'Generic KO/EN scenario must spawn workers through the handle-valid managed seam.'
    Assert-True ($scenarioText -match 'Get-ProcessExitCode|Get-WorkerExitCodeFailClosed') 'Generic KO/EN scenario must fail closed instead of trusting a hollow exit-code read.'
    Assert-True ($scenarioText -notmatch 'Start-Process') 'Generic KO/EN scenario must not use hollow Start-Process handles for exit decisions.'
    Assert-True ($scenarioText -notmatch '\$worker\.ExitCode') 'Generic KO/EN scenario must not read ExitCode off a possibly hollow handle.'
    Assert-True ($scenarioText -match 'EXIT_CODE_UNAVAILABLE') 'Generic KO/EN scenario must fail closed with stage plus command plus timeout when the exit code is null.'
    Assert-True ($scenarioText -match 'Write-WorkerStage') 'Generic KO/EN scenario must emit UTC stage markers around worker start and finish.'
    Assert-True ($parityText -match 'if \(Test-Path -LiteralPath \$copyScreenshot -PathType Leaf\) \{ Copy-Item') 'Parity runner must preserve a real failure capture before rejecting an incomplete scenario.'
    Assert-True ((Get-Command Measure-TranslationHit -ErrorAction SilentlyContinue) -ne $null) 'Harness module must export the runtime-log translation-hit counter.'
    Assert-True ((Get-Command Test-RuntimeLogFreshness -ErrorAction SilentlyContinue) -ne $null) 'Harness module must export the runtime-log freshness and run-binding probe.'
    Assert-True ($scenarioText -match 'translationHit') 'Generic KO/EN scenario must carry a verifiable translation-hit count in its receipt.'
    Assert-True ($scenarioText -match 'Measure-TranslationHit') 'Generic KO/EN scenario must count translation hits from the owned runtime log.'
    Assert-True ($scenarioText -match 'Test-RuntimeLogFreshness') 'Generic KO/EN scenario must reject stale or unbound runtime logs.'
    Assert-True ($scenarioText -match 'TRANSLATION_HIT_NOT_OBSERVED') 'Generic KO/EN scenario must block KO authentication without runtime replacement hits.'
    Assert-True ($scenarioText -match 'RUNTIME_LOG_STALE_OR_UNBOUND') 'Generic KO/EN scenario must block KO authentication on a stale or unbound runtime log.'
    Assert-True ($scenarioText -match 'CHECKPOINT_NOT_IDENTIFIED') 'Generic KO/EN scenario must block authentication without identified checkpoint evidence.'
    Assert-True ($scenarioText -match 'checkpointEvidence') 'Generic KO/EN scenario must record identified checkpoint evidence instead of the hardcoded label alone.'
    Assert-True ($parityText -match 'MinimumTranslationHit') 'Parity runner must enforce a minimum translation-hit count for KO receipts.'
    Assert-True ($parityText -match 'RequireCheckpointIdentification') 'Parity runner must require identified checkpoint evidence.'
    Assert-True ($parityText -match 'TRANSLATION_HIT_NOT_OBSERVED') 'Parity runner must block KO receipts without runtime replacement hits.'
    Assert-True ($moduleText -match "Fail 'CHECKPOINT_NOT_IDENTIFIED'") 'Shared receipt contract must block receipts without identified checkpoint evidence.'
    Assert-True ($parityText -match 'Measure-TranslationHit') 'Parity runner must verify translation hits from the owned runtime log independently.'

    $driverRoot = Join-Path ([IO.Path]::GetTempPath()) ("soulmod-driver-contract-" + [Guid]::NewGuid().ToString('N'))
    $tempRoots += $driverRoot
    $sourceRoot = Join-Path $driverRoot 'source'
    $managedRoot = Join-Path $driverRoot 'managed'
    New-Item -ItemType Directory -Path $sourceRoot, $managedRoot, (Join-Path $managedRoot 'mods/aurie'), (Join-Path $managedRoot 'evidence') -Force | Out-Null
    $sourceExe = Join-Path $sourceRoot 'game.exe'
    $module = Join-Path $managedRoot 'mods/aurie/SoulMod.Runtime.dll'
    $scenario = Join-Path $driverRoot 'scenario.ps1'
    Set-Content -LiteralPath $sourceExe -Value 'source' -Encoding ASCII
    Set-Content -LiteralPath $module -Value 'module' -Encoding ASCII
    Set-Content -LiteralPath $scenario -Value 'exit 0' -Encoding ASCII
    Set-Content -LiteralPath (Join-Path $managedRoot '.soulmod-copy-manifest.json') -Value (@{ ownedBy = 'SoulMod.ExecutionCopyManager'; source = @{ root = $sourceRoot } } | ConvertTo-Json -Compress) -Encoding ASCII
    Assert-ThrowsCode {
        & $driver -ExecutablePath $sourceExe -ExecutionRoot $managedRoot -ModulePath $module -ScreenshotPath (Join-Path $managedRoot 'evidence/shot.png') -ScenarioEvidencePath (Join-Path $managedRoot 'evidence/receipt.json') -Scenario KO -AutomationScriptPath $scenario -AurieRoot $driverRoot
    } 'MANAGED_COPY_PATH_REQUIRED'
    $managedExe = Join-Path $managedRoot 'game.exe'
    Set-Content -LiteralPath $managedExe -Value 'copy' -Encoding ASCII
    Assert-ThrowsCode {
        & $driver -ExecutablePath $managedExe -ExecutionRoot $managedRoot -ModulePath $module -ScreenshotPath (Join-Path $managedRoot 'evidence/shot.png') -ScenarioEvidencePath (Join-Path $managedRoot 'evidence/receipt.json') -Scenario KO -AutomationScriptPath $scenario -AurieRoot $driverRoot
    } 'PREREQUISITE_MISSING'

    $receiptRoot = Join-Path ([IO.Path]::GetTempPath()) ("soulmod-receipt-fixture-" + [Guid]::NewGuid().ToString('N'))
    $tempRoots += $receiptRoot
    New-Item -ItemType Directory -Path $receiptRoot | Out-Null
    $koConfig = Join-Path $receiptRoot 'config-ko.ini'
    Set-Content -LiteralPath $koConfig -Value "[General]`r`nlang=ja`r`n" -Encoding ASCII
    $koConfigSha = (Get-FileHash -LiteralPath $koConfig -Algorithm SHA256).Hash
    $enConfig = Join-Path $receiptRoot 'config-en.ini'
    Set-Content -LiteralPath $enConfig -Value "[General]`r`nlang=en`r`n" -Encoding ASCII
    $enConfigSha = (Get-FileHash -LiteralPath $enConfig -Algorithm SHA256).Hash
    $koHangulText = ([string][char]0xC548) + ([string][char]0xB155) + ' dialogue checkpoint'

    function Write-ReceiptFixture([string] $FixtureName, [object] $FixtureReceipt) {
        $fixturePath = Join-Path $receiptRoot ($FixtureName + '.json')
        $FixtureReceipt | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath $fixturePath -Encoding UTF8
        Get-Content -LiteralPath $fixturePath -Raw | ConvertFrom-Json | Out-Null
        return $fixturePath
    }

    function New-KoReceiptFixture {
        return [ordered]@{
            schemaVersion = 1
            scenario = 'KO'
            observationStatus = 'AUTHENTICATED'
            checkpointName = 'initial-dialog-after-confirm'
            checkpointReached = $true
            cleanExit = $true
            loadedModulePath = $runtimeDll
            observedText = $koHangulText
            translationHit = 3
            checkpointEvidence = [ordered]@{
                checkpointName = 'initial-dialog-after-confirm'
                identified = $true
                windowClass = 'YYGameMakerYY'
                windowTitle = 'DELTARUNE'
                captureBytes = 100984
                ocrStatus = 'OBSERVED'
                ocrChars = $koHangulText.Length
                ocrHangulObserved = $true
                actions = @('ENTER', 'Z')
            }
            languageState = [ordered]@{
                path = $koConfig
                requestedLanguage = 'ja'
                observedLanguage = 'ja'
                sha256 = $koConfigSha
            }
        }
    }

    $menuLikeLog = '[2026-09-28 20:53:33] [INFO] [SoulMod] lifecycle summary: drawSetFontCalls=4800 redirectHits=0 restartCalls=0 conditionUnavailable=0 conditionMismatch=0 epochNotReady=4799 epochAlready=0 epochApplied=0 epochFailed=0 epochStates=[Pending]'
    $menuHit = Measure-TranslationHit -LogText $menuLikeLog
    Assert-True ($menuHit.translationHit -eq 0) 'Chapter-select menu log must yield zero translation hits.'
    Assert-True ($menuHit.redirectHits -eq 0 -and $menuHit.epochAppliedEvents -eq 0) 'Chapter-select menu log must show zero redirect and epoch-applied components.'
    Write-Host 'PASS: translationHit_counter_proves_zero_on_menu_log'

    $hitLikeLog = '[2026-09-28 20:53:24] [INFO] [SoulMod] global JSON epoch applied: target=''lang_map''' + "`r`n" + '[2026-09-28 20:53:27] [INFO] [SoulMod] lifecycle summary: drawSetFontCalls=600 redirectHits=4 restartCalls=1 conditionUnavailable=0 conditionMismatch=0 epochNotReady=0 epochAlready=599 epochApplied=1 epochFailed=0 epochStates=[Applied]'
    $dialogHit = Measure-TranslationHit -LogText $hitLikeLog
    Assert-True ($dialogHit.translationHit -eq 5) 'In-dialog log must yield redirect plus epoch-applied hits.'
    Assert-True ($dialogHit.redirectHits -eq 4 -and $dialogHit.epochAppliedEvents -eq 1) 'In-dialog log must split redirect and epoch-applied components.'
    Write-Host 'PASS: translationHit_counter_proves_hits_on_dialog_log'

    $freshLog = Join-Path $receiptRoot 'fresh-runtime.log'
    Set-Content -LiteralPath $freshLog -Value 'x' -Encoding ASCII
    (Get-Item -LiteralPath $freshLog).LastWriteTimeUtc = [DateTime]::UtcNow
    $freshProbe = Test-RuntimeLogFreshness -LogPath $freshLog -GamePid 7408 -LogText 'discovered 1 mod packages under C:/t in host process 7408' -RunStartUtc ([DateTime]::UtcNow.AddMinutes(-1))
    Assert-True ($freshProbe.fresh -and $freshProbe.runPidBound) 'Current PID-bound log must verify fresh and bound.'
    Write-Host 'PASS: runtime_log_fresh_and_bound_passes'

    $staleLog = Join-Path $receiptRoot 'stale-runtime.log'
    Set-Content -LiteralPath $staleLog -Value 'x' -Encoding ASCII
    (Get-Item -LiteralPath $staleLog).LastWriteTimeUtc = [DateTime]::UtcNow.AddHours(-2)
    $staleProbe = Test-RuntimeLogFreshness -LogPath $staleLog -GamePid 7408 -LogText 'discovered 1 mod packages under C:/t in host process 7408' -RunStartUtc ([DateTime]::UtcNow)
    Assert-True (-not $staleProbe.fresh) 'Two-hour-old runtime log must be rejected as stale.'
    Write-Host 'PASS: KO_stale_runtime_log_rejected'

    $unboundProbe = Test-RuntimeLogFreshness -LogPath $freshLog -GamePid 9999 -LogText 'discovered 1 mod packages under C:/t in host process 7408' -RunStartUtc ([DateTime]::UtcNow.AddMinutes(-1))
    Assert-True (-not $unboundProbe.runPidBound) 'Runtime log bound to another PID must be rejected as unbound.'
    Write-Host 'PASS: KO_unbound_runtime_log_rejected'

    $zeroHits = New-KoReceiptFixture
    $zeroHits.translationHit = 0
    $zeroHitsPath = Write-ReceiptFixture 'ko-zero-hits' $zeroHits
    Assert-ThrowsCode { Assert-ScenarioReceipt -Name 'KO' -ReceiptPath $zeroHitsPath -ModulePath $runtimeDll -ExpectedLanguage 'ja' -ExpectedLanguageConfigPath $koConfig -MinimumTranslationHit 1 -RequireCheckpointIdentification } 'TRANSLATION_HIT_NOT_OBSERVED'
    Write-Host 'PASS: KO_zero_translation_hits_blocked'

    $wrongModule = New-KoReceiptFixture
    $wrongModule.loadedModulePath = Join-Path $receiptRoot 'Other.Runtime.dll'
    $wrongModulePath = Write-ReceiptFixture 'ko-wrong-module' $wrongModule
    Assert-ThrowsCode { Assert-ScenarioReceipt -Name 'KO' -ReceiptPath $wrongModulePath -ModulePath $runtimeDll -ExpectedLanguage 'ja' -ExpectedLanguageConfigPath $koConfig -MinimumTranslationHit 1 -RequireCheckpointIdentification } 'STALE_ORACLE_OR_WRONG_DLL'
    Write-Host 'PASS: KO_wrong_module_blocked'

    $wrongLanguage = New-KoReceiptFixture
    $wrongLanguage.languageState.observedLanguage = 'en'
    $wrongLanguagePath = Write-ReceiptFixture 'ko-wrong-language' $wrongLanguage
    Assert-ThrowsCode { Assert-ScenarioReceipt -Name 'KO' -ReceiptPath $wrongLanguagePath -ModulePath $runtimeDll -ExpectedLanguage 'ja' -ExpectedLanguageConfigPath $koConfig -MinimumTranslationHit 1 -RequireCheckpointIdentification } 'LANGUAGE_CONFIGURATION_NOT_VERIFIED'
    Write-Host 'PASS: KO_wrong_language_blocked'

    $missingOcr = New-KoReceiptFixture
    $missingOcr.observedText = ''
    $missingOcrPath = Write-ReceiptFixture 'ko-missing-ocr' $missingOcr
    Assert-ThrowsCode { Assert-ScenarioReceipt -Name 'KO' -ReceiptPath $missingOcrPath -ModulePath $runtimeDll -ExpectedLanguage 'ja' -ExpectedLanguageConfigPath $koConfig -MinimumTranslationHit 1 -RequireCheckpointIdentification } 'KOREAN_NOT_OBSERVED'
    Write-Host 'PASS: KO_missing_ocr_blocked'

    $wrongCheckpoint = New-KoReceiptFixture
    $wrongCheckpoint.checkpointEvidence.identified = $false
    $wrongCheckpointPath = Write-ReceiptFixture 'ko-wrong-checkpoint' $wrongCheckpoint
    Assert-ThrowsCode { Assert-ScenarioReceipt -Name 'KO' -ReceiptPath $wrongCheckpointPath -ModulePath $runtimeDll -ExpectedLanguage 'ja' -ExpectedLanguageConfigPath $koConfig -MinimumTranslationHit 1 -RequireCheckpointIdentification } 'CHECKPOINT_NOT_IDENTIFIED'
    Write-Host 'PASS: KO_wrong_checkpoint_blocked'

    $validKoPath = Write-ReceiptFixture 'ko-valid' (New-KoReceiptFixture)
    $validKo = Assert-ScenarioReceipt -Name 'KO' -ReceiptPath $validKoPath -ModulePath $runtimeDll -ExpectedLanguage 'ja' -ExpectedLanguageConfigPath $koConfig -MinimumTranslationHit 1 -RequireCheckpointIdentification
    Assert-True ($validKo.translationHit -ge 1 -and $validKo.checkpointEvidence.identified) 'Valid KO receipt must authenticate with hits and identified checkpoint.'
    Write-Host 'PASS: KO_authenticated_receipt_passes'

    $validEn = [ordered]@{
        schemaVersion = 1
        scenario = 'EN'
        observationStatus = 'AUTHENTICATED'
        checkpointName = 'initial-dialog-after-confirm'
        checkpointReached = $true
        cleanExit = $true
        loadedModulePath = $runtimeDll
        observedText = 'Hello world checkpoint'
        translationHit = 0
        checkpointEvidence = [ordered]@{
            checkpointName = 'initial-dialog-after-confirm'
            identified = $true
            windowClass = 'YYGameMakerYY'
            windowTitle = 'DELTARUNE'
            captureBytes = 93961
            ocrStatus = 'OBSERVED'
            ocrChars = 22
            ocrHangulObserved = $false
            actions = @('ENTER', 'Z')
        }
        languageState = [ordered]@{
            path = $enConfig
            requestedLanguage = 'en'
            observedLanguage = 'en'
            sha256 = $enConfigSha
        }
    }
    $validEnPath = Write-ReceiptFixture 'en-valid' $validEn
    $enResult = Assert-ScenarioReceipt -Name 'EN' -ReceiptPath $validEnPath -ModulePath $runtimeDll -ExpectedLanguage 'en' -ExpectedLanguageConfigPath $enConfig -RequireCheckpointIdentification
    Assert-True ($enResult.checkpointReached -and $enResult.cleanExit) 'Valid EN control receipt must authenticate without translation hits.'
    Write-Host 'PASS: EN_control_receipt_passes'

    $cleanupRoot = Join-Path ([IO.Path]::GetTempPath()) ("soulmod-parity-harness-test-" + [Guid]::NewGuid().ToString('N'))
    $tempRoots += $cleanupRoot
    New-Item -ItemType Directory -Path $cleanupRoot | Out-Null
    Set-Content -LiteralPath (Join-Path $cleanupRoot '.soulmod-parity-harness.json') -Value '{"owned":true}' -Encoding ASCII
    $cleanupReceipt = Remove-OwnedParityHarnessRoot -Path $cleanupRoot
    Assert-True $cleanupReceipt.removed 'Owned harness root receipt did not report removal.'
    Assert-True (-not (Test-Path -LiteralPath $cleanupRoot)) 'Owned harness root remained after cleanup.'

    $timeoutRoot = Join-Path ([IO.Path]::GetTempPath()) ("soulmod-parity-harness-test-" + [Guid]::NewGuid().ToString('N'))
    $tempRoots += $timeoutRoot
    New-Item -ItemType Directory -Path $timeoutRoot | Out-Null
    $childPidPath = Join-Path $timeoutRoot 'child.pid'
    $childCommand = "`$child = Start-Process -FilePath powershell.exe -ArgumentList '-NoProfile','-NonInteractive','-Command','Start-Sleep -Seconds 30' -PassThru; Set-Content -LiteralPath '$childPidPath' -Value `$child.Id; Start-Sleep -Seconds 30"
    $timeoutWatch = [Diagnostics.Stopwatch]::StartNew()
    Assert-ThrowsCode { Invoke-BoundedProcess -FilePath 'powershell.exe' -Arguments @('-NoProfile', '-NonInteractive', '-Command', $childCommand) -WorkingDirectory $timeoutRoot -TimeoutSeconds 5 -Name 'synthetic slow-child outer-deadline fixture' -TimeoutCode 'COMMAND_TIMEOUT' } 'COMMAND_TIMEOUT'
    $timeoutWatch.Stop()
    Assert-True ($timeoutWatch.Elapsed.TotalSeconds -lt 12) "Synthetic slow-child outer deadline cleanup exceeded its bound: $($timeoutWatch.Elapsed.TotalSeconds) seconds."
    $childPid = [int](Get-Content -LiteralPath $childPidPath -Raw)
    Start-Sleep -Milliseconds 250
    Assert-True ($null -eq (Get-Process -Id $childPid -ErrorAction SilentlyContinue)) "Timed-out process tree left child PID $childPid alive."

    Write-Host 'RESULT: PASS (synthetic slow-child outer deadline, stale identity, receipt, driver contract, cleanup)'
} finally {
    foreach ($root in $tempRoots) {
        if (Test-Path -LiteralPath $root) { Remove-Item -LiteralPath $root -Recurse -Force }
    }
}
