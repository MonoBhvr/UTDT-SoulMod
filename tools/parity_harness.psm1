Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

function Fail([string] $Code, [string] $Message) {
    throw [InvalidOperationException]::new("ERROR[$Code] $Message")
}

function Stop-ProcessTree([Diagnostics.Process] $Process, [string] $Name) {
    if ($Process.HasExited) {
        $Process.WaitForExit()
        return
    }

    $taskkill = Get-Command 'taskkill.exe' -CommandType Application -ErrorAction SilentlyContinue
    if ($null -eq $taskkill) {
        Fail 'COMMAND_TIMEOUT_CLEANUP' "taskkill.exe is unavailable; cannot terminate $Name process tree $($Process.Id)."
    }

    & $taskkill.Source '/PID' $Process.Id '/T' '/F' | Out-Null
    if ($LASTEXITCODE -ne 0) {
        Fail 'COMMAND_TIMEOUT_CLEANUP' "taskkill.exe could not terminate $Name process tree $($Process.Id)."
    }
    $Process.WaitForExit()
}

function ConvertTo-QuotedProcessArgument([string] $Value) {
    if ($Value.Contains('"')) { Fail 'INVALID_PROCESS_ARGUMENT' 'Process arguments cannot contain double quotes.' }
    if ($Value -notmatch '[\s"]') { return $Value }
    return '"' + $Value + '"'
}

function Start-ManagedProcess([string] $FilePath, [string[]] $Arguments, [string] $WorkingDirectory) {
    $psi = New-Object Diagnostics.ProcessStartInfo
    $psi.FileName = $FilePath
    $psi.Arguments = (@($Arguments) | ForEach-Object { ConvertTo-QuotedProcessArgument ([string]$_) }) -join ' '
    if (-not [string]::IsNullOrWhiteSpace($WorkingDirectory)) { $psi.WorkingDirectory = $WorkingDirectory }
    $psi.UseShellExecute = $false
    $psi.CreateNoWindow = $true
    return [Diagnostics.Process]::Start($psi)
}

function Get-ProcessExitCode([Diagnostics.Process] $Process, [string] $Name) {
    $code = $Process.ExitCode
    if ($null -eq $code) {
        Fail 'EXIT_CODE_UNAVAILABLE' "$Name completed without a readable exit code; refusing to trust its outcome."
    }
    return [int]$code
}

function Invoke-BoundedProcess([string] $FilePath, [string[]] $Arguments, [string] $WorkingDirectory, [ValidateRange(1, 600)][int] $TimeoutSeconds, [string] $Name, [string] $TimeoutCode, [string] $StandardOutputPath, [string] $StandardErrorPath) {
    if ($StandardOutputPath -or $StandardErrorPath) {
        Fail 'REDIRECT_UNSUPPORTED' "$Name requested stream redirection, which Start-ManagedProcess does not provide."
    }
    $process = Start-ManagedProcess $FilePath $Arguments $WorkingDirectory
    try {
        if (-not $process.WaitForExit($TimeoutSeconds * 1000)) {
            Stop-ProcessTree $process $Name
            Fail $TimeoutCode "$Name exceeded $TimeoutSeconds seconds; its complete process tree was terminated."
        }
        if ((Get-ProcessExitCode $process $Name) -ne 0) {
            Fail 'COMMAND_FAILED' "$Name exited with code $($process.ExitCode)."
        }
    } finally {
        try {
            if (-not $process.HasExited) { Stop-ProcessTree $process $Name }
        } finally {
            $process.Dispose()
        }
    }
}

function Assert-PromotedIdentity([string] $DllPath, [string] $IdentityPath) {
    $identityText = Get-Content -LiteralPath $IdentityPath -Raw
    $binaryMatch = [Regex]::Match($identityText, '(?m)^binary=(.+)$')
    if (-not $binaryMatch.Success) { Fail 'BUILD_IDENTITY_INVALID' "Identity file does not name a binary: $IdentityPath" }
    $identityBinary = [IO.Path]::GetFullPath($binaryMatch.Groups[1].Value.Trim())
    if (-not [string]::Equals($identityBinary, [IO.Path]::GetFullPath($DllPath), [StringComparison]::OrdinalIgnoreCase)) {
        Fail 'BUILD_IDENTITY_MISMATCH' "Identity binary '$identityBinary' is not the supplied promoted DLL '$DllPath'."
    }
    if ($identityText -notmatch '(?m)^target=SoulMod\.Runtime\r?$' -or
        $identityText -notmatch '(?m)^core_objects=.+\r?$' -or
        $identityText -match 'PocHook\.cpp|SoulModEngine\.cpp|HookRegistry\.cpp') {
        Fail 'BUILD_IDENTITY_INVALID' "Identity file does not prove the promoted SoulMod.Runtime graph: $IdentityPath"
    }
}

