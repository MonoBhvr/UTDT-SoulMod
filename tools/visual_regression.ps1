[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][string] $BaselinePath,
    [Parameter(Mandatory = $true)][string] $ActualPath,
    [Parameter(Mandatory = $true)][string] $EvidencePath,
    [ValidateRange(0, 100000000)][int] $MaximumDifferentPixels = 0
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

function Fail([string] $Code, [string] $Message) {
    throw [InvalidOperationException]::new("ERROR[$Code] $Message")
}

foreach ($input in @(@{ path = $BaselinePath; name = 'baseline screenshot' }, @{ path = $ActualPath; name = 'actual screenshot' })) {
    if (-not (Test-Path -LiteralPath $input.path -PathType Leaf)) { Fail 'VISUAL_INPUT_MISSING' "$($input.name) is missing: $($input.path)" }
}

$compare = Get-Command 'magick.exe' -CommandType Application -ErrorAction SilentlyContinue
if ($null -eq $compare) { Fail 'VISUAL_COMPARATOR_MISSING' 'ImageMagick magick.exe is required for authentic screenshot comparison.' }

$differencePath = [IO.Path]::ChangeExtension($EvidencePath, '.difference.png')
$metricsPath = [IO.Path]::ChangeExtension($EvidencePath, '.metrics.txt')
$process = Start-Process -FilePath $compare.Source -ArgumentList @('compare', '-metric', 'AE', $BaselinePath, $ActualPath, $differencePath) -PassThru -NoNewWindow -RedirectStandardError $metricsPath
try {
    if (-not $process.WaitForExit(60000)) {
        & taskkill.exe '/PID' $process.Id '/T' '/F' | Out-Null
        Fail 'VISUAL_COMPARATOR_TIMEOUT' 'ImageMagick compare exceeded 60 seconds and was terminated.'
    }
    $metrics = (Get-Content -LiteralPath $metricsPath -Raw).Trim()
    if ($metrics -notmatch '^\d+$') { Fail 'VISUAL_METRICS_INVALID' "ImageMagick did not report an absolute-error pixel count: $metrics" }
    $differentPixels = [int64]$metrics
    [ordered]@{
        provenance = 'promoted-runtime-capture-required'
        baseline = (Get-FileHash -LiteralPath $BaselinePath -Algorithm SHA256).Hash
        actual = (Get-FileHash -LiteralPath $ActualPath -Algorithm SHA256).Hash
        differentPixels = $differentPixels
        maximumDifferentPixels = $MaximumDifferentPixels
        differenceImage = $differencePath
        status = if ($differentPixels -le $MaximumDifferentPixels) { 'PASS' } else { 'FAIL' }
    } | ConvertTo-Json | Set-Content -LiteralPath $EvidencePath -Encoding UTF8
    if ($differentPixels -gt $MaximumDifferentPixels) { Fail 'VISUAL_REGRESSION' "Screenshot differs by $differentPixels pixels; maximum is $MaximumDifferentPixels." }
} finally {
    if (-not $process.HasExited) { & taskkill.exe '/PID' $process.Id '/T' '/F' | Out-Null }
    $process.Dispose()
}
