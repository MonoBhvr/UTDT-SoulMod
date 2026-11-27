using System.Diagnostics;
using System.Security.Cryptography;
using System.Text.Json;

namespace SoulMod.GameMakerDiff;

internal static class UmtWorkerClient
{
    internal const int ProtocolVersion = 5;
    internal const string ParserVersion = "undertalemodlib-0.8.4.1";
    private static readonly JsonSerializerOptions JsonOptions = new()
    {
        PropertyNameCaseInsensitive = true,
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase
    };

    internal static WorkerResult Run(string basePath, string patchedPath, string stagingDirectory)
    {
        string requestPath = Path.Combine(stagingDirectory, "request.json");
        var request = new WorkerRequest
        {
            ProtocolVersion = ProtocolVersion,
            ParserVersion = ParserVersion,
            BasePath = basePath,
            PatchedPath = patchedPath,
            ExpectedBaseSha256 = GameMakerDiffer.ComputeSha256File(basePath),
            ExpectedPatchedSha256 = GameMakerDiffer.ComputeSha256File(patchedPath),
            OutputStagingDirectory = stagingDirectory
        };
        File.WriteAllBytes(requestPath, JsonSerializer.SerializeToUtf8Bytes(request, JsonOptions));

        string workerExecutable = ResolveWorkerExecutable();
        var startInfo = new ProcessStartInfo
        {
            FileName = workerExecutable,
            WorkingDirectory = Path.GetDirectoryName(workerExecutable)!,
            UseShellExecute = false,
            RedirectStandardOutput = true,
            RedirectStandardError = true,
            CreateNoWindow = true
        };
        startInfo.ArgumentList.Add("--request");
        startInfo.ArgumentList.Add(requestPath);

        using Process process = Process.Start(startInfo)
            ?? throw new InvalidOperationException("Could not start the UndertaleModLib worker.");
        Task<string> stdoutTask = process.StandardOutput.ReadToEndAsync();
        Task<string> stderrTask = process.StandardError.ReadToEndAsync();
        if (!process.WaitForExit((int)TimeSpan.FromMinutes(2).TotalMilliseconds))
        {
            process.Kill(true);
            process.WaitForExit();
            throw new TimeoutException("UndertaleModLib worker timed out.");
        }

        string stdout = stdoutTask.GetAwaiter().GetResult();
        string stderr = stderrTask.GetAwaiter().GetResult();
        if (process.ExitCode != 0)
        {
            throw new InvalidDataException($"UndertaleModLib worker failed: {stderr}");
        }

        WorkerResult result = JsonSerializer.Deserialize<WorkerResult>(stdout, JsonOptions)
            ?? throw new InvalidDataException("UndertaleModLib worker returned no result.");
        ValidateResult(result, request, stagingDirectory);
        return result;
    }

    internal static List<GeneratedAsset> LoadAssets(WorkerResult result, string stagingDirectory)
    {
        var assets = new List<GeneratedAsset>();
        foreach (ChangedFontResource resource in result.Resources)
        {
            assets.Add(ReadAsset(resource.Metadata, stagingDirectory));
            assets.Add(ReadAsset(resource.Atlas, stagingDirectory));
        }
        foreach (ChangedTextureResource textureChange in result.TextureChanges)
        {
            assets.Add(ReadAsset(textureChange.Asset, stagingDirectory));
        }
        foreach (ChangedSpriteResource sprite in result.Sprites)
        {
            foreach (ChangedSpriteFrame frame in sprite.Frames)
            {
                assets.Add(ReadAsset(frame.Asset, stagingDirectory));
            }
        }
        foreach (ChangedAudioResource audio in result.Audio)
        {
            assets.Add(ReadAsset(audio.Asset, stagingDirectory));
        }

        return assets;
    }

    internal static WorkerResult DeserializeForTesting(string json) =>
        JsonSerializer.Deserialize<WorkerResult>(json, JsonOptions)
        ?? throw new InvalidDataException("UndertaleModLib worker returned no result.");

