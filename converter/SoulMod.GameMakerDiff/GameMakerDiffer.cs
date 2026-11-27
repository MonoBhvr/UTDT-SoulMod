using System.Security.Cryptography;
using SoulMod.Package;

namespace SoulMod.GameMakerDiff;

public class GameMakerDiffOptions
{
    public string ModId { get; set; } = "generated.mod";
    public string ModName { get; set; } = "Generated Mod";
    public string ModVersion { get; set; } = "0.1.0";
    public int Priority { get; set; } = 100;
}

public static class GameMakerDiffer
{
    public static GameMakerDiffResult CompareDataFiles(
        string baseDataWinPath,
        string patchedDataWinPath,
        GameMakerDiffOptions options)
    {
        string basePath = Path.GetFullPath(baseDataWinPath);
        string patchedPath = Path.GetFullPath(patchedDataWinPath);
        var manifest = new Manifest
        {
            FormatVersion = 1,
            Id = options.ModId,
            Name = options.ModName,
            Version = options.ModVersion,
            TargetFile = Path.GetFileName(basePath),
            Targets = [new CompatibilityTarget
            {
                Id = "generated.target",
                TargetFile = Path.GetFileName(basePath),
                TargetDataSha256 = ComputeSha256File(basePath)
            }],
            ConflictPolicy = "stop"
        };
        if (ComputeSha256File(basePath) == ComputeSha256File(patchedPath))
        {
            return new GameMakerDiffResult(manifest, [], []);
        }

        string stagingDirectory = Path.Combine(Path.GetTempPath(), $"SoulMod_UmtDiff_{Path.GetRandomFileName()}");
        try
        {
            Directory.CreateDirectory(stagingDirectory);
            WorkerResult workerResult = UmtWorkerClient.Run(basePath, patchedPath, stagingDirectory);
            List<GeneratedAsset> assets = UmtWorkerClient.LoadAssets(workerResult, stagingDirectory);
            return ConvertWorkerResult(workerResult, manifest, assets, options.ModId, options.Priority);
        }
        finally
        {
            if (Directory.Exists(stagingDirectory))
            {
                Directory.Delete(stagingDirectory, true);
            }
        }
    }

    public static string ComputeSha256File(string filePath)
    {
        using FileStream stream = File.OpenRead(filePath);
        return ComputeSha256(stream);
    }

    public static string ComputeSha256(Stream stream) => Convert.ToHexString(SHA256.HashData(stream)).ToLowerInvariant();

    public static GameMakerDiffResult ConvertWorkerResultForTesting(string workerResultJson, string modId, int priority)
    {
        WorkerResult workerResult = UmtWorkerClient.DeserializeForTesting(workerResultJson);
        UmtWorkerClient.ValidateForTesting(workerResult);
        return ConvertWorkerResult(workerResult, new Manifest { Id = modId }, [], modId, priority);
    }

    private static GameMakerDiffResult ConvertWorkerResult(
        WorkerResult workerResult,
        Manifest manifest,
        List<GeneratedAsset> assets,
        string modId,
        int priority)
    {
        var operations = new List<Operation>();
        var reports = workerResult.Reports.Select(report => new CodeDiffReport(
            CodeDiffReportKind.ManualReviewRequired, report.Reason, report.Name)).ToList();
        foreach (ChangedFontResource resource in workerResult.Resources.OrderBy(value => value.Name, StringComparer.Ordinal))
        {
            Operation? operation = CreateFontOperation(resource, modId, priority, reports);
            if (operation is not null)
            {
                operations.Add(operation);
            }
        }
        foreach (ChangedSpriteResource sprite in workerResult.Sprites.OrderBy(value => value.Name, StringComparer.Ordinal))
        {
            operations.AddRange(CreateSpriteOperations(sprite, modId, priority));
        }
        foreach (ChangedTextureResource textureChange in workerResult.TextureChanges.OrderBy(value => value.TextureName, StringComparer.Ordinal))
        {
            operations.Add(CreateTextureOperation(textureChange, modId, priority));
        }
        foreach (ChangedAudioResource audio in workerResult.Audio.OrderBy(value => value.Name, StringComparer.Ordinal))
        {
            operations.Add(CreateAudioOperation(audio, modId, priority));
        }

        operations = operations.OrderBy(operation => operation.Target.Type, StringComparer.Ordinal)
            .ThenBy(operation => operation.Target.Name, StringComparer.Ordinal)
            .ThenBy(operation => operation.Id, StringComparer.Ordinal).ToList();

        if (!workerResult.Reports.Any(report => report.Reason == "UnsupportedBytecodeVersion"))
        {
            CodeSemanticDiffResult codeDiff = CodeSemanticDiffer.Compare(
                workerResult.BaseCodes.Select(ToCodeFingerprint),
                workerResult.PatchedCodes.Select(ToCodeFingerprint));
            reports.AddRange(codeDiff.Reports);
            reports.AddRange(codeDiff.Candidates.Select(candidate => new CodeDiffReport(
                CodeDiffReportKind.ManualReviewRequired,
                "RuntimeCodeReplaceUnsupported",
                candidate.Base.Name)));
        }

        var result = new GameMakerDiffResult(manifest, operations, assets, reports);
        result.TextureReports.AddRange(ToTextureReports(workerResult.TextureChanges));
        return result;
    }

