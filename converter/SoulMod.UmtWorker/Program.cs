using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;
using UndertaleModLib;
using UndertaleModLib.Models;
using UndertaleModLib.Util;

namespace SoulMod.UmtWorker;

public static class Program
{
    private const int ProtocolVersion = 5;
    private const string ParserVersion = "undertalemodlib-0.8.4.1";
    private static readonly JsonSerializerOptions JsonOptions = new()
    {
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
        WriteIndented = true
    };

    public static int Main(string[] args)
    {
        try
        {
            if (args.Length != 2 || args[0] != "--request")
            {
                throw new ArgumentException("Usage: SoulMod.UmtWorker --request <absolute-request-path>");
            }

            WorkerRequest request = ReadRequest(args[1]);
            WorkerResult result = Compare(request);
            Console.Out.Write(JsonSerializer.Serialize(result, JsonOptions));
            return 0;
        }
        catch (Exception exception)
        {
            Console.Error.WriteLine(exception.Message);
            return 1;
        }
    }

    private static WorkerRequest ReadRequest(string requestPath)
    {
        if (!Path.IsPathFullyQualified(requestPath) || !File.Exists(requestPath))
        {
            throw new InvalidDataException("Request path must be an existing absolute file path.");
        }

        WorkerRequest request = JsonSerializer.Deserialize<WorkerRequest>(File.ReadAllBytes(requestPath), JsonOptions)
            ?? throw new InvalidDataException("Worker request was empty.");
        if (request.ProtocolVersion != ProtocolVersion || request.ParserVersion != ParserVersion)
        {
            throw new InvalidDataException("Unsupported worker protocol or parser version.");
        }

        ValidateAbsoluteFile(request.BasePath, "base");
        ValidateAbsoluteFile(request.PatchedPath, "patched");
        if (!Path.IsPathFullyQualified(request.OutputStagingDirectory))
        {
            throw new InvalidDataException("Output staging directory must be absolute.");
        }

        return request;
    }

