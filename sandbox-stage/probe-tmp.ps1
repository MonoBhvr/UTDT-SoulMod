
function Fail([string] $Code, [string] $Message) {
    throw [InvalidOperationException]::new("ERROR[$Code] $Message")
}

function Assert-ContainedPath([string] $Path, [string] $Root, [string] $Name) {
    $fullPath = [IO.Path]::GetFullPath($Path)
    $fullRoot = [IO.Path]::GetFullPath($Root).TrimEnd('\') + '\'
    if (-not $fullPath.StartsWith($fullRoot, [StringComparison]::OrdinalIgnoreCase)) {
        Fail 'MANAGED_COPY_PATH_REQUIRED' "$Name must be inside the managed execution root."
    }
    return $fullPath
}

function Get-GameProcess([int] $GamePid) {
    $process = Get-Process -Id $GamePid -ErrorAction SilentlyContinue
    if ($null -eq $process) { Fail 'GAME_PROCESS_MISSING' "The disposable game process $GamePid is not running." }
    return $process
}

function Get-VerifiedLanguageState([string] $Path, [string] $Root, [string] $ScenarioName) {
    $config = Assert-ContainedPath $Path $Root 'Language configuration'
    if (-not (Test-Path -LiteralPath $config -PathType Leaf)) { Fail 'LANGUAGE_CONFIGURATION_NOT_VERIFIED' "Owned language configuration is missing: $config" }
    $match = [Regex]::Match((Get-Content -LiteralPath $config -Raw), '(?im)^\s*lang\s*=\s*([^\s;]+)\s*$')
    $expected = if ($ScenarioName -eq 'KO') { 'ja' } else { 'en' }
    if (-not $match.Success -or $match.Groups[1].Value -ne $expected) { Fail 'LANGUAGE_CONFIGURATION_NOT_VERIFIED' "Owned language configuration did not verify '$expected': $config" }
    return [ordered]@{ path = $config; requestedLanguage = $expected; observedLanguage = $match.Groups[1].Value; sha256 = (Get-FileHash -LiteralPath $config -Algorithm SHA256).Hash }
}

function Wait-ForMainWindow([Diagnostics.Process] $Process, [DateTime] $DeadlineUtc) {
    while ([DateTime]::UtcNow -lt $DeadlineUtc) {
        $Process.Refresh()
        if ($Process.HasExited) { Fail 'GAME_EXITED_BEFORE_CHECKPOINT' 'The disposable game exited before an observable window appeared.' }
        $script:gameWindowCandidate = [IntPtr]::Zero
        $callback = [SoulModScenario.NativeMethods+EnumWindowsProc]{
            param([IntPtr] $handle, [IntPtr] $parameter)
            $windowProcessId = [uint32]0
            [void][SoulModScenario.NativeMethods]::GetWindowThreadProcessId($handle, [ref]$windowProcessId)
            if ($windowProcessId -ne [uint32]$Process.Id -or -not [SoulModScenario.NativeMethods]::IsWindowVisible($handle)) { return $true }
            $className = [Text.StringBuilder]::new(256)
            [void][SoulModScenario.NativeMethods]::GetClassName($handle, $className, $className.Capacity)
            if ($className.ToString() -eq 'YYGameMakerYY') {
                $script:gameWindowCandidate = $handle
                return $false
            }
            return $true
        }
        [void][SoulModScenario.NativeMethods]::EnumWindows($callback, [IntPtr]::Zero)
        if ($script:gameWindowCandidate -ne [IntPtr]::Zero) { return $script:gameWindowCandidate }
        Start-Sleep -Milliseconds 200
    }
    Fail 'WINDOW_TIMEOUT' 'The disposable game did not expose a YYGameMakerYY render window before the scenario deadline.'
}

function Initialize-WindowsInterop {
    Add-Type -AssemblyName System.Drawing
    Add-Type -AssemblyName System.Windows.Forms
    Add-Type -AssemblyName System.Runtime.WindowsRuntime
    Add-Type -AssemblyName UIAutomationClient
    Add-Type -AssemblyName UIAutomationTypes
    if (-not ('SoulModScenario.NativeMethods' -as [type])) {
        Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
using System.Text;
namespace SoulModScenario {
    public static class NativeMethods {
        [StructLayout(LayoutKind.Sequential)]
        public struct RECT { public int Left, Top, Right, Bottom; }
        [DllImport("user32.dll", SetLastError = true)]
        public static extern bool GetWindowRect(IntPtr handle, out RECT rect);
        [DllImport("user32.dll")]
        public static extern bool SetForegroundWindow(IntPtr handle);
        [System.Runtime.InteropServices.DllImport("user32.dll")]
        public static extern bool ShowWindow(IntPtr handle, int command);
        [DllImport("user32.dll", CharSet = CharSet.Unicode)]
        public static extern int GetClassName(IntPtr handle, StringBuilder name, int count);
        public delegate bool EnumWindowsProc(IntPtr handle, IntPtr parameter);
        [DllImport("user32.dll")]
        public static extern bool EnumWindows(EnumWindowsProc callback, IntPtr parameter);
        [DllImport("user32.dll")]
        public static extern uint GetWindowThreadProcessId(IntPtr handle, out uint processId);
        [DllImport("user32.dll")]
        public static extern bool IsWindowVisible(IntPtr handle);
    }
}
'@
    }
}

function Get-WindowProbe([IntPtr] $WindowHandle) {
    $className = [Text.StringBuilder]::new(256)
    [void][SoulModScenario.NativeMethods]::GetClassName($WindowHandle, $className, $className.Capacity)
    $element = [Windows.Automation.AutomationElement]::FromHandle($WindowHandle)
    $descendants = @($element.FindAll(
            [Windows.Automation.TreeScope]::Descendants,
            [Windows.Automation.Condition]::TrueCondition))
    $accessibleText = @()
    foreach ($descendant in $descendants) {
        try {
            if (-not [string]::IsNullOrWhiteSpace($descendant.Current.Name)) {
                $accessibleText += [string]$descendant.Current.Name
            }
        } catch { }
    }
    return [ordered]@{
        className = $className.ToString()
        rootName = $element.Current.Name
        descendantCount = $descendants.Count
        accessibleText = @($accessibleText | Select-Object -Unique)
    }
}

function Invoke-CheckpointEntry([IntPtr] $WindowHandle) {
    [void][SoulModScenario.NativeMethods]::SetForegroundWindow($WindowHandle)
    Start-Sleep -Milliseconds 500
    [Windows.Forms.SendKeys]::SendWait('{ENTER}')
    Start-Sleep -Seconds 2
    [Windows.Forms.SendKeys]::SendWait('z')
    Start-Sleep -Seconds 3
    return @(
        [ordered]@{ key = 'ENTER'; purpose = 'confirm the active initial/menu selection'; source = 'documented DELTARUNE confirm input' },
        [ordered]@{ key = 'Z'; purpose = 'advance the first dialogue/page wait when present'; source = 'process/07_phase1_and_phase2_implementation_spec.md' }
    )
}

function Save-WindowScreenshot([IntPtr] $WindowHandle, [string] $Path) {
    $rect = [SoulModScenario.NativeMethods+RECT]::new()
    if (-not [SoulModScenario.NativeMethods]::GetWindowRect($WindowHandle, [ref]$rect)) {
        Fail 'SCREEN_CAPTURE_UNAVAILABLE' 'GetWindowRect failed for the disposable game window.'
    }
    $width = $rect.Right - $rect.Left
    $height = $rect.Bottom - $rect.Top
    if ($width -le 0 -or $height -le 0) { Fail 'SCREEN_CAPTURE_UNAVAILABLE' 'The disposable game window has invalid bounds.' }
    $parent = Split-Path -Parent $Path
    New-Item -ItemType Directory -Path $parent -Force | Out-Null
    $bitmap = [Drawing.Bitmap]::new($width, $height)
    try {
        $graphics = [Drawing.Graphics]::FromImage($bitmap)
        try {
            $graphics.CopyFromScreen([Drawing.Point]::new($rect.Left, $rect.Top), [Drawing.Point]::Empty, [Drawing.Size]::new($width, $height))
        } finally {
            $graphics.Dispose()
        }
        $bitmap.Save($Path, [Drawing.Imaging.ImageFormat]::Png)
    } finally {
        $bitmap.Dispose()
    }
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf) -or (Get-Item -LiteralPath $Path).Length -eq 0) {
        Fail 'SCREEN_CAPTURE_FAILED' 'Windows did not produce a non-empty game-window screenshot.'
    }
    return [ordered]@{ left = $rect.Left; top = $rect.Top; width = $width; height = $height; byteLength = (Get-Item -LiteralPath $Path).Length }
}