    private static Operation? CreateFontOperation(
        ChangedFontResource resource,
        string modId,
        int priority,
        List<CodeDiffReport> reports)
    {
        int size = (int)Math.Round(resource.FontSize, MidpointRounding.AwayFromZero);
        if (size < 1 || resource.RangeLast > int.MaxValue || resource.RangeLast < resource.RangeFirst)
        {
            reports.Add(new CodeDiffReport(
                CodeDiffReportKind.ManualReviewRequired, "MalformedFontDescriptor", resource.Name));
            return null;
        }

        bool isReplace = resource.ChangeKind == "replace";
        if (!isReplace && resource.ChangeKind != "add")
        {
            throw new InvalidDataException($"Unsupported resource change kind '{resource.ChangeKind}'.");
        }

        var reads = new List<string> { $"asset:{resource.Metadata.RelativePath}", $"asset:{resource.Atlas.RelativePath}" };
        if (isReplace)
        {
            reads.Insert(0, $"font:{resource.Name}");
        }

        return new Operation
        {
            Id = $"op_font_{SanitizeOperationId(resource.Name)}",
            ModId = modId,
            Kind = OperationKind.FontRegister,
            Target = new OperationTarget { Type = resource.Type, Name = resource.Name },
            AssetPath = resource.Metadata.RelativePath,
            AssetSha256 = resource.Metadata.Sha256,
            Precondition = isReplace
                ? new OperationPrecondition { Sha256 = resource.BaseGraphSha256! }
                : null,
            Selector = new Dictionary<string, object>
            {
                ["size"] = size,
                ["bold"] = resource.Bold,
                ["italic"] = resource.Italic,
                ["first"] = resource.RangeFirst,
                ["last"] = (int)resource.RangeLast
            },
            Priority = priority,
            Reads = reads,
            Writes = [$"font:{resource.Name}"]
        };
    }

    private static List<Operation> CreateSpriteOperations(ChangedSpriteResource sprite, string modId, int priority)
    {
        if (sprite.ChangeKind != "replace")
        {
            throw new InvalidDataException($"Unsupported sprite change kind '{sprite.ChangeKind}'.");
        }

        List<ChangedSpriteFrame> frames = sprite.Frames.OrderBy(frame => frame.Frame).ToList();
        if (frames.Count == 1 && frames[0].Frame == 0)
        {
            ChangedSpriteFrame frame = frames[0];
            return [new Operation
            {
                Id = $"op_sprite_{SanitizeOperationId(sprite.Name)}",
                ModId = modId,
                Kind = OperationKind.SpriteReplace,
                Target = new OperationTarget { Type = "sprite", Name = sprite.Name },
                AssetPath = frame.Asset.RelativePath,
                AssetSha256 = frame.Asset.Sha256,
                Precondition = sprite.BaseGraphSha256 is not null
                    ? new OperationPrecondition { Sha256 = sprite.BaseGraphSha256 }
                    : null,
                Priority = priority,
                Reads = [$"sprite:{sprite.Name}", $"asset:{frame.Asset.RelativePath}"],
                Writes = [$"sprite:{sprite.Name}"]
            }];
        }

        return frames.Select(frame => new Operation
        {
            Id = $"op_sprite_{SanitizeOperationId(sprite.Name)}_frame{frame.Frame}",
            ModId = modId,
            Kind = OperationKind.SpriteFrameReplace,
            Target = new OperationTarget { Type = "sprite", Name = sprite.Name },
            AssetPath = frame.Asset.RelativePath,
            AssetSha256 = frame.Asset.Sha256,
            Precondition = frame.BaseImageSha256 is not null
                ? new OperationPrecondition { Sha256 = frame.BaseImageSha256 }
                : null,
            Selector = new Dictionary<string, object> { ["frame"] = frame.Frame },
            Priority = priority,
            Reads = [$"sprite:{sprite.Name}", $"asset:{frame.Asset.RelativePath}"],
            Writes = [$"sprite:{sprite.Name}"]
        }).ToList();
    }

