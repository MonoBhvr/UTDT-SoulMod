using System.Text.Json.Serialization;

namespace SoulMod.UmtWorker;

public sealed class WorkerRequest
{
    [JsonPropertyName("protocolVersion")]
    public int ProtocolVersion { get; set; }
    [JsonPropertyName("parserVersion")]
    public string ParserVersion { get; set; } = string.Empty;
    [JsonPropertyName("basePath")]
    public string BasePath { get; set; } = string.Empty;
    [JsonPropertyName("patchedPath")]
    public string PatchedPath { get; set; } = string.Empty;
    [JsonPropertyName("expectedBaseSha256")]
    public string ExpectedBaseSha256 { get; set; } = string.Empty;
    [JsonPropertyName("expectedPatchedSha256")]
    public string ExpectedPatchedSha256 { get; set; } = string.Empty;
    [JsonPropertyName("outputStagingDirectory")]
    public string OutputStagingDirectory { get; set; } = string.Empty;
}

public sealed class WorkerResult
{
    [JsonPropertyName("protocolVersion")]
    public int ProtocolVersion { get; set; }
    [JsonPropertyName("parserVersion")]
    public string ParserVersion { get; set; } = string.Empty;
    [JsonPropertyName("baseSha256")]
    public string BaseSha256 { get; set; } = string.Empty;
    [JsonPropertyName("patchedSha256")]
    public string PatchedSha256 { get; set; } = string.Empty;
    [JsonPropertyName("resources")]
    public List<ChangedFontResource> Resources { get; set; } = [];
    [JsonPropertyName("baseCodes")]
    public List<CodeFingerprint> BaseCodes { get; set; } = [];
    [JsonPropertyName("patchedCodes")]
    public List<CodeFingerprint> PatchedCodes { get; set; } = [];
    [JsonPropertyName("reports")]
    public List<WorkerReport> Reports { get; set; } = [];
    [JsonPropertyName("textureChanges")]
    public List<ChangedTextureResource> TextureChanges { get; set; } = [];
    [JsonPropertyName("sprites")]
    public List<ChangedSpriteResource> Sprites { get; set; } = [];
    [JsonPropertyName("audio")]
    public List<ChangedAudioResource> Audio { get; set; } = [];
}

public sealed class CodeFingerprint
{
    [JsonPropertyName("name")]
    public string Name { get; set; } = string.Empty;
    [JsonPropertyName("bytecodeSha256")]
    public string BytecodeSha256 { get; set; } = string.Empty;
    [JsonPropertyName("instructionCount")]
    public int InstructionCount { get; set; }
}

public sealed class WorkerReport
{
    [JsonPropertyName("kind")]
    public string Kind { get; set; } = "ManualReviewRequired";
    [JsonPropertyName("reason")]
    public string Reason { get; set; } = string.Empty;
    [JsonPropertyName("name")]
    public string? Name { get; set; }
}

public sealed class ChangedTextureResource
{
    [JsonPropertyName("textureName")]
    public string TextureName { get; set; } = string.Empty;
    [JsonPropertyName("textureIndex")]
    public int TextureIndex { get; set; }
    [JsonPropertyName("baseTextureIndex")]
    public int BaseTextureIndex { get; set; }
    [JsonPropertyName("changeKind")]
    public string ChangeKind { get; set; } = string.Empty;
    [JsonPropertyName("baseTextureSha256")]
    public string BaseTextureSha256 { get; set; } = string.Empty;
    [JsonPropertyName("patchedTextureSha256")]
    public string PatchedTextureSha256 { get; set; } = string.Empty;
    [JsonPropertyName("reason")]
    public string Reason { get; set; } = string.Empty;
    [JsonPropertyName("owners")]
    public List<TextureOwner> Owners { get; set; } = [];
    [JsonPropertyName("asset")]
    public WorkerArtifact Asset { get; set; } = new();
}

public sealed class ChangedSpriteResource
{
    [JsonPropertyName("type")]
    public string Type { get; set; } = "sprite";
    [JsonPropertyName("name")]
    public string Name { get; set; } = string.Empty;
    [JsonPropertyName("changeKind")]
    public string ChangeKind { get; set; } = string.Empty;
    [JsonPropertyName("baseGraphSha256")]
    public string? BaseGraphSha256 { get; set; }
    [JsonPropertyName("patchedGraphSha256")]
    public string PatchedGraphSha256 { get; set; } = string.Empty;
    [JsonPropertyName("frames")]
    public List<ChangedSpriteFrame> Frames { get; set; } = [];
}

public sealed class ChangedSpriteFrame
{
    [JsonPropertyName("frame")]
    public int Frame { get; set; }
    [JsonPropertyName("baseImageSha256")]
    public string? BaseImageSha256 { get; set; }
    [JsonPropertyName("baseGeometrySha256")]
    public string? BaseGeometrySha256 { get; set; }
    [JsonPropertyName("imageSha256")]
    public string ImageSha256 { get; set; } = string.Empty;
    [JsonPropertyName("geometrySha256")]
    public string GeometrySha256 { get; set; } = string.Empty;
    [JsonPropertyName("asset")]
    public WorkerArtifact Asset { get; set; } = new();
}

public sealed class ChangedAudioResource
{
    [JsonPropertyName("type")]
    public string Type { get; set; } = "audio";
    [JsonPropertyName("name")]
    public string Name { get; set; } = string.Empty;
    [JsonPropertyName("changeKind")]
    public string ChangeKind { get; set; } = string.Empty;
    [JsonPropertyName("baseContentSha256")]
    public string? BaseContentSha256 { get; set; }
    [JsonPropertyName("contentSha256")]
    public string ContentSha256 { get; set; } = string.Empty;
    [JsonPropertyName("format")]
    public string? Format { get; set; }
    [JsonPropertyName("asset")]
    public WorkerArtifact Asset { get; set; } = new();
}

public sealed class TextureOwner
{
    [JsonPropertyName("type")]
    public string Type { get; set; } = string.Empty;
    [JsonPropertyName("name")]
    public string Name { get; set; } = string.Empty;
    [JsonPropertyName("texturePageItemIndex")]
    public int TexturePageItemIndex { get; set; }
    [JsonPropertyName("texturePageItemSha256")]
    public string TexturePageItemSha256 { get; set; } = string.Empty;
}

public sealed class ChangedFontResource
{
    [JsonPropertyName("type")]
    public string Type { get; set; } = "font";
    [JsonPropertyName("name")]
    public string Name { get; set; } = string.Empty;
    [JsonPropertyName("changeKind")]
    public string ChangeKind { get; set; } = string.Empty;
    [JsonPropertyName("baseGraphSha256")]
    public string? BaseGraphSha256 { get; set; }
    [JsonPropertyName("fontSize")]
    public float FontSize { get; set; }
    [JsonPropertyName("bold")]
    public bool Bold { get; set; }
    [JsonPropertyName("italic")]
    public bool Italic { get; set; }
    [JsonPropertyName("rangeFirst")]
    public int RangeFirst { get; set; }
    [JsonPropertyName("rangeLast")]
    public long RangeLast { get; set; }
    [JsonPropertyName("metadata")]
    public WorkerArtifact Metadata { get; set; } = new();
    [JsonPropertyName("atlas")]
    public WorkerArtifact Atlas { get; set; } = new();
}

public sealed class WorkerArtifact
{
    [JsonPropertyName("relativePath")]
    public string RelativePath { get; set; } = string.Empty;
    [JsonPropertyName("sha256")]
    public string Sha256 { get; set; } = string.Empty;
}