function Wait-WindowsRuntimeOperation([object] $Operation, [type] $ResultType) {
    $asTask = [System.WindowsRuntimeSystemExtensions].GetMethods() |
        Where-Object { $_.Name -eq 'AsTask' -and $_.IsGenericMethod -and $_.GetParameters().Count -eq 1 } |
        Select-Object -First 1
    $task = $asTask.MakeGenericMethod($ResultType).Invoke($null, @($Operation))
    return $task.GetAwaiter().GetResult()
}

function ConvertTo-ProcessArgument([string] $Value) {
    if ($Value.Contains('"')) { Fail 'INVALID_PROCESS_ARGUMENT' 'Process arguments cannot contain double quotes.' }
    if ($Value -notmatch '[\s"]') { return $Value }
    return '"' + $Value + '"'
}

function Write-WorkerStage([string] $Operation, [string] $Phase, [string] $Detail) {
    $line = ('{0:O} stage=worker-{1} operation={2} {3}' -f [DateTime]::UtcNow, $Phase, $Operation, $Detail)
    Write-Host $line
}

function Stop-WorkerTreeBounded([Diagnostics.Process] $Process, [string] $Name) {
    if ($null -eq $Process -or $Process.HasExited) { return }
    $killer = Start-ManagedProcess 'taskkill.exe' @('/PID', "$($Process.Id)", '/T', '/F') $null
    try {
        $killer.WaitForExit() | Out-Null
    } finally { $killer.Dispose() }
}

