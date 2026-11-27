[CmdletBinding()]
param(
    [string] $RepoRoot,
    [Parameter(Mandatory = $true)]
    [string] $OutputDirectory,
    [ValidatePattern('^[0-9]+\.[0-9]+\.[0-9]+(?:-[A-Za-z0-9.-]+)?$')]
    [string] $Version = '0.1.0',
    [string] $LauncherOutputDirectory,
    [string] $RuntimeDllPath
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

function Fail([string] $Code, [string] $Message) {
    throw [InvalidOperationException]::new("ERROR[$Code] $Message")
}

function Resolve-RequiredDirectory([string] $Path, [string] $Name) {
    $resolved = Resolve-Path -LiteralPath $Path -ErrorAction SilentlyContinue
    if ($null -eq $resolved -or -not (Test-Path -LiteralPath $resolved.Path -PathType Container)) {
        Fail 'PREREQUISITE_MISSING' "$Name directory is missing: $Path"
    }
    return $resolved.Path
}

function Resolve-RequiredFile([string] $Path, [string] $Name) {
    $resolved = Resolve-Path -LiteralPath $Path -ErrorAction SilentlyContinue
    if ($null -eq $resolved -or -not (Test-Path -LiteralPath $resolved.Path -PathType Leaf)) {
        Fail 'PREREQUISITE_MISSING' "$Name file is missing: $Path"
    }
    return $resolved.Path
}

function Assert-EmptyDirectory([string] $Path, [string] $Name) {
    if (-not (Test-Path -LiteralPath $Path)) {
        New-Item -ItemType Directory -Path $Path -Force | Out-Null
    }
    $resolved = Resolve-RequiredDirectory $Path $Name
    if ($null -ne (Get-ChildItem -LiteralPath $resolved -Force | Select-Object -First 1)) {
        Fail 'TARGET_NOT_EMPTY' "$Name must be empty: $resolved"
    }
    return $resolved
}

function Copy-PayloadFile([string] $Source, [string] $Destination, [System.Collections.ArrayList] $Records) {
    $destinationDirectory = Split-Path -Parent $Destination
    New-Item -ItemType Directory -Path $destinationDirectory -Force | Out-Null
    Copy-Item -LiteralPath $Source -Destination $Destination -Force
    $relativePath = $Destination.Substring($script:StagingRoot.Length + 1).Replace('\', '/')
    [void]$Records.Add([ordered]@{
            path = $relativePath
            sha256 = (Get-FileHash -LiteralPath $Destination -Algorithm SHA256).Hash.ToLowerInvariant()
            size = (Get-Item -LiteralPath $Destination).Length
        })
}

function Write-CanonicalZip([string] $SourceRoot, [string] $ArchivePath) {
    Add-Type -AssemblyName System.IO.Compression
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $archive = [System.IO.File]::Open($ArchivePath, [System.IO.FileMode]::CreateNew)
    try {
        $zip = [System.IO.Compression.ZipArchive]::new($archive, [System.IO.Compression.ZipArchiveMode]::Create, $false)
        try {
            Get-ChildItem -LiteralPath $SourceRoot -File -Recurse | Sort-Object FullName | ForEach-Object {
                $relativePath = $_.FullName.Substring((Split-Path -Parent $SourceRoot).Length + 1).Replace('\', '/')
                $entry = $zip.CreateEntry($relativePath, [System.IO.Compression.CompressionLevel]::Optimal)
                $entry.LastWriteTime = [DateTimeOffset]::new(1980, 1, 1, 0, 0, 0, [TimeSpan]::Zero)
                $entryStream = $entry.Open()
                try {
                    $inputStream = [System.IO.File]::OpenRead($_.FullName)
                    try { $inputStream.CopyTo($entryStream) } finally { $inputStream.Dispose() }
                } finally {
                    $entryStream.Dispose()
                }
            }
        } finally {
            $zip.Dispose()
        }
    } finally {
        $archive.Dispose()
    }
}

try {
    if ([string]::IsNullOrWhiteSpace($RepoRoot)) { $RepoRoot = Join-Path $PSScriptRoot '..' }
    $script:RepoRoot = Resolve-RequiredDirectory $RepoRoot 'RepoRoot'
    $output = Assert-EmptyDirectory $OutputDirectory 'OutputDirectory'
    if ([string]::IsNullOrWhiteSpace($LauncherOutputDirectory)) {
        $LauncherOutputDirectory = Join-Path $script:RepoRoot 'converter/SoulMod.Launcher/bin/Release/net8.0-windows'
    }
    if ([string]::IsNullOrWhiteSpace($RuntimeDllPath)) {
        $RuntimeDllPath = Join-Path $script:RepoRoot 'runtime/build/SoulMod.Runtime/Release/SoulMod.Runtime.dll'
    }
    $launcher = Resolve-RequiredDirectory $LauncherOutputDirectory 'Launcher output'
    $runtime = Resolve-RequiredFile $RuntimeDllPath 'SoulMod.Runtime.dll'
    $packageName = "SoulMod-$Version"
    $archivePath = Join-Path $output "$packageName.zip"
    $archiveHashPath = "$archivePath.sha256"
    $staging = Join-Path ([System.IO.Path]::GetTempPath()) "soulmod-release-$([Guid]::NewGuid().ToString('N'))"
    $script:StagingRoot = Join-Path $staging $packageName
    New-Item -ItemType Directory -Path $script:StagingRoot -Force | Out-Null
    try {
        $payload = @(
            @{ source = Join-Path $launcher 'SoulMod.Launcher.exe'; destination = 'launcher/SoulMod.Launcher.exe'; name = 'launcher executable' },
            @{ source = Join-Path $launcher 'SoulMod.Launcher.dll'; destination = 'launcher/SoulMod.Launcher.dll'; name = 'launcher assembly' },
            @{ source = Join-Path $launcher 'SoulMod.Launcher.deps.json'; destination = 'launcher/SoulMod.Launcher.deps.json'; name = 'launcher dependency manifest' },
            @{ source = Join-Path $launcher 'SoulMod.Launcher.runtimeconfig.json'; destination = 'launcher/SoulMod.Launcher.runtimeconfig.json'; name = 'launcher runtime configuration' },
            @{ source = Join-Path $launcher 'SoulMod.ExecutionCopy.dll'; destination = 'launcher/SoulMod.ExecutionCopy.dll'; name = 'execution-copy dependency' },
            @{ source = Join-Path $launcher 'SoulMod.Package.dll'; destination = 'launcher/SoulMod.Package.dll'; name = 'package dependency' },
            @{ source = $runtime; destination = 'runtime/SoulMod.Runtime.dll'; name = 'runtime module' },
            @{ source = Join-Path $script:RepoRoot 'LICENSE'; destination = 'notices/LICENSE'; name = 'project license' },
            @{ source = Join-Path $script:RepoRoot 'NOTICE'; destination = 'notices/NOTICE'; name = 'project notice' },
            @{ source = Join-Path $script:RepoRoot 'THIRD_PARTY_NOTICES.md'; destination = 'notices/THIRD_PARTY_NOTICES.md'; name = 'third-party notices' },
            @{ source = Join-Path $script:RepoRoot 'shared/schema/manifest.schema.json'; destination = 'schemas/manifest.schema.json'; name = 'manifest schema' },
            @{ source = Join-Path $script:RepoRoot 'shared/schema/operations.schema.json'; destination = 'schemas/operations.schema.json'; name = 'operations schema' },
            @{ source = Join-Path $script:RepoRoot 'tools/build_windows.ps1'; destination = 'bootstrap/build_windows.ps1'; name = 'Windows build bootstrap' },
            @{ source = Join-Path $script:RepoRoot 'release/README.md'; destination = 'docs/README.md'; name = 'release guide' },
            @{ source = Join-Path $script:RepoRoot 'README.md'; destination = 'docs/PROJECT_README.md'; name = 'project documentation' },
            @{ source = Join-Path $script:RepoRoot 'docs/mod-format.md'; destination = 'docs/mod-format.md'; name = 'mod format documentation' },
            @{ source = Join-Path $script:RepoRoot 'docs/mod-api.md'; destination = 'docs/mod-api.md'; name = 'mod API documentation' }
        )
        $records = [System.Collections.ArrayList]::new()
        foreach ($item in $payload) {
            $source = Resolve-RequiredFile $item.source $item.name
            Copy-PayloadFile $source (Join-Path $script:StagingRoot $item.destination) $records
        }
        $orderedRecords = @($records | Sort-Object { $_.path })
        $manifest = [ordered]@{
            schemaVersion = 1
            packageName = $packageName
            version = $Version
            executionCopyOnly = $true
            files = $orderedRecords
        }
        $manifestPath = Join-Path $script:StagingRoot 'bundle.manifest.json'
        [System.IO.File]::WriteAllText($manifestPath, ($manifest | ConvertTo-Json -Depth 4), [System.Text.UTF8Encoding]::new($false))
        Write-CanonicalZip $script:StagingRoot $archivePath
        $archiveHash = (Get-FileHash -LiteralPath $archivePath -Algorithm SHA256).Hash.ToLowerInvariant()
        [System.IO.File]::WriteAllText($archiveHashPath, "$archiveHash  $packageName.zip`n", [System.Text.UTF8Encoding]::new($false))
        Write-Output "RELEASE_CREATED|archive=$archivePath|sha256=$archiveHash|files=$($orderedRecords.Count)"
    } finally {
        if (Test-Path -LiteralPath $staging) { Remove-Item -LiteralPath $staging -Recurse -Force }
    }
    exit 0
} catch {
    Write-Error $_.Exception.Message
    exit 1
}