    private static void ValidateResult(WorkerResult result, WorkerRequest request, string stagingDirectory)
    {
        if (result.ProtocolVersion != ProtocolVersion || result.ParserVersion != ParserVersion ||
            result.BaseSha256 != request.ExpectedBaseSha256 || result.PatchedSha256 != request.ExpectedPatchedSha256)
        {
            throw new InvalidDataException("UndertaleModLib worker result did not match the request.");
        }

        var names = new HashSet<string>(StringComparer.Ordinal);
        var paths = new HashSet<string>(StringComparer.Ordinal);
        foreach (ChangedFontResource resource in result.Resources)
        {
            if (resource.Type != "font" || string.IsNullOrWhiteSpace(resource.Name) || !names.Add(resource.Name) ||
                resource.ChangeKind is not ("replace" or "add"))
            {
                throw new InvalidDataException("UndertaleModLib worker reported an invalid resource.");
            }

            ValidateArtifact(resource.Metadata, stagingDirectory, paths);
            ValidateArtifact(resource.Atlas, stagingDirectory, paths);
            if (resource.ChangeKind == "replace" &&
                (resource.BaseGraphSha256 is not string baseGraphSha256 || !IsSha256(baseGraphSha256)))
            {
                throw new InvalidDataException("UndertaleModLib worker reported an invalid base graph hash.");
            }
            if (resource.ChangeKind == "add" && resource.BaseGraphSha256 is not null)
            {
                throw new InvalidDataException("UndertaleModLib worker reported a base graph hash for an added resource.");
            }
        }

        foreach (WorkerCodeFingerprint code in result.BaseCodes.Concat(result.PatchedCodes))
        {
            if (string.IsNullOrWhiteSpace(code.Name) || code.InstructionCount < 0 || !IsSha256(code.BytecodeSha256))
            {
                throw new InvalidDataException("UndertaleModLib worker reported an invalid code fingerprint.");
            }
        }
        foreach (WorkerReport report in result.Reports)
        {
            if (report.Kind != "ManualReviewRequired" || string.IsNullOrWhiteSpace(report.Reason))
            {
                throw new InvalidDataException("UndertaleModLib worker reported an invalid manual-review report.");
            }
        }
        ValidateTextureChanges(result.TextureChanges, paths);
        ValidateSpriteChanges(result.Sprites, paths);
        ValidateAudioChanges(result.Audio, paths);
    }

    internal static void ValidateForTesting(WorkerResult result)
    {
        if (result.ProtocolVersion != ProtocolVersion || result.ParserVersion != ParserVersion)
        {
            throw new InvalidDataException("UndertaleModLib worker result did not match the request.");
        }

        var paths = new HashSet<string>(StringComparer.Ordinal);
        var names = new HashSet<string>(StringComparer.Ordinal);
        foreach (ChangedFontResource resource in result.Resources)
        {
            if (resource.Type != "font" || string.IsNullOrWhiteSpace(resource.Name) || !names.Add(resource.Name) ||
                resource.ChangeKind is not ("replace" or "add"))
            {
                throw new InvalidDataException("UndertaleModLib worker reported an invalid resource.");
            }

            ValidateArtifactShape(resource.Metadata, paths);
            ValidateArtifactShape(resource.Atlas, paths);
            if (resource.ChangeKind == "replace" &&
                (resource.BaseGraphSha256 is not string baseGraphSha256 || !IsSha256(baseGraphSha256)))
            {
                throw new InvalidDataException("UndertaleModLib worker reported an invalid base graph hash.");
            }
            if (resource.ChangeKind == "add" && resource.BaseGraphSha256 is not null)
            {
                throw new InvalidDataException("UndertaleModLib worker reported a base graph hash for an added resource.");
            }
        }

        ValidateTextureChanges(result.TextureChanges, paths);
        ValidateSpriteChanges(result.Sprites, paths);
        ValidateAudioChanges(result.Audio, paths);
    }

    internal static void ValidateTextureChanges(IEnumerable<ChangedTextureResource> textureChanges, ISet<string> paths)
    {
        foreach (ChangedTextureResource textureChange in textureChanges)
        {
            if (textureChange.ChangeKind != "replace" || textureChange.TextureIndex < 0 ||
                textureChange.BaseTextureIndex < 0 || string.IsNullOrWhiteSpace(textureChange.TextureName) ||
                !IsSha256(textureChange.BaseTextureSha256) || !IsSha256(textureChange.PatchedTextureSha256) ||
                textureChange.Reason is not ("TXTRChanged" or "TPAGChanged" or "TXTRAndTPAGChanged"))
            {
                throw new InvalidDataException("UndertaleModLib worker reported an invalid texture change.");
            }

            ValidateArtifactShape(textureChange.Asset, paths);

            var ownerKeys = new HashSet<string>(StringComparer.Ordinal);
            foreach (TextureOwner owner in textureChange.Owners)
            {
                string ownerKey = $"{owner.Type}:{owner.Name}:{owner.TexturePageItemIndex}";
                if (owner.Type is not ("font" or "sprite" or "background") || string.IsNullOrWhiteSpace(owner.Name) ||
                    owner.TexturePageItemIndex < 0 || !IsSha256(owner.TexturePageItemSha256) || !ownerKeys.Add(ownerKey))
                {
                    throw new InvalidDataException("UndertaleModLib worker reported an invalid texture owner correlation.");
                }
            }
        }
    }

