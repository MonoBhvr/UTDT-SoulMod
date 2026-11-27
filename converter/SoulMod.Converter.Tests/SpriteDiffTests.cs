using SoulMod.GameMakerDiff;
using SoulMod.Package;
using Xunit;

namespace SoulMod.Converter.Tests;

public sealed class SpriteDiffTests
{
    [Fact]
    public void ConvertWorkerResult_WhenSingleFrameSpriteChanges_EmitsDeterministicReplaceOperation()
    {
        string fixturePath = Path.Combine(AppContext.BaseDirectory, "fixtures", "sprite", "changed-worker-result.json");

        GameMakerDiffResult first = GameMakerDiffer.ConvertWorkerResultForTesting(
            File.ReadAllText(fixturePath), "fixture.sprite-diff", 100);
        GameMakerDiffResult repeated = GameMakerDiffer.ConvertWorkerResultForTesting(
            File.ReadAllText(fixturePath), "fixture.sprite-diff", 100);

        Operation operation = Assert.Single(first.Operations);
        Assert.Equal("op_sprite_spr_hero", operation.Id);
        Assert.Equal("sprite.replace", operation.OperationType);
        Assert.Equal("sprite", operation.Target.Type);
        Assert.Equal("spr_hero", operation.Target.Name);
        Assert.Equal("assets/sprites/spr_hero_frame0.png", operation.AssetPath);
        Assert.Equal("4444444444444444444444444444444444444444444444444444444444444444", operation.AssetSha256);
        Assert.NotNull(operation.Precondition);
        Assert.Equal("abababababababababababababababababababababababababababababababab", operation.Precondition.Sha256);
        Assert.Null(operation.Selector);
        Assert.Equal(
            first.Operations.Select(operation => operation.Id),
            repeated.Operations.Select(operation => operation.Id));
    }

    [Fact]
    public void ConvertWorkerResult_WhenOneFrameOfMultiFrameSpriteChanges_EmitsFrameReplaceOperation()
    {
        string fixturePath = Path.Combine(AppContext.BaseDirectory, "fixtures", "sprite", "multi-frame-worker-result.json");

        GameMakerDiffResult result = GameMakerDiffer.ConvertWorkerResultForTesting(
            File.ReadAllText(fixturePath), "fixture.sprite-diff", 100);

        Operation operation = Assert.Single(result.Operations);
        Assert.Equal("op_sprite_spr_multi_frame1", operation.Id);
        Assert.Equal("sprite.frame.replace", operation.OperationType);
        Assert.Equal("sprite", operation.Target.Type);
        Assert.Equal("spr_multi", operation.Target.Name);
        Assert.Equal("assets/sprites/spr_multi_frame1.png", operation.AssetPath);
        Assert.NotNull(operation.Selector);
        Assert.Equal(1, Assert.IsType<int>(operation.Selector["frame"]));
        Assert.NotNull(operation.Precondition);
        Assert.Equal("5555555555555555555555555555555555555555555555555555555555555555", operation.Precondition.Sha256);
    }

    [Fact]
    public void ConvertWorkerResult_WhenSpritesUnchanged_EmitsNoOperations()
    {
        string fixturePath = Path.Combine(AppContext.BaseDirectory, "fixtures", "sprite", "unchanged-worker-result.json");

        GameMakerDiffResult result = GameMakerDiffer.ConvertWorkerResultForTesting(
            File.ReadAllText(fixturePath), "fixture.sprite-diff", 100);

        Assert.Empty(result.Operations);
        Assert.Empty(result.Reports);
    }

    [Fact]
    public void ConvertWorkerResult_WhenDuplicateSpriteContentChanges_EmitsOneOperationPerName()
    {
        string fixturePath = Path.Combine(AppContext.BaseDirectory, "fixtures", "sprite", "duplicate-content-worker-result.json");

        GameMakerDiffResult result = GameMakerDiffer.ConvertWorkerResultForTesting(
            File.ReadAllText(fixturePath), "fixture.sprite-diff", 100);

        Assert.Equal(2, result.Operations.Count);
        Assert.All(result.Operations, operation => Assert.Equal("sprite.replace", operation.OperationType));
        Assert.Equal(["spr_copy_a", "spr_copy_b"],
            result.Operations.Select(operation => operation.Target.Name).OrderBy(name => name, StringComparer.Ordinal));
    }

    [Fact]
    public void ConvertWorkerResult_WhenSpriteEntryIsMalformed_FailsWithoutEmittingOperations()
    {
        string fixturePath = Path.Combine(AppContext.BaseDirectory, "fixtures", "sprite", "malformed-worker-result.json");

        Assert.Throws<InvalidDataException>(() => GameMakerDiffer.ConvertWorkerResultForTesting(
            File.ReadAllText(fixturePath), "fixture.sprite-diff", 100));
    }
}
