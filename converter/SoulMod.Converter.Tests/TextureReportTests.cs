using System.Text.Json;
using SoulMod.GameMakerDiff;
using SoulMod.Package;
using Xunit;

namespace SoulMod.Converter.Tests;

public sealed class TextureReportTests
{
    private const string BaseTextureHash = "cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc";
    private const string PatchedTextureHash = "dddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddd";
    private const string OwnerItemHash = "eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee";
    private const string AssetHash = "ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff";

    [Fact]
    public void ConvertWorkerResult_WhenTextureChangesHaveOwners_EmitsDeterministicReplaceOperationAndReport()
    {
        string fixturePath = Path.Combine(AppContext.BaseDirectory, "fixtures", "texture-report", "changed-worker-result.json");

        GameMakerDiffResult first = GameMakerDiffer.ConvertWorkerResultForTesting(
            File.ReadAllText(fixturePath), "fixture.texture-report", 100);
        GameMakerDiffResult repeated = GameMakerDiffer.ConvertWorkerResultForTesting(
            File.ReadAllText(fixturePath), "fixture.texture-report", 100);

        Operation operation = Assert.Single(first.Operations);
        Assert.Equal("op_texture_TXTR_4", operation.Id);
        Assert.Equal("texture.replace", operation.OperationType);
        Assert.Equal("texture", operation.Target.Type);
        Assert.Equal("TXTR_4", operation.Target.Name);
        Assert.Equal("assets/textures/TXTR_4.png", operation.AssetPath);
        Assert.Equal(AssetHash, operation.AssetSha256);
        Assert.NotNull(operation.Precondition);
        Assert.Equal(BaseTextureHash, operation.Precondition.Sha256);

        TextureRuntimeSupportReport report = Assert.Single(first.TextureReports);
        Assert.Equal("requires-runtime-support", report.Disposition);
        Assert.Equal("texture.replace", report.RequiredOperation);
        Assert.Equal("TXTR", report.SourceChunk);
        Assert.Equal("TPAG", report.RelatedChunk);
        Assert.Equal(4, report.TextureIndex);
        Assert.Equal(BaseTextureHash, report.BaseTextureSha256);
        Assert.Equal(PatchedTextureHash, report.PatchedTextureSha256);
        Assert.Equal("TXTRChanged", report.Reason);
        TextureOwnerCorrelation owner = Assert.Single(report.Owners);
        Assert.Equal("font", owner.Type);
        Assert.Equal("fnt_main", owner.Name);
        Assert.Equal(7, owner.TexturePageItemIndex);
        Assert.Equal(OwnerItemHash, owner.TexturePageItemSha256);
        Assert.Equal(JsonSerializer.Serialize(first.TextureReports), JsonSerializer.Serialize(repeated.TextureReports));
        Assert.Equal(
            first.Operations.Select(DescribeOperation),
            repeated.Operations.Select(DescribeOperation));
    }

    [Fact]
    public void ConvertWorkerResult_WhenOnlyTexturePageChanges_EmitsReplaceOperationAndReport()
    {
        string fixturePath = Path.Combine(AppContext.BaseDirectory, "fixtures", "texture-report", "tpag-only-worker-result.json");

        GameMakerDiffResult result = GameMakerDiffer.ConvertWorkerResultForTesting(
            File.ReadAllText(fixturePath), "fixture.texture-report", 100);

        Operation operation = Assert.Single(result.Operations);
        Assert.Equal("texture.replace", operation.OperationType);
        Assert.Equal("TXTR_4", operation.Target.Name);
        Assert.Equal("assets/textures/TXTR_4.png", operation.AssetPath);
        TextureRuntimeSupportReport report = Assert.Single(result.TextureReports);
        Assert.Equal("requires-runtime-support", report.Disposition);
        Assert.Equal("TPAGChanged", report.Reason);
        Assert.Equal(report.BaseTextureSha256, report.PatchedTextureSha256);
        Assert.Equal("font", Assert.Single(report.Owners).Type);
    }

    [Fact]
    public void ConvertWorkerResult_WhenTextureChangeHasNoOwners_EmitsOperationWithEmptyOwnerCorrelation()
    {
        string fixturePath = Path.Combine(AppContext.BaseDirectory, "fixtures", "texture-report", "disconnected-owner-worker-result.json");

        GameMakerDiffResult result = GameMakerDiffer.ConvertWorkerResultForTesting(
            File.ReadAllText(fixturePath), "fixture.texture-report", 100);

        Operation operation = Assert.Single(result.Operations);
        Assert.Equal("texture.replace", operation.OperationType);
        Assert.Equal("TXTR_4", operation.Target.Name);
        Assert.Empty(Assert.Single(result.TextureReports).Owners);
    }

    [Fact]
    public void ConvertWorkerResult_WhenNothingChanged_EmitsNoOperationsOrReports()
    {
        string fixturePath = Path.Combine(AppContext.BaseDirectory, "fixtures", "texture-report", "unchanged-worker-result.json");

        GameMakerDiffResult result = GameMakerDiffer.ConvertWorkerResultForTesting(
            File.ReadAllText(fixturePath), "fixture.texture-report", 100);

        Assert.Empty(result.Operations);
        Assert.Empty(result.TextureReports);
        Assert.Empty(result.Reports);
    }

    [Fact]
    public void ConvertWorkerResult_WhenDuplicateContentChanges_EmitsOneOperationPerTextureName()
    {
        string fixturePath = Path.Combine(AppContext.BaseDirectory, "fixtures", "texture-report", "duplicate-content-worker-result.json");

        GameMakerDiffResult result = GameMakerDiffer.ConvertWorkerResultForTesting(
            File.ReadAllText(fixturePath), "fixture.texture-report", 100);

        Assert.Equal(2, result.Operations.Count);
        Assert.All(result.Operations, operation => Assert.Equal("texture.replace", operation.OperationType));
        Assert.Equal(["TXTR_4", "TXTR_9"],
            result.Operations.Select(operation => operation.Target.Name).OrderBy(name => name, StringComparer.Ordinal));
        Assert.Equal(2, result.TextureReports.Count);
    }

    private static string DescribeOperation(Operation operation) =>
        $"{operation.Id}|{operation.OperationType}|{operation.Target.Type}:{operation.Target.Name}|{operation.AssetPath}|{operation.AssetSha256}";
}