    private static WorkerResult Compare(WorkerRequest request)
    {
        string baseHash = HashFile(request.BasePath);
        string patchedHash = HashFile(request.PatchedPath);
        if (baseHash != request.ExpectedBaseSha256 || patchedHash != request.ExpectedPatchedSha256)
        {
            throw new InvalidDataException("Input SHA-256 did not match the request.");
        }

        Directory.CreateDirectory(request.OutputStagingDirectory);
        using UndertaleData baseData = ReadData(request.BasePath);
        using UndertaleData patchedData = ReadData(request.PatchedPath);
        var reports = new List<WorkerReport>();
        if (baseData.UnsupportedBytecodeVersion || patchedData.UnsupportedBytecodeVersion)
        {
            reports.Add(new WorkerReport { Reason = "UnsupportedBytecodeVersion" });
        }
        bool codesAvailable = reports.Count == 0;
        Dictionary<string, UndertaleFont> baseFonts = GetNamedFonts(baseData, "base", reports);
        Dictionary<string, UndertaleFont> patchedFonts = GetNamedFonts(patchedData, "patched", reports);
        List<ChangedTextureResource> textureChanges = TextureCorrelation.Compare(
            baseData, patchedData, reports,
            (relativePath, content) => WriteArtifact(request.OutputStagingDirectory, relativePath, content));
        List<CodeFingerprint> baseCodes = codesAvailable ? SnapshotCodes(baseData, "base", reports) : [];
        List<CodeFingerprint> patchedCodes = codesAvailable ? SnapshotCodes(patchedData, "patched", reports) : [];
        List<ChangedSpriteResource> sprites = SnapshotSprites(baseData, patchedData, request.OutputStagingDirectory, reports);
        List<ChangedAudioResource> audio = SnapshotAudio(baseData, patchedData, request.OutputStagingDirectory, reports);
        string[] removedNames = baseFonts.Keys.Except(patchedFonts.Keys, StringComparer.Ordinal).OrderBy(name => name, StringComparer.Ordinal).ToArray();
        foreach (string name in removedNames)
        {
            reports.Add(new WorkerReport { Reason = "RenamedOrRemovedFont", Name = name });
        }

        var resources = new List<ChangedFontResource>();
        var artifactNames = new HashSet<string>(StringComparer.Ordinal);
        foreach (string name in patchedFonts.Keys.OrderBy(value => value, StringComparer.Ordinal))
        {
            FontSnapshot patchedSnapshot = Snapshot(name, patchedFonts[name]);
            string? baseDigest = null;
            string changeKind = "add";
            if (baseFonts.TryGetValue(name, out UndertaleFont? baseFont))
            {
                changeKind = "replace";
                baseDigest = HashJson(Snapshot(name, baseFont));
                if (baseDigest == HashJson(patchedSnapshot))
                {
                    continue;
                }
            }

            string safeName = SanitizePathSegment(name);
            if (!artifactNames.Add(safeName))
            {
                throw new InvalidDataException("Distinct font names produced the same artifact path.");
            }
            WorkerArtifact metadata = WriteArtifact(request.OutputStagingDirectory, $"assets/fonts/{safeName}.json",
                JsonSerializer.SerializeToUtf8Bytes(patchedSnapshot, JsonOptions));
            WorkerArtifact atlas = WriteArtifact(request.OutputStagingDirectory, $"assets/fonts/{safeName}.atlas.png",
                GetAtlasBytes(patchedFonts[name]));
            resources.Add(new ChangedFontResource
            {
                Name = name,
                ChangeKind = changeKind,
                BaseGraphSha256 = baseDigest,
                FontSize = patchedFonts[name].EmSize,
                Bold = patchedFonts[name].Bold,
                Italic = patchedFonts[name].Italic,
                RangeFirst = patchedFonts[name].RangeStart,
                RangeLast = patchedFonts[name].RangeEnd,
                Metadata = metadata,
                Atlas = atlas
            });
        }

        return new WorkerResult
        {
            ProtocolVersion = ProtocolVersion,
            ParserVersion = ParserVersion,
            BaseSha256 = baseHash,
            PatchedSha256 = patchedHash,
            Resources = resources,
            BaseCodes = baseCodes,
            PatchedCodes = patchedCodes,
            Reports = reports,
            TextureChanges = textureChanges,
            Sprites = sprites,
            Audio = audio
        };
    }

    private static UndertaleData ReadData(string path)
    {
        using FileStream stream = File.OpenRead(path);
        return UndertaleIO.Read(stream);
    }

    private static Dictionary<string, UndertaleFont> GetNamedFonts(UndertaleData data, string inputName, List<WorkerReport> reports)
    {
        var fonts = new Dictionary<string, UndertaleFont>(StringComparer.Ordinal);
        foreach (UndertaleFont font in data.Fonts)
        {
            string? name = font.Name?.Content;
            if (string.IsNullOrWhiteSpace(name))
            {
                reports.Add(new WorkerReport { Reason = $"MissingFontName:{inputName}" });
                continue;
            }
            if (!fonts.TryAdd(name, font))
            {
                reports.Add(new WorkerReport { Reason = "AmbiguousFontName", Name = name });
                fonts.Remove(name);
            }
        }

        return fonts;
    }