function Get-WorkerExitCodeFailClosed([Diagnostics.Process] $Process, [string] $Stage, [string] $Command, [int] $Timeout) {
    try {
        return Get-ProcessExitCode $Process $Stage
    } catch {
        Fail 'EXIT_CODE_UNAVAILABLE' ("{0} completed without a readable exit code; refusing to trust its outcome. command={1} timeout={2}s detail={3}" -f $Stage, $Command, $Timeout, $_.Exception.Message)
        return $null
    }
}

function Read-TextFileBounded([string] $Path, [int] $Timeout, [string] $Name) {
    $stopwatch = [Diagnostics.Stopwatch]::StartNew()
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
        return [ordered]@{ status = 'MISSING'; text = ''; elapsedMs = $stopwatch.ElapsedMilliseconds; error = $null }
    }
    $stream = [IO.FileStream]::new($Path, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite, 4096, $true)
    try {
        if ($stream.Length -gt [int]::MaxValue) { throw "$Name exceeds the supported bounded read size." }
        $buffer = [byte[]]::new([int]$stream.Length)
        $task = $stream.ReadAsync($buffer, 0, $buffer.Length)
        if (-not $task.Wait($Timeout * 1000)) {
            return [ordered]@{ status = 'FILE_READ_TIMEOUT'; text = ''; elapsedMs = $stopwatch.ElapsedMilliseconds; error = "$Name read exceeded $Timeout seconds." }
        }
        $count = $task.GetAwaiter().GetResult()
        $text = [Text.Encoding]::UTF8.GetString($buffer, 0, $count).TrimStart([char]0xFEFF)
        return [ordered]@{ status = 'OBSERVED'; text = $text; elapsedMs = $stopwatch.ElapsedMilliseconds; error = $null }
    } catch {
        return [ordered]@{ status = 'FILE_READ_FAILED'; text = ''; elapsedMs = $stopwatch.ElapsedMilliseconds; error = $_.Exception.Message }
    } finally {
        $stream.Dispose()
    }
}