function Measure-TranslationHit([string] $LogText) {
    if ([string]::IsNullOrEmpty($LogText)) {
        return [ordered]@{ translationHit = 0; redirectHits = 0; epochAppliedEvents = 0 }
    }
    $redirectHits = 0
    foreach ($match in [Regex]::Matches($LogText, 'redirectHits=(\d+)')) {
        $value = 0
        if ([int]::TryParse($match.Groups[1].Value, [ref]$value) -and $value -gt $redirectHits) { $redirectHits = $value }
    }
    $epochAppliedEvents = [Regex]::Matches($LogText, 'global JSON epoch applied:').Count
    return [ordered]@{ translationHit = ($redirectHits + $epochAppliedEvents); redirectHits = $redirectHits; epochAppliedEvents = $epochAppliedEvents }
}

function Test-RuntimeLogFreshness([string] $LogPath, [int] $GamePid, [string] $LogText, [DateTime] $RunStartUtc) {
    $item = Get-Item -LiteralPath $LogPath -ErrorAction SilentlyContinue
    if ($null -eq $item -or $item.PSIsContainer) {
        return [ordered]@{ fresh = $false; runPidBound = $false; lastWriteTimeUtc = $null; reason = 'RUNTIME_LOG_MISSING' }
    }
    $pidPattern = 'in host process ' + $GamePid + '(?![0-9])'
    $bound = [Regex]::IsMatch([string]$LogText, $pidPattern)
    $fresh = ($item.LastWriteTimeUtc -ge $RunStartUtc.AddMinutes(-15)) -and ($item.LastWriteTimeUtc -le [DateTime]::UtcNow.AddMinutes(5))
    if (-not $bound) { $reason = 'RUN_PID_NOT_BOUND' }
    elseif (-not $fresh) { $reason = 'LOG_TIMESTAMP_STALE' }
    else { $reason = 'FRESH_AND_BOUND' }
    return [ordered]@{ fresh = $fresh; runPidBound = $bound; lastWriteTimeUtc = $item.LastWriteTimeUtc.ToString('o'); reason = $reason }
}