    internal static void ValidateSpriteChanges(
        IEnumerable<ChangedSpriteResource> sprites,
        ISet<string> paths)
    {
        var names = new HashSet<string>(StringComparer.Ordinal);
        foreach (ChangedSpriteResource sprite in sprites)
        {
            if (sprite.Type != "sprite" || string.IsNullOrWhiteSpace(sprite.Name) || !names.Add(sprite.Name) ||
                sprite.ChangeKind != "replace" || sprite.Frames.Count == 0 || !IsSha256(sprite.PatchedGraphSha256) ||
                (sprite.BaseGraphSha256 is not null && !IsSha256(sprite.BaseGraphSha256)))
            {
                throw new InvalidDataException("UndertaleModLib worker reported an invalid sprite change.");
            }

            var frames = new HashSet<int>();
            foreach (ChangedSpriteFrame frame in sprite.Frames)
            {
                if (frame.Frame < 0 || !frames.Add(frame.Frame) || !IsSha256(frame.ImageSha256) ||
                    !IsSha256(frame.GeometrySha256) ||
                    (frame.BaseImageSha256 is not null && !IsSha256(frame.BaseImageSha256)) ||
                    (frame.BaseGeometrySha256 is not null && !IsSha256(frame.BaseGeometrySha256)))
                {
                    throw new InvalidDataException("UndertaleModLib worker reported an invalid sprite frame change.");
                }

                ValidateArtifactShape(frame.Asset, paths);
            }
        }
    }

    internal static void ValidateAudioChanges(
        IEnumerable<ChangedAudioResource> audioChanges,
        ISet<string> paths)
    {
        var names = new HashSet<string>(StringComparer.Ordinal);
        foreach (ChangedAudioResource audio in audioChanges)
        {
            if (audio.Type != "audio" || string.IsNullOrWhiteSpace(audio.Name) || !names.Add(audio.Name) ||
                audio.ChangeKind != "replace" || !IsSha256(audio.ContentSha256) ||
                (audio.BaseContentSha256 is not null && !IsSha256(audio.BaseContentSha256)))
            {
                throw new InvalidDataException("UndertaleModLib worker reported an invalid audio change.");
            }

            ValidateArtifactShape(audio.Asset, paths);
        }
    }

    private static GeneratedAsset ReadAsset(WorkerArtifact artifact, string stagingDirectory)
    {
        string path = GetSafeArtifactPath(stagingDirectory, artifact.RelativePath);
        byte[] content = File.ReadAllBytes(path);
        if (HashBytes(content) != artifact.Sha256)
        {
            throw new InvalidDataException($"Worker artifact hash mismatch: {artifact.RelativePath}");
        }

        return new GeneratedAsset(artifact.RelativePath, content, artifact.Sha256);
    }

    private static void ValidateArtifact(WorkerArtifact artifact, string stagingDirectory, ISet<string> paths)
    {
        ValidateArtifactShape(artifact, paths);

        string path = GetSafeArtifactPath(stagingDirectory, artifact.RelativePath);
        if (!File.Exists(path) || HashFile(path) != artifact.Sha256)
        {
            throw new InvalidDataException($"Worker artifact is missing or invalid: {artifact.RelativePath}");
        }
    }

    private static void ValidateArtifactShape(WorkerArtifact artifact, ISet<string> paths)
    {
        if (string.IsNullOrWhiteSpace(artifact.RelativePath) || !IsSha256(artifact.Sha256) || !paths.Add(artifact.RelativePath))
        {
            throw new InvalidDataException("UndertaleModLib worker reported an invalid artifact.");
        }
    }

    private static string GetSafeArtifactPath(string stagingDirectory, string relativePath)
    {
        if (string.IsNullOrWhiteSpace(relativePath) || Path.IsPathRooted(relativePath) ||
            relativePath.Split('/').Any(part => part is "" or "." or ".."))
        {
            throw new InvalidDataException("Worker artifact path is unsafe.");
        }

        string root = Path.GetFullPath(stagingDirectory) + Path.DirectorySeparatorChar;
        string path = Path.GetFullPath(Path.Combine(stagingDirectory, relativePath.Replace('/', Path.DirectorySeparatorChar)));
        if (!path.StartsWith(root, StringComparison.Ordinal))
        {
            throw new InvalidDataException("Worker artifact path escapes staging.");
        }

        return path;
    }

    private static string ResolveWorkerExecutable()
    {
        string? explicitPath = Environment.GetEnvironmentVariable("SOULMOD_UMT_WORKER_PATH");
        if (!string.IsNullOrWhiteSpace(explicitPath) && File.Exists(explicitPath))
        {
            return Path.GetFullPath(explicitPath);
        }

        for (DirectoryInfo? directory = new(AppContext.BaseDirectory); directory is not null; directory = directory.Parent)
        {
            string candidate = Path.Combine(directory.FullName, "artifacts", "umtdiff", "win-x64", "SoulMod.UmtWorker.exe");
            if (File.Exists(candidate))
            {
                return candidate;
            }
        }

        throw new FileNotFoundException("Published UndertaleModLib worker was not found.");
    }