function Invoke-BoundedWindowsOcr([string] $Path, [string] $ScenarioName, [string] $Root, [int] $Timeout) {
    $stopwatch = [Diagnostics.Stopwatch]::StartNew()
    $resultPath = Join-Path $Root ('.soulmod-ocr-result-' + [Guid]::NewGuid().ToString('N') + '.json')
    $arguments = @(
        '-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-File', $PSCommandPath,
        '-GamePid', "$GamePid", '-ExecutablePath', $ExecutablePath, '-ExecutionRoot', $Root,
        '-ModulePath', $ModulePath, '-ScreenshotPath', $Path,
        '-ScenarioEvidencePath', $resultPath, '-Scenario', $ScenarioName,
        '-LanguageConfigurationPath', $LanguageConfigurationPath,
        '-TimeoutSeconds', "$TimeoutSeconds", '-OcrTimeoutSeconds', "$Timeout", '-OcrWorker'
    )
    $command = 'powershell.exe ' + (($arguments | ForEach-Object { ConvertTo-ProcessArgument ([string]$_) }) -join ' ')
    Write-WorkerStage 'OCR' 'start' ("timeout=${Timeout}s result=${resultPath}")
    $worker = Start-ManagedProcess 'powershell.exe' $arguments $Root
    try {
        if (-not $worker.WaitForExit($Timeout * 1000)) {
            Stop-WorkerTreeBounded $worker 'OCR worker'
            return [ordered]@{ status = 'OCR_TIMEOUT'; available = $false; languages = @(); text = ''; elapsedMs = $stopwatch.ElapsedMilliseconds; error = "Windows Runtime OCR exceeded $Timeout seconds." }
        }
        $exitCode = Get-WorkerExitCodeFailClosed $worker 'OCR worker' $command $Timeout
        if ($exitCode -ne 0 -or -not (Test-Path -LiteralPath $resultPath -PathType Leaf)) {
            return [ordered]@{ status = 'OCR_FAILED'; available = $false; languages = @(); text = ''; elapsedMs = $stopwatch.ElapsedMilliseconds; error = "Windows Runtime OCR worker exited with code $exitCode." }
        }
        $result = Get-Content -LiteralPath $resultPath -Raw | ConvertFrom-Json
        if (-not $result.available -and [string]$result.error -like 'The requested OCR language is not installed:*') {
            $result | Add-Member -NotePropertyName status -NotePropertyValue 'OCR_LANGUAGE_UNAVAILABLE'
        } elseif (-not [string]::IsNullOrWhiteSpace([string]$result.error)) {
            $result | Add-Member -NotePropertyName status -NotePropertyValue 'OCR_FAILED'
        } else {
            $result | Add-Member -NotePropertyName status -NotePropertyValue 'OBSERVED'
        }
        $result | Add-Member -NotePropertyName elapsedMs -NotePropertyValue $stopwatch.ElapsedMilliseconds
        return $result
    } finally {
        if (-not $worker.HasExited) { Stop-WorkerTreeBounded $worker 'OCR worker' }
        Write-WorkerStage 'OCR' 'finish' ("elapsedMs=" + $stopwatch.ElapsedMilliseconds)
        $worker.Dispose()
        Remove-Item -LiteralPath $resultPath -Force -ErrorAction SilentlyContinue
    }
}