function Assert-ScenarioReceipt([string] $Name, [string] $ReceiptPath, [string] $ModulePath, [string] $ExpectedLanguage, [string] $ExpectedLanguageConfigPath, [int] $MinimumTranslationHit = -1, [switch] $RequireCheckpointIdentification) {
    if (-not (Test-Path -LiteralPath $ReceiptPath -PathType Leaf)) {
        Fail 'SCENARIO_EVIDENCE_MISSING' "$Name runner did not write its evidence receipt."
    }
    try {
        $receipt = Get-Content -LiteralPath $ReceiptPath -Raw | ConvertFrom-Json
    } catch {
        Fail 'SCENARIO_EVIDENCE_INVALID' "$Name receipt is not valid JSON: $($_.Exception.Message)"
    }
    foreach ($requiredProperty in @('checkpointReached', 'cleanExit', 'loadedModulePath', 'observedText', 'languageState', 'translationHit', 'checkpointEvidence')) {
        if ($null -eq $receipt.PSObject.Properties[$requiredProperty]) { Fail 'SCENARIO_EVIDENCE_INVALID' "$Name receipt is missing '$requiredProperty'." }
    }
    if (-not $receipt.checkpointReached -or -not $receipt.cleanExit) { Fail 'SCENARIO_ASSERTION_FAILED' "$Name receipt did not confirm checkpointReached and cleanExit." }
    if (-not [string]::Equals([IO.Path]::GetFullPath([string]$receipt.loadedModulePath), [IO.Path]::GetFullPath($ModulePath), [StringComparison]::OrdinalIgnoreCase)) {
        Fail 'STALE_ORACLE_OR_WRONG_DLL' "$Name receipt did not observe the deployed promoted DLL."
    }
    if (-not [string]::IsNullOrWhiteSpace($ExpectedLanguage)) {
        $languageOk = $false
        if (-not [string]::IsNullOrWhiteSpace($ExpectedLanguageConfigPath)) {
            $state = $receipt.languageState
            if ($null -ne $state -and $null -ne $state.PSObject.Properties['path'] -and $null -ne $state.PSObject.Properties['observedLanguage'] -and $null -ne $state.PSObject.Properties['sha256']) {
                $configOk = [string]::Equals([IO.Path]::GetFullPath([string]$state.path), [IO.Path]::GetFullPath($ExpectedLanguageConfigPath), [StringComparison]::OrdinalIgnoreCase) -and
                    ([string]$state.observedLanguage -eq $ExpectedLanguage) -and
                    (Test-Path -LiteralPath $ExpectedLanguageConfigPath -PathType Leaf)
                if ($configOk -and ([string]$state.sha256 -eq (Get-FileHash -LiteralPath $ExpectedLanguageConfigPath -Algorithm SHA256).Hash)) {
                    $languageOk = $true
                }
            }
        }
        if (-not $languageOk) { Fail 'LANGUAGE_CONFIGURATION_NOT_VERIFIED' "$Name receipt did not prove the expected owned '$ExpectedLanguage' language configuration." }
    }
    if ($MinimumTranslationHit -ge 0) {
        $hits = -1
        try { $hits = [int]$receipt.translationHit } catch { $hits = -1 }
        if ($hits -lt $MinimumTranslationHit) { Fail 'TRANSLATION_HIT_NOT_OBSERVED' "$Name receipt shows $hits runtime translation hits, below minimum $MinimumTranslationHit." }
    }
    if ($RequireCheckpointIdentification) {
        $evidence = $receipt.checkpointEvidence
        if ($null -eq $evidence -or $null -eq $evidence.PSObject.Properties['identified'] -or -not [bool]$evidence.identified) {
            Fail 'CHECKPOINT_NOT_IDENTIFIED' "$Name receipt did not identify its checkpoint from window, OCR, or action evidence."
        }
    }
    if ($Name -eq 'KO') {
        if ([string]::IsNullOrWhiteSpace([string]$receipt.observedText) -or ([string]$receipt.observedText -notmatch '[\uAC00-\uD7A3]')) { Fail 'KOREAN_NOT_OBSERVED' 'KO receipt has no Korean checkpoint text.' }
    }
    if ($Name -eq 'EN' -and ([string]$receipt.observedText -match '[\uAC00-\uD7A3]')) { Fail 'EN_NOT_VANILLA' 'EN receipt contains Hangul instead of the vanilla English checkpoint.' }
    return $receipt
}

function Remove-OwnedParityHarnessRoot([string] $Path) {
    $marker = Join-Path $Path '.soulmod-parity-harness.json'
    if (-not (Test-Path -LiteralPath $Path -PathType Container)) {
        return [ordered]@{ path = $Path; removed = $false; reason = 'already-absent' }
    }
    if (-not (Test-Path -LiteralPath $marker -PathType Leaf)) {
        Fail 'HARNESS_CLEANUP_REFUSED' "Refusing to remove unowned parity harness root: $Path"
    }
    Remove-Item -LiteralPath $Path -Recurse -Force -ErrorAction Stop
    if (Test-Path -LiteralPath $Path) { Fail 'HARNESS_CLEANUP_FAILED' "Parity harness root remains after removal: $Path" }
    return [ordered]@{ path = $Path; removed = $true; reason = 'owned-root-removed' }
}

function Remove-JsonDecoration([object] $Value) {
    if ($null -eq $Value) { return $null }
    if ($Value -is [string]) {
        return [string]$Value
    }
    if ($Value -is [System.Collections.IDictionary]) {
        $clean = [ordered]@{}
        foreach ($key in $Value.Keys) {
            $clean[[string]$key] = Remove-JsonDecoration $Value[$key]
        }
        return $clean
    }
    if ($Value -is [System.Collections.IEnumerable]) {
        $items = @()
        foreach ($entry in $Value) {
            $items += Remove-JsonDecoration $entry
        }
        return $items
    }
    return $Value
}

function ConvertTo-SafeJson([object] $Value, [switch] $Compress) {
    $clean = Remove-JsonDecoration $Value
    if ($Compress) { return $clean | ConvertTo-Json -Depth 8 -Compress }
    return $clean | ConvertTo-Json -Depth 8
}

Export-ModuleMember -Function Assert-PromotedIdentity, Assert-ScenarioReceipt, ConvertTo-SafeJson, Fail, Get-ProcessExitCode, Invoke-BoundedProcess, Measure-TranslationHit, Remove-JsonDecoration, Remove-OwnedParityHarnessRoot, Start-ManagedProcess, Stop-ProcessTree, Test-RuntimeLogFreshness