    private static List<ChangedSpriteResource> SnapshotSprites(
        UndertaleData baseData,
        UndertaleData patchedData,
        string stagingDirectory,
        List<WorkerReport> reports)
    {
        var patchedFramePngs = new Dictionary<(string Name, int Frame), byte[]>();
        List<AssetCorrelation.SpriteSnapshot> baseSnapshots =
            SnapshotSpriteSide(baseData, null, out List<string?> baseMalformed);
        List<AssetCorrelation.SpriteSnapshot> patchedSnapshots =
            SnapshotSpriteSide(patchedData, patchedFramePngs, out List<string?> patchedMalformed);
        AssetCorrelation.SpriteDiffResult diff = AssetCorrelation.DiffSprites(
            baseSnapshots, patchedSnapshots, baseMalformed, patchedMalformed);
        reports.AddRange(diff.Reports);

        var changes = new List<ChangedSpriteResource>();
        var artifactNames = new HashSet<string>(StringComparer.Ordinal);
        foreach (AssetCorrelation.SpriteChange change in diff.Changes)
        {
            var frames = new List<ChangedSpriteFrame>();
            foreach (AssetCorrelation.ChangedFrameSnapshot frame in change.ChangedFrames.OrderBy(value => value.Frame))
            {
                if (!patchedFramePngs.TryGetValue((change.Name, frame.Frame), out byte[]? png))
                {
                    reports.Add(new WorkerReport { Reason = "MalformedSpriteFrame", Name = $"{change.Name}[{frame.Frame}]" });
                    continue;
                }

                string safeName = SanitizePathSegment(change.Name);
                string relativePath = $"assets/sprites/{safeName}_frame{frame.Frame}.png";
                if (!artifactNames.Add(relativePath))
                {
                    throw new InvalidDataException("Distinct sprite names produced the same artifact path.");
                }

                frames.Add(new ChangedSpriteFrame
                {
                    Frame = frame.Frame,
                    BaseImageSha256 = frame.BaseImageSha256,
                    BaseGeometrySha256 = frame.BaseGeometrySha256,
                    ImageSha256 = frame.ImageSha256,
                    GeometrySha256 = frame.GeometrySha256,
                    Asset = WriteArtifact(stagingDirectory, relativePath, png)
                });
            }

            if (frames.Count == 0)
            {
                continue;
            }

            changes.Add(new ChangedSpriteResource
            {
                Name = change.Name,
                ChangeKind = "replace",
                BaseGraphSha256 = change.BaseGraphSha256,
                PatchedGraphSha256 = change.PatchedGraphSha256,
                Frames = frames
            });
        }

        return changes;
    }

    private static List<AssetCorrelation.SpriteSnapshot> SnapshotSpriteSide(
        UndertaleData data,
        Dictionary<(string Name, int Frame), byte[]>? pngCache,
        out List<string?> malformedNames)
    {
        malformedNames = [];
        var snapshots = new List<AssetCorrelation.SpriteSnapshot>();
        using var textureWorker = new TextureWorker();
        foreach (UndertaleSprite sprite in data.Sprites)
        {
            string? name = sprite.Name?.Content;
            var frames = new List<AssetCorrelation.SpriteFrameSnapshot>();
            bool malformed = string.IsNullOrWhiteSpace(name);
            int frameIndex = 0;
            foreach (UndertaleSprite.TextureEntry textureEntry in sprite.Textures)
            {
                try
                {
                    UndertaleTexturePageItem texturePageItem = textureEntry.Texture
                        ?? throw new InvalidDataException($"Sprite '{name}' frame {frameIndex} has no texture page item.");
                    if (texturePageItem.TexturePage is null)
                    {
                        throw new InvalidDataException($"Sprite '{name}' frame {frameIndex} is disconnected from its texture page.");
                    }

                    string geometrySha256 = TextureCorrelation.HashTexturePageItem(texturePageItem);
                    byte[] png = TextureCorrelation.ExportFramePng(textureWorker, texturePageItem);
                    frames.Add(new AssetCorrelation.SpriteFrameSnapshot(frameIndex, geometrySha256, HashBytes(png)));
                    pngCache?.TryAdd((name!, frameIndex), png);
                }
                catch (InvalidDataException)
                {
                    malformed = true;
                }

                frameIndex++;
            }

            if (malformed)
            {
                malformedNames.Add(name);
                continue;
            }

            snapshots.Add(new AssetCorrelation.SpriteSnapshot(name!, frames));
        }

        return snapshots.OrderBy(snapshot => snapshot.Name, StringComparer.Ordinal).ToList();
    }