function Invoke-WindowsOcr([string] $Path, [string] $ScenarioName) {
    $storageFileType = [type]::GetType('Windows.Storage.StorageFile, Windows.Storage, ContentType=WindowsRuntime', $false)
    $randomAccessStreamType = [type]::GetType('Windows.Storage.Streams.IRandomAccessStream, Windows.Storage.Streams, ContentType=WindowsRuntime', $false)
    $bitmapDecoderType = [type]::GetType('Windows.Graphics.Imaging.BitmapDecoder, Windows.Graphics.Imaging, ContentType=WindowsRuntime', $false)
    $softwareBitmapType = [type]::GetType('Windows.Graphics.Imaging.SoftwareBitmap, Windows.Graphics.Imaging, ContentType=WindowsRuntime', $false)
    $ocrEngineType = [type]::GetType('Windows.Media.Ocr.OcrEngine, Windows.Media.Ocr, ContentType=WindowsRuntime', $false)
    $ocrResultType = [type]::GetType('Windows.Media.Ocr.OcrResult, Windows.Media.Ocr, ContentType=WindowsRuntime', $false)
    $languageType = [type]::GetType('Windows.Globalization.Language, Windows.Globalization, ContentType=WindowsRuntime', $false)
    if (@($storageFileType, $randomAccessStreamType, $bitmapDecoderType, $softwareBitmapType, $ocrEngineType, $ocrResultType, $languageType) -contains $null) {
        return [ordered]@{ available = $false; languages = @(); text = ''; error = 'Required Windows Runtime OCR types are unavailable.' }
    }
    try {
        $file = Wait-WindowsRuntimeOperation ($storageFileType::GetFileFromPathAsync($Path)) $storageFileType
        $stream = Wait-WindowsRuntimeOperation ($file.OpenAsync(0)) $randomAccessStreamType
        try {
            $decoder = Wait-WindowsRuntimeOperation ($bitmapDecoderType::CreateAsync($stream)) $bitmapDecoderType
            $softwareBitmap = Wait-WindowsRuntimeOperation ($decoder.GetSoftwareBitmapAsync()) $softwareBitmapType
            $languages = @($ocrEngineType::AvailableRecognizerLanguages | ForEach-Object { $_.LanguageTag })
            $requestedTag = if ($ScenarioName -eq 'KO') { 'ko-KR' } else { 'en-US' }
            $effectiveTag = $requestedTag
            $fallbackUsed = $false
            if ($ScenarioName -ne 'KO') {
                # Fresh machines often lack the en-US recognizer. Any installed
                # recognizer reads Latin text; record the substitution audibly.
                $koHit = @($languages | Where-Object { $_ -like 'ko*' }) | Select-Object -First 1
                if ($null -ne $koHit -and -not $ocrEngineType::IsLanguageSupported([Activator]::CreateInstance($languageType, @($requestedTag)))) {
                    $effectiveTag = $koHit
                    $fallbackUsed = $true
                }
            }
            $languageTag = $effectiveTag
            $language = [Activator]::CreateInstance($languageType, @($languageTag))
            if (-not $ocrEngineType::IsLanguageSupported($language)) {
                return [ordered]@{ available = $false; languages = $languages; requestedLanguage = $requestedTag; fallbackUsed = $false; text = ''; error = "The requested OCR language is not installed: $requestedTag" }
            }
            $engine = $ocrEngineType::TryCreateFromLanguage($language)
            $result = Wait-WindowsRuntimeOperation ($engine.RecognizeAsync($softwareBitmap)) $ocrResultType
            return [ordered]@{ available = $true; languages = $languages; requestedLanguage = $requestedTag; effectiveLanguage = $languageTag; fallbackUsed = $fallbackUsed; text = [string]$result.Text; error = $null }
        } finally {
            if ($null -ne $stream) { $stream.Dispose() }
        }
    } catch {
        return [ordered]@{ available = $true; languages = @(); text = ''; error = $_.Exception.Message }
    }
}

function Get-ModuleProbe([Diagnostics.Process] $Process, [string] $ExpectedModule) {
    $paths = @()
    $error = $null
    try {
        $Process.Refresh()
        $paths = @($Process.Modules | ForEach-Object { $_.FileName })
    } catch {
        $error = $_.Exception.Message
    }
    $observed = @($paths | Where-Object {
            [string]::Equals([IO.Path]::GetFullPath($_), [IO.Path]::GetFullPath($ExpectedModule), [StringComparison]::OrdinalIgnoreCase)
        }).Count -gt 0
    return [ordered]@{ status = 'OBSERVED'; expectedPath = $ExpectedModule; observed = $observed; loadedModuleCount = $paths.Count; loadedModulePaths = $paths; error = $error }
}