    private static Operation CreateTextureOperation(ChangedTextureResource textureChange, string modId, int priority) => new()
    {
        Id = $"op_texture_{SanitizeOperationId(textureChange.TextureName)}",
        ModId = modId,
        Kind = OperationKind.TextureReplace,
        Target = new OperationTarget { Type = "texture", Name = textureChange.TextureName },
        AssetPath = textureChange.Asset.RelativePath,
        AssetSha256 = textureChange.Asset.Sha256,
        Precondition = new OperationPrecondition { Sha256 = textureChange.BaseTextureSha256 },
        Priority = priority,
        Reads = [$"texture:{textureChange.TextureName}", $"asset:{textureChange.Asset.RelativePath}"],
        Writes = [$"texture:{textureChange.TextureName}"]
    };

    private static Operation CreateAudioOperation(ChangedAudioResource audio, string modId, int priority)
    {
        if (audio.ChangeKind != "replace")
        {
            throw new InvalidDataException($"Unsupported audio change kind '{audio.ChangeKind}'.");
        }

        return new Operation
        {
            Id = $"op_audio_{SanitizeOperationId(audio.Name)}",
            ModId = modId,
            Kind = OperationKind.AudioReplace,
            Target = new OperationTarget { Type = "audio", Name = audio.Name },
            AssetPath = audio.Asset.RelativePath,
            AssetSha256 = audio.Asset.Sha256,
            Precondition = audio.BaseContentSha256 is not null
                ? new OperationPrecondition { Sha256 = audio.BaseContentSha256 }
                : null,
            Priority = priority,
            Reads = [$"audio:{audio.Name}", $"asset:{audio.Asset.RelativePath}"],
            Writes = [$"audio:{audio.Name}"]
        };
    }

    private static string SanitizeOperationId(string name) => string.Concat(name.Select(character =>
        char.IsLetterOrDigit(character) || character is '_' or '-' ? character : '_'));

    private static CodeFingerprint ToCodeFingerprint(WorkerCodeFingerprint code) =>
        new(code.Name, code.BytecodeSha256, code.InstructionCount);

    private static List<TextureRuntimeSupportReport> ToTextureReports(IEnumerable<ChangedTextureResource> textureChanges) =>
        textureChanges.OrderBy(textureChange => textureChange.TextureIndex).Select(textureChange => new TextureRuntimeSupportReport(
            "requires-runtime-support",
            "texture.replace",
            "TXTR",
            "TPAG",
            textureChange.TextureIndex,
            textureChange.BaseTextureSha256,
            textureChange.PatchedTextureSha256,
            textureChange.Reason,
            textureChange.Owners.OrderBy(owner => owner.Type, StringComparer.Ordinal)
                .ThenBy(owner => owner.Name, StringComparer.Ordinal)
                .ThenBy(owner => owner.TexturePageItemIndex)
                .Select(owner => new TextureOwnerCorrelation(
                    owner.Type, owner.Name, owner.TexturePageItemIndex, owner.TexturePageItemSha256)).ToList())).ToList();
}

public sealed record GameMakerDiffResult(Manifest Manifest, List<Operation> Operations, List<GeneratedAsset> Assets,
    List<CodeDiffReport> Reports)
{
    public List<TextureRuntimeSupportReport> TextureReports { get; } = [];

    public GameMakerDiffResult(Manifest manifest, List<Operation> operations, List<GeneratedAsset> assets)
        : this(manifest, operations, assets, []) { }
}
public sealed record GeneratedAsset(string Path, byte[] Content, string Sha256);
public sealed record TextureRuntimeSupportReport(
    string Disposition,
    string RequiredOperation,
    string SourceChunk,
    string RelatedChunk,
    int TextureIndex,
    string BaseTextureSha256,
    string PatchedTextureSha256,
    string Reason,
    List<TextureOwnerCorrelation> Owners);
public sealed record TextureOwnerCorrelation(string Type, string Name, int TexturePageItemIndex, string TexturePageItemSha256);
