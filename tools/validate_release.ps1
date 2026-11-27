[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [string] $BundlePath,
    [Parameter(Mandatory = $true)]
    [string] $InstallDirectory,
    [string] $ArchiveSha256Path
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$RequiredPaths = @(
    'launcher/SoulMod.Launcher.exe',
    'launcher/SoulMod.Launcher.dll',
    'launcher/SoulMod.Launcher.deps.json',
    'launcher/SoulMod.Launcher.runtimeconfig.json',
    'launcher/SoulMod.ExecutionCopy.dll',
    'launcher/SoulMod.Package.dll',
    'runtime/SoulMod.Runtime.dll',
    'notices/LICENSE',
    'notices/NOTICE',
    'notices/THIRD_PARTY_NOTICES.md',
    'schemas/manifest.schema.json',
    'schemas/operations.schema.json',
    'bootstrap/build_windows.ps1',
    'docs/README.md',
    'docs/PROJECT_README.md',
    'docs/mod-format.md',
    'docs/mod-api.md'
)

function Fail([string] $Code, [string] $Message) {
    throw [InvalidOperationException]::new("ERROR[$Code] $Message")
}

function Resolve-RequiredFile([string] $Path, [string] $Name) {
    $resolved = Resolve-Path -LiteralPath $Path -ErrorAction SilentlyContinue
    if ($null -eq $resolved -or -not (Test-Path -LiteralPath $resolved.Path -PathType Leaf)) {
        Fail 'PREREQUISITE_MISSING' "$Name file is missing: $Path"
    }
    return $resolved.ProviderPath
}

function Assert-EmptyDirectory([string] $Path) {
    if (-not (Test-Path -LiteralPath $Path)) {
        New-Item -ItemType Directory -Path $Path -Force | Out-Null
    }
    $resolved = Resolve-Path -LiteralPath $Path -ErrorAction Stop
    if (-not (Test-Path -LiteralPath $resolved.Path -PathType Container)) {
        Fail 'INSTALL_NOT_DIRECTORY' "InstallDirectory is not a directory: $Path"
    }
    if ($null -ne (Get-ChildItem -LiteralPath $resolved.Path -Force | Select-Object -First 1)) {
        Fail 'INSTALL_NOT_EMPTY' "InstallDirectory must be empty: $($resolved.Path)"
    }
    return $resolved.ProviderPath
}

function Get-NormalizedEntryPath([string] $EntryName) {
    if ([string]::IsNullOrWhiteSpace($EntryName) -or $EntryName.Contains('\') -or $EntryName.StartsWith('/') -or $EntryName -match '^[A-Za-z]:') {
        Fail 'UNSAFE_ARCHIVE_PATH' "Archive entry path is not canonical: $EntryName"
    }
    $segments = $EntryName.Split('/')
    if ($segments | Where-Object { $_ -eq '' -or $_ -eq '.' -or $_ -eq '..' }) {
        Fail 'UNSAFE_ARCHIVE_PATH' "Archive entry path escapes its package root: $EntryName"
    }
    return $EntryName
}

function Assert-NoLeakage([string] $EntryPath) {
    $segments = $EntryPath.Split('/')
    if ($segments | Where-Object { $_ -ieq 'scratch' -or $_ -ieq 'artifacts' -or $_ -ieq '.omo' -or $_ -ieq 'bin' -or $_ -ieq 'obj' -or $_ -ieq 'tests' }) {
        Fail 'LEAKAGE_SCRATCH_OR_ARTIFACT' "Archive contains forbidden scratch or generated path: $EntryPath"
    }
    $fileName = $segments[$segments.Count - 1]
    if ($fileName -imatch '^(data\.win|patched[-_]?data\.win|deltarune\.exe|undertale\.exe|game\.win)$') {
        Fail 'LEAKAGE_GAME_FILE' "Archive contains forbidden game file: $EntryPath"
    }
}

function Read-ArchiveEntryText([System.IO.Compression.ZipArchive] $Archive, [string] $Name) {
    $entry = $Archive.GetEntry($Name)
    if ($null -eq $entry) { Fail 'MANIFEST_MISSING' "Archive entry is missing: $Name" }
    $reader = [System.IO.StreamReader]::new($entry.Open(), [System.Text.Encoding]::UTF8, $true)
    try { return $reader.ReadToEnd() } finally { $reader.Dispose() }
}

function Assert-CompleteProjectLicense([string] $LicenseText, [string] $EntryName) {
    if ($LicenseText -match '\[Full GPL-3\.0 License Text\]' -or
        $LicenseText -notmatch '(?m)^\s*GNU GENERAL PUBLIC LICENSE\s*$' -or
        $LicenseText -notmatch '(?m)^\s*Version 3, 29 June 2007\s*$' -or
        $LicenseText -notmatch '(?m)^\s*END OF TERMS AND CONDITIONS\s*$' -or
        $LicenseText -notmatch '(?m)^\s*How to Apply These Terms to Your New Programs\s*$') {
        Fail 'LICENSE_INCOMPLETE' "Project license is missing the complete GPL-3.0 text: $EntryName"
    }
}

try {
    $bundle = Resolve-RequiredFile $BundlePath 'Bundle'
    if ([string]::IsNullOrWhiteSpace($ArchiveSha256Path)) { $ArchiveSha256Path = "$bundle.sha256" }
    $archiveHashFile = Resolve-RequiredFile $ArchiveSha256Path 'Bundle SHA-256 companion'
    $expectedArchiveHash = ((Get-Content -LiteralPath $archiveHashFile -Raw).Trim() -split '\s+')[0].ToLowerInvariant()
    if ($expectedArchiveHash -notmatch '^[0-9a-f]{64}$') { Fail 'ARCHIVE_HASH_FORMAT' "Invalid SHA-256 companion: $archiveHashFile" }
    $actualArchiveHash = (Get-FileHash -LiteralPath $bundle -Algorithm SHA256).Hash.ToLowerInvariant()
    if ($expectedArchiveHash -ne $actualArchiveHash) { Fail 'ARCHIVE_HASH_MISMATCH' 'Bundle SHA-256 does not match its companion file.' }
    $install = Assert-EmptyDirectory $InstallDirectory
    Add-Type -AssemblyName System.IO.Compression
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $stream = [System.IO.File]::OpenRead($bundle)
    try {
        $archive = [System.IO.Compression.ZipArchive]::new($stream, [System.IO.Compression.ZipArchiveMode]::Read, $false)
        try {
            $entries = @($archive.Entries | Where-Object { -not $_.FullName.EndsWith('/') })
            if ($entries.Count -eq 0) { Fail 'ARCHIVE_EMPTY' 'Bundle contains no files.' }
            $paths = [System.Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
            foreach ($entry in $entries) {
                $entryPath = Get-NormalizedEntryPath $entry.FullName
                if (-not $paths.Add($entryPath)) { Fail 'DUPLICATE_ARCHIVE_PATH' "Archive contains a duplicate path: $entryPath" }
                Assert-NoLeakage $entryPath
            }
            $entryNames = [System.Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
            foreach ($entryPath in $paths) { [void]$entryNames.Add($entryPath) }
            $roots = @($paths | ForEach-Object { $_.Split('/')[0] } | Select-Object -Unique)
            if ($roots.Count -ne 1 -or $roots[0] -notmatch '^SoulMod-[0-9]+\.[0-9]+\.[0-9]+(?:-[A-Za-z0-9.-]+)?$') {
                Fail 'PACKAGE_ROOT' 'Bundle must contain exactly one versioned SoulMod package root.'
            }
            $root = $roots[0]
            $manifestEntryName = "$root/bundle.manifest.json"
            if (-not $entryNames.Contains($manifestEntryName)) { Fail 'MANIFEST_MISSING' "Archive entry is missing: $manifestEntryName" }
            $manifest = Read-ArchiveEntryText $archive $manifestEntryName | ConvertFrom-Json
            if ($manifest.schemaVersion -ne 1 -or $manifest.packageName -ne $root -or [string]::IsNullOrWhiteSpace($manifest.version) -or -not $manifest.executionCopyOnly) {
                Fail 'MANIFEST_INVALID' 'Bundle manifest has an unsupported package identity or does not declare execution-copy-only behavior.'
            }
            $manifestPaths = [System.Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
            foreach ($record in @($manifest.files)) {
                if ($null -eq $record -or [string]::IsNullOrWhiteSpace($record.path) -or [string]::IsNullOrWhiteSpace($record.sha256) -or $record.sha256 -notmatch '^[0-9a-f]{64}$' -or $record.size -lt 0) {
                    Fail 'MANIFEST_INVALID' 'Bundle manifest contains an invalid file record.'
                }
                if (-not $manifestPaths.Add([string]$record.path)) { Fail 'MANIFEST_INVALID' "Bundle manifest duplicates a file path: $($record.path)" }
                $entryName = "$root/$($record.path)"
                if (-not $entryNames.Contains($entryName)) { Fail 'MANIFEST_MISSING_FILE' "Manifest references missing archive entry: $entryName" }
                $entry = $archive.GetEntry($entryName)
                if ($entry.Length -ne [Int64]$record.size) { Fail 'PAYLOAD_SIZE_MISMATCH' "Payload size differs from manifest: $entryName" }
                $hash = [Security.Cryptography.SHA256]::Create()
                try {
                    $entryStream = $entry.Open()
                    try { $actualHash = ([BitConverter]::ToString($hash.ComputeHash($entryStream))).Replace('-', '').ToLowerInvariant() } finally { $entryStream.Dispose() }
                } finally { $hash.Dispose() }
                if ($actualHash -ne $record.sha256) { Fail 'PAYLOAD_HASH_MISMATCH' "Payload SHA-256 differs from manifest: $entryName" }
            }
            $expectedPaths = @($RequiredPaths + 'bundle.manifest.json') | Sort-Object
            $actualPaths = @($paths | ForEach-Object { $_.Substring($root.Length + 1) } | Sort-Object)
            if (Compare-Object -ReferenceObject $expectedPaths -DifferenceObject $actualPaths) { Fail 'ALLOWLIST_MISMATCH' 'Bundle contains missing or unallowlisted payload paths.' }
            if (Compare-Object -ReferenceObject $RequiredPaths -DifferenceObject @($manifestPaths | Sort-Object)) { Fail 'MANIFEST_ALLOWLIST_MISMATCH' 'Bundle manifest does not exactly describe the required payload set.' }
            $noticeText = Read-ArchiveEntryText $archive "$root/notices/THIRD_PARTY_NOTICES.md"
            if ($noticeText -notmatch 'Aurie Framework' -or $noticeText -notmatch 'YYToolkit') { Fail 'NOTICE_INCOMPLETE' 'Third-party notice does not disclose Aurie and YYToolkit.' }
            $licenseText = Read-ArchiveEntryText $archive "$root/notices/LICENSE"
            Assert-CompleteProjectLicense $licenseText "$root/notices/LICENSE"
            $guideText = Read-ArchiveEntryText $archive "$root/docs/README.md"
            if ($guideText -notmatch 'execution copy' -or $guideText -notmatch 'not included') { Fail 'EXECUTION_COPY_DISCLOSURE_MISSING' 'Release guide must disclose execution-copy behavior and excluded game files.' }
            [System.IO.Compression.ZipFileExtensions]::ExtractToDirectory($archive, $install)
            Write-Output "RELEASE_VALID|archive=$bundle|sha256=$actualArchiveHash|package=$root|files=$($RequiredPaths.Count)|install=$install"
        } finally {
            $archive.Dispose()
        }
    } finally {
        $stream.Dispose()
    }
    exit 0
} catch {
    Write-Error $_.Exception.Message
    exit 1
}