function Get-RuntimeLogProbe([string] $ExpectedModule, [int] $GamePid, [DateTime] $RunStartUtc) {
    $path = Join-Path (Split-Path -Parent $ExpectedModule) 'SoulMod.Runtime.log'
    $read = Read-TextFileBounded $path 5 'runtime log'
    $text = [string]$read.text
    $hit = Measure-TranslationHit $text
    $freshness = Test-RuntimeLogFreshness -LogPath $path -GamePid $GamePid -LogText $text -RunStartUtc $RunStartUtc
    return [ordered]@{
        path = $path
        exists = $read.status -eq 'OBSERVED'
        status = $read.status
        elapsedMs = $read.elapsedMs
        error = $read.error
        byteLength = if ($read.status -eq 'OBSERVED') { [Text.Encoding]::UTF8.GetByteCount($text) } else { 0 }
        moduleInitialized = $text.Contains('SoulMod Logger Subsystem Initialized')
        drawTextHooksInstalled = $text.Contains('[PHASE2A] Installed 7/7 draw-text family hooks')
        restartCount = [Regex]::Matches($text, 'restart requested builtin=game_restart reason=global-json-and-font-ready').Count
        phase1Errors = [Regex]::Matches($text, '\[PHASE1_ERROR\]').Count
        translationHit = if ($read.status -eq 'OBSERVED') { [int]$hit.translationHit } else { 0 }
        redirectHits = [int]$hit.redirectHits
        epochAppliedEvents = [int]$hit.epochAppliedEvents
        runPidBound = [bool]$freshness.runPidBound
        logFresh = [bool]$freshness.fresh
        logFreshnessReason = [string]$freshness.reason
        lastWriteTimeUtc = $freshness.lastWriteTimeUtc
    }
}

function Get-AurieLogProbe([string] $Root) {
    $path = Join-Path $Root 'aurie.log'
    $read = Read-TextFileBounded $path 5 'Aurie log'
    return [ordered]@{
        path = $path
        exists = $read.status -eq 'OBSERVED'
        status = $read.status
        elapsedMs = $read.elapsedMs
        error = $read.error
        byteLength = if ($read.status -eq 'OBSERVED') { [Text.Encoding]::UTF8.GetByteCount([string]$read.text) } else { 0 }
        text = [string]$read.text
    }
}

function Invoke-BoundedWorker([string] $Operation, [string] $Root, [string] $ResultPath, [int] $Timeout) {
    $stopwatch = [Diagnostics.Stopwatch]::StartNew()
    $arguments = @(
        '-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-File', $PSCommandPath,
        '-GamePid', "$GamePid", '-ExecutablePath', $ExecutablePath, '-ExecutionRoot', $Root,
        '-ModulePath', $ModulePath, '-ScreenshotPath', $ScreenshotPath,
        '-ScenarioEvidencePath', $ResultPath, '-Scenario', $Scenario,
        '-LanguageConfigurationPath', $LanguageConfigurationPath,
        '-TimeoutSeconds', "$TimeoutSeconds", '-OcrTimeoutSeconds', "$OcrTimeoutSeconds",
        '-WorkerOperation', $Operation
    )
    $command = 'powershell.exe ' + (($arguments | ForEach-Object { ConvertTo-ProcessArgument ([string]$_) }) -join ' ')
    Write-WorkerStage $Operation 'start' ("timeout=${Timeout}s result=${ResultPath}")
    $worker = Start-ManagedProcess 'powershell.exe' $arguments $Root
    try {
        if (-not $worker.WaitForExit($Timeout * 1000)) {
            Stop-WorkerTreeBounded $worker "$Operation worker"
            return [ordered]@{ status = ($Operation.ToUpperInvariant() + '_TIMEOUT'); elapsedMs = $stopwatch.ElapsedMilliseconds; error = "$Operation exceeded $Timeout seconds." }
        }
        $exitCode = Get-WorkerExitCodeFailClosed $worker "$Operation worker" $command $Timeout
        if ($exitCode -ne 0 -or -not (Test-Path -LiteralPath $ResultPath -PathType Leaf)) {
            return [ordered]@{ status = ($Operation.ToUpperInvariant() + '_FAILED'); elapsedMs = $stopwatch.ElapsedMilliseconds; error = "$Operation worker exited with code $exitCode." }
        }
        $read = Read-TextFileBounded $ResultPath 3 "$Operation result"
        if ($read.status -ne 'OBSERVED') {
            return [ordered]@{ status = $read.status; elapsedMs = $stopwatch.ElapsedMilliseconds; error = $read.error }
        }
        $result = $read.text | ConvertFrom-Json
        $result | Add-Member -NotePropertyName elapsedMs -NotePropertyValue $stopwatch.ElapsedMilliseconds -Force
        return $result
    } finally {
        if (-not $worker.HasExited) { Stop-WorkerTreeBounded $worker "$Operation worker" }
        Write-WorkerStage $Operation 'finish' ("elapsedMs=" + $stopwatch.ElapsedMilliseconds)
        $worker.Dispose()
        Remove-Item -LiteralPath $ResultPath -Force -ErrorAction SilentlyContinue
    }
}