    private static bool IsSha256(string value) => value.Length == 64 && value.All(character => char.IsAsciiHexDigit(character));
    private static string HashFile(string path) { using FileStream stream = File.OpenRead(path); return Convert.ToHexString(SHA256.HashData(stream)).ToLowerInvariant(); }
    private static string HashBytes(byte[] bytes) => Convert.ToHexString(SHA256.HashData(bytes)).ToLowerInvariant();
}

internal sealed class WorkerRequest
{
    public int ProtocolVersion { get; set; }
    public string ParserVersion { get; set; } = string.Empty;
    public string BasePath { get; set; } = string.Empty;
    public string PatchedPath { get; set; } = string.Empty;
    public string ExpectedBaseSha256 { get; set; } = string.Empty;
    public string ExpectedPatchedSha256 { get; set; } = string.Empty;
    public string OutputStagingDirectory { get; set; } = string.Empty;
}

internal sealed class WorkerResult
{
    public int ProtocolVersion { get; set; }
    public string ParserVersion { get; set; } = string.Empty;
    public string BaseSha256 { get; set; } = string.Empty;
    public string PatchedSha256 { get; set; } = string.Empty;
    public List<ChangedFontResource> Resources { get; set; } = [];
    public List<WorkerCodeFingerprint> BaseCodes { get; set; } = [];
    public List<WorkerCodeFingerprint> PatchedCodes { get; set; } = [];
    public List<WorkerReport> Reports { get; set; } = [];
    public List<ChangedTextureResource> TextureChanges { get; set; } = [];
    public List<ChangedSpriteResource> Sprites { get; set; } = [];
    public List<ChangedAudioResource> Audio { get; set; } = [];
}

internal sealed class WorkerCodeFingerprint
{
    public string Name { get; set; } = string.Empty;
    public string BytecodeSha256 { get; set; } = string.Empty;
    public int InstructionCount { get; set; }
}

internal sealed class WorkerReport
{
    public string Kind { get; set; } = string.Empty;
    public string Reason { get; set; } = string.Empty;
    public string? Name { get; set; }
}

internal sealed class ChangedTextureResource
{
    public string TextureName { get; set; } = string.Empty;
    public int TextureIndex { get; set; }
    public int BaseTextureIndex { get; set; }
    public string ChangeKind { get; set; } = string.Empty;
    public string BaseTextureSha256 { get; set; } = string.Empty;
    public string PatchedTextureSha256 { get; set; } = string.Empty;
    public string Reason { get; set; } = string.Empty;
    public List<TextureOwner> Owners { get; set; } = [];
    public WorkerArtifact Asset { get; set; } = new();
}

internal sealed class ChangedSpriteResource
{
    public string Type { get; set; } = string.Empty;
    public string Name { get; set; } = string.Empty;
    public string ChangeKind { get; set; } = string.Empty;
    public string? BaseGraphSha256 { get; set; }
    public string PatchedGraphSha256 { get; set; } = string.Empty;
    public List<ChangedSpriteFrame> Frames { get; set; } = [];
}

internal sealed class ChangedSpriteFrame
{
    public int Frame { get; set; }
    public string? BaseImageSha256 { get; set; }
    public string? BaseGeometrySha256 { get; set; }
    public string ImageSha256 { get; set; } = string.Empty;
    public string GeometrySha256 { get; set; } = string.Empty;
    public WorkerArtifact Asset { get; set; } = new();
}

internal sealed class ChangedAudioResource
{
    public string Type { get; set; } = string.Empty;
    public string Name { get; set; } = string.Empty;
    public string ChangeKind { get; set; } = string.Empty;
    public string? BaseContentSha256 { get; set; }
    public string ContentSha256 { get; set; } = string.Empty;
    public string? Format { get; set; }
    public WorkerArtifact Asset { get; set; } = new();
}

internal sealed class TextureOwner
{
    public string Type { get; set; } = string.Empty;
    public string Name { get; set; } = string.Empty;
    public int TexturePageItemIndex { get; set; }
    public string TexturePageItemSha256 { get; set; } = string.Empty;
}

internal sealed class ChangedFontResource
{
    public string Type { get; set; } = string.Empty;
    public string Name { get; set; } = string.Empty;
    public string ChangeKind { get; set; } = string.Empty;
    public string? BaseGraphSha256 { get; set; }
    public float FontSize { get; set; }
    public bool Bold { get; set; }
    public bool Italic { get; set; }
    public int RangeFirst { get; set; }
    public long RangeLast { get; set; }
    public WorkerArtifact Metadata { get; set; } = new();
    public WorkerArtifact Atlas { get; set; } = new();
}

internal sealed class WorkerArtifact
{
    public string RelativePath { get; set; } = string.Empty;
    public string Sha256 { get; set; } = string.Empty;
}