    private static List<ChangedAudioResource> SnapshotAudio(
        UndertaleData baseData,
        UndertaleData patchedData,
        string stagingDirectory,
        List<WorkerReport> reports)
    {
        var patchedAudioBytes = new Dictionary<string, byte[]>(StringComparer.Ordinal);
        List<AssetCorrelation.AudioSnapshot> baseSnapshots =
            SnapshotAudioSide(baseData, null, out List<string?> baseMalformed);
        List<AssetCorrelation.AudioSnapshot> patchedSnapshots =
            SnapshotAudioSide(patchedData, patchedAudioBytes, out List<string?> patchedMalformed);
        AssetCorrelation.AudioDiffResult diff = AssetCorrelation.DiffAudio(
            baseSnapshots, patchedSnapshots, baseMalformed, patchedMalformed);
        reports.AddRange(diff.Reports);

        var changes = new List<ChangedAudioResource>();
        var artifactNames = new HashSet<string>(StringComparer.Ordinal);
        foreach (AssetCorrelation.AudioChange change in diff.Changes)
        {
            if (!patchedAudioBytes.TryGetValue(change.Name, out byte[]? content))
            {
                reports.Add(new WorkerReport { Reason = "MalformedAudioContent", Name = change.Name });
                continue;
            }

            string safeName = SanitizePathSegment(change.Name);
            string relativePath = $"assets/audio/{safeName}.bin";
            if (!artifactNames.Add(relativePath))
            {
                throw new InvalidDataException("Distinct audio names produced the same artifact path.");
            }

            changes.Add(new ChangedAudioResource
            {
                Name = change.Name,
                ChangeKind = "replace",
                BaseContentSha256 = change.BaseContentSha256,
                ContentSha256 = change.ContentSha256,
                Format = change.Format,
                Asset = WriteArtifact(stagingDirectory, relativePath, content)
            });
        }

        return changes;
    }

    private static List<AssetCorrelation.AudioSnapshot> SnapshotAudioSide(
        UndertaleData data,
        Dictionary<string, byte[]>? byteCache,
        out List<string?> malformedNames)
    {
        malformedNames = [];
        var snapshots = new List<AssetCorrelation.AudioSnapshot>();
        foreach (UndertaleSound sound in data.Sounds)
        {
            string? name = sound.Name?.Content;
            byte[]? content = sound.AudioFile?.Data;
            if (string.IsNullOrWhiteSpace(name) || content is null || content.Length == 0)
            {
                malformedNames.Add(name);
                continue;
            }

            snapshots.Add(new AssetCorrelation.AudioSnapshot(name, HashBytes(content), sound.Type?.Content));
            byteCache?.TryAdd(name, content);
        }

        return snapshots.OrderBy(snapshot => snapshot.Name, StringComparer.Ordinal).ToList();
    }

    private static List<CodeFingerprint> SnapshotCodes(
        UndertaleData data,
        string inputName,
        List<WorkerReport> reports)
    {
        var snapshots = new List<CodeFingerprint>();
        foreach (UndertaleCode code in data.Code)
        {
            string? name = code.Name?.Content;
            if (string.IsNullOrWhiteSpace(name))
            {
                reports.Add(new WorkerReport { Reason = $"MissingCodeName:{inputName}" });
                continue;
            }

            string bytecode = string.Join('\n', code.Instructions.Select(instruction => instruction.ToString()));
            snapshots.Add(new CodeFingerprint
            {
                Name = name,
                BytecodeSha256 = HashBytes(Encoding.UTF8.GetBytes(bytecode)),
                InstructionCount = code.Instructions.Count
            });
        }

        return snapshots.OrderBy(snapshot => snapshot.Name, StringComparer.Ordinal)
            .ThenBy(snapshot => snapshot.BytecodeSha256, StringComparer.Ordinal).ToList();
    }

    private static FontSnapshot Snapshot(string name, UndertaleFont font)
    {
        UndertaleTexturePageItem texture = font.Texture
            ?? throw new InvalidDataException($"Font '{name}' has no texture page item.");
        byte[] atlas = GetAtlasBytes(font);
        return new FontSnapshot(name, font.DisplayName?.Content, font.EmSize, font.EmSizeIsFloat, font.Bold,
            font.Italic, font.RangeStart, font.Charset, font.AntiAliasing, font.RangeEnd, font.ScaleX, font.ScaleY,
            new TexturePageSnapshot(texture.SourceX, texture.SourceY, texture.SourceWidth, texture.SourceHeight,
                texture.TargetX, texture.TargetY, texture.TargetWidth, texture.TargetHeight,
                texture.BoundingWidth, texture.BoundingHeight),
            font.Glyphs.Select(glyph => new GlyphSnapshot(glyph.Character, glyph.SourceX, glyph.SourceY,
                glyph.SourceWidth, glyph.SourceHeight, glyph.Shift, glyph.Offset,
                glyph.Kerning.Select(kerning => new KerningSnapshot(kerning.Character, kerning.ShiftModifier)).ToList())).ToList(),
            HashBytes(atlas));
    }