function Invoke-BoundedModuleProbe([string] $Root, [int] $Timeout) {
    $resultPath = Join-Path $Root ('.soulmod-module-result-' + [Guid]::NewGuid().ToString('N') + '.json')
    $result = Invoke-BoundedWorker 'ModuleProbe' $Root $resultPath $Timeout
    if ([string]$result.status -eq 'MODULEPROBE_TIMEOUT') {
        $result.status = 'MODULE_PROBE_TIMEOUT'
        $result | Add-Member -NotePropertyName observed -NotePropertyValue $null
    }
    return $result
}

function Close-GameBounded([Diagnostics.Process] $Process, [string] $Root, [DateTime] $DeadlineUtc) {
    $remaining = [Math]::Max(1, [Math]::Floor(($DeadlineUtc - [DateTime]::UtcNow).TotalSeconds))
    $resultPath = Join-Path $Root ('.soulmod-close-result-' + [Guid]::NewGuid().ToString('N') + '.json')
    $close = Invoke-BoundedWorker 'CloseGame' $Root $resultPath ([Math]::Min(5, $remaining))
    $remainingMilliseconds = [Math]::Max(0, [int](($DeadlineUtc - [DateTime]::UtcNow).TotalMilliseconds))
    $cleanExit = $Process.WaitForExit($remainingMilliseconds)
    return [ordered]@{ status = if ($cleanExit) { 'CLEAN_EXIT' } else { 'CLEAN_EXIT_TIMEOUT' }; cleanExit = $cleanExit; closeRequest = $close }
}

function Write-ScenarioReceipt([string] $Path, [object] $Receipt, [int] $Timeout) {
    $stopwatch = [Diagnostics.Stopwatch]::StartNew()
    $parent = Split-Path -Parent $Path
    New-Item -ItemType Directory -Path $parent -Force | Out-Null
    $json = $Receipt | ConvertTo-Json -Depth 12
    $bytes = [Text.UTF8Encoding]::new($true).GetBytes($json)
    $stream = [IO.FileStream]::new($Path, [IO.FileMode]::Create, [IO.FileAccess]::Write, [IO.FileShare]::Read, 4096, $true)
    try {
        $task = $stream.WriteAsync($bytes, 0, $bytes.Length)
        if (-not $task.Wait($Timeout * 1000)) { Fail 'RECEIPT_WRITE_TIMEOUT' "Scenario receipt write exceeded $Timeout seconds." }
        $task.GetAwaiter().GetResult()
        return $stopwatch.ElapsedMilliseconds
    } finally {
        $stream.Dispose()
    }
}

# Main (must come AFTER function defs: this host's WinPS -File resolves forward calls as missing).
function Hide-PidConsoles([int] $TargetPid) {
    $script:consoleHandles = @()
    $script:consoleOwner = [uint32]$TargetPid
    $callback = [SoulModScenario.NativeMethods+EnumWindowsProc]{
        param([IntPtr] $handle, [IntPtr] $parameter)
        $id = [uint32]0
        [void][SoulModScenario.NativeMethods]::GetWindowThreadProcessId($handle, [ref]$id)
        if ($id -ne $script:consoleOwner) { return $true }
        $cls = [Text.StringBuilder]::new(256)
        [void][SoulModScenario.NativeMethods]::GetClassName($handle, $cls, $cls.Capacity)
        if ($cls.ToString() -eq 'ConsoleWindowClass') { $script:consoleHandles += $handle }
        return $true
    }
    [void][SoulModScenario.NativeMethods]::EnumWindows($callback, [IntPtr]::Zero)
    foreach ($h in $script:consoleHandles) { [void][SoulModScenario.NativeMethods]::ShowWindow($h, 0) }
    return $script:consoleHandles.Count
}
$ExePath = $args[0]
$OutDir = $args[1]
'PROBE_ALIVE exe=' + $args[0]
# Single-instance engine: orphans from earlier probes block new windows.
foreach ($p in @(Get-Process DELTARUNE -ErrorAction SilentlyContinue)) {
    try { Stop-Process -Id $p.Id -Force } catch { }
}
Start-Sleep -Seconds 2
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
Initialize-WindowsInterop
New-Item -ItemType Directory -Path $OutDir -Force | Out-Null
$game = Start-Process -FilePath $ExePath -WorkingDirectory (Split-Path -Parent $ExePath) -PassThru
try {
    $deadline = [DateTime]::UtcNow.AddSeconds(120)
    $window = [IntPtr]::Zero
    'PROBE: waiting for game window (up to 120s)...'
    while ([DateTime]::UtcNow -lt $deadline) {
        $game.Refresh()
        if ($game.HasExited) { Fail 'GAME_EXITED' 'Game exited during boot.' }
        try { $window = Wait-ForMainWindow $game ([DateTime]::UtcNow.AddSeconds(3)) } catch { $window = [IntPtr]::Zero }
        if ($window -ne [IntPtr]::Zero) { break }
        Start-Sleep -Milliseconds 500
    }
    $game.Refresh()
    'PROBE: game exited=' + $game.HasExited
    if ($window -eq [IntPtr]::Zero) { Fail 'NO_WINDOW' 'No game window in 120s.' }
    'PROBE: window acquired.'
    [void][SoulModScenario.NativeMethods]::SetForegroundWindow($window)
    $hidden = Hide-PidConsoles $game.Id
    'CONSOLES_HIDDEN: ' + $hidden
    Start-Sleep -Seconds 8
    $steps = @(
        @{ name = 'boot'; keys = @(); waitMs = 0 },
        @{ name = 'enter1'; keys = @('{ENTER}'); waitMs = 2500 },
        @{ name = 'z1'; keys = @('z'); waitMs = 2500 },
        @{ name = 'enter2'; keys = @('{ENTER}'); waitMs = 2500 },
        @{ name = 'left-z'; keys = @('{LEFT}','z'); waitMs = 2500 },
        @{ name = 'right-z'; keys = @('{RIGHT}','z'); waitMs = 2500 },
        @{ name = 'z-alone'; keys = @('z'); waitMs = 2500 },
        @{ name = 'enter3'; keys = @('{ENTER}'); waitMs = 3000 },
        @{ name = 'up-enter'; keys = @('{UP}','{ENTER}'); waitMs = 2500 }
    )
    $i = 0
    foreach ($s in $steps) {
        foreach ($k in $s.keys) {
            # SendWait blocks forever when the target pump stalls (seen in sandbox);
            # Send posts and returns, pacing is ours.
            [System.Windows.Forms.SendKeys]::Send($k)
            Start-Sleep -Milliseconds 600
        }
        $game.Refresh()
        try { $window = Wait-ForMainWindow $game ([DateTime]::UtcNow.AddSeconds(2)) } catch { }
        # Console occludes the canvas: force the game window frontmost before capture.
        try {
            [void][SoulModScenario.NativeMethods]::ShowWindow($window, 9)
            [void][SoulModScenario.NativeMethods]::SetForegroundWindow($window)
            Start-Sleep -Milliseconds 500
        } catch { }
        $shot = Join-Path $OutDir ("step{0}-{1}.png" -f $i, $s.name)
        try {
            Save-WindowScreenshot $window $shot | Out-Null
            'SHOT[{0}]: ok' -f $s.name
        } catch { 'SHOT_FAIL[{0}]: {1}' -f $s.name, $_.Exception.Message }
        $i++
    }
} finally {
    if (-not $game.HasExited) { Stop-Process -Id $game.Id -Force }
}
'PROBE_DONE'