    private static byte[] GetAtlasBytes(UndertaleFont font) =>
        font.Texture?.TexturePage?.TextureData?.Image is null
            ? throw new InvalidDataException($"Font '{font.Name?.Content}' has no connected embedded texture.")
            : ExportAtlas(font.Texture);

    private static byte[] ExportAtlas(UndertaleTexturePageItem texture)
    {
        string path = Path.Combine(Path.GetTempPath(), $"SoulMod_UmtWorker_{Path.GetRandomFileName()}.png");
        var textureWorker = new TextureWorker();
        try
        {
            textureWorker.ExportAsPNG(texture, path);
            return File.ReadAllBytes(path);
        }
        finally
        {
            if (File.Exists(path))
            {
                File.Delete(path);
            }
        }
    }

    private static WorkerArtifact WriteArtifact(string stagingDirectory, string relativePath, byte[] content)
    {
        string destination = GetSafeOutputPath(stagingDirectory, relativePath);
        Directory.CreateDirectory(Path.GetDirectoryName(destination)!);
        File.WriteAllBytes(destination, content);
        return new WorkerArtifact { RelativePath = relativePath, Sha256 = HashFile(destination) };
    }

    private static string GetSafeOutputPath(string stagingDirectory, string relativePath)
    {
        if (Path.IsPathRooted(relativePath) || relativePath.Split('/').Any(part => part is "" or "." or ".."))
        {
            throw new InvalidDataException("Artifact path is unsafe.");
        }

        string root = Path.GetFullPath(stagingDirectory) + Path.DirectorySeparatorChar;
        string destination = Path.GetFullPath(Path.Combine(stagingDirectory, relativePath.Replace('/', Path.DirectorySeparatorChar)));
        if (!destination.StartsWith(root, StringComparison.Ordinal))
        {
            throw new InvalidDataException("Artifact path escapes the staging directory.");
        }

        return destination;
    }

    private static string SanitizePathSegment(string name) => Regex.Replace(name, "[^A-Za-z0-9._-]", "_");
    private static void ValidateAbsoluteFile(string path, string kind)
    {
        if (!Path.IsPathFullyQualified(path) || !File.Exists(path))
        {
            throw new FileNotFoundException($"{kind} input must be an existing absolute file path.", path);
        }
    }

    private static string HashJson<T>(T value) => HashBytes(JsonSerializer.SerializeToUtf8Bytes(value, JsonOptions));
    private static string HashFile(string path) { using FileStream stream = File.OpenRead(path); return HashStream(stream); }
    private static string HashStream(Stream stream) => Convert.ToHexString(SHA256.HashData(stream)).ToLowerInvariant();
    private static string HashBytes(byte[] bytes) => Convert.ToHexString(SHA256.HashData(bytes)).ToLowerInvariant();
}

public sealed record FontSnapshot(string Name, string? DisplayName, float EmSize, bool EmSizeIsFloat, bool Bold,
    bool Italic, ushort RangeStart, byte Charset, byte AntiAliasing, uint RangeEnd, float ScaleX, float ScaleY,
    TexturePageSnapshot Texture, List<GlyphSnapshot> Glyphs, string AtlasSha256);
public sealed record TexturePageSnapshot(ushort SourceX, ushort SourceY, ushort SourceWidth, ushort SourceHeight,
    ushort TargetX, ushort TargetY, ushort TargetWidth, ushort TargetHeight, ushort BoundingWidth, ushort BoundingHeight);
public sealed record GlyphSnapshot(ushort Character, ushort SourceX, ushort SourceY, ushort SourceWidth, ushort SourceHeight,
    short Shift, short Offset, List<KerningSnapshot> Kerning);
public sealed record KerningSnapshot(short Character, short ShiftModifier);
