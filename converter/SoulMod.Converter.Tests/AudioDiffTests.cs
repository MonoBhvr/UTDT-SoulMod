using SoulMod.GameMakerDiff;
using SoulMod.Package;
using Xunit;

namespace SoulMod.Converter.Tests;

public sealed class AudioDiffTests
{
    [Fact]
    public void ConvertWorkerResult_WhenAudioContentChanges_EmitsDeterministicReplaceOperation()
    {
        string fixturePath = Path.Combine(AppContext.BaseDirectory, "fixtures", "audio", "changed-worker-result.json");

        GameMakerDiffResult first = GameMakerDiffer.ConvertWorkerResultForTesting(
            File.ReadAllText(fixturePath), "fixture.audio-diff", 100);
        GameMakerDiffResult repeated = GameMakerDiffer.ConvertWorkerResultForTesting(
            File.ReadAllText(fixturePath), "fixture.audio-diff", 100);

        Operation operation = Assert.Single(first.Operations);
        Assert.Equal("op_audio_snd_music", operation.Id);
        Assert.Equal("audio.replace", operation.OperationType);
        Assert.Equal("audio", operation.Target.Type);
        Assert.Equal("snd_music", operation.Target.Name);
        Assert.Equal("assets/audio/snd_music.bin", operation.AssetPath);
        Assert.Equal("4444444444444444444444444444444444444444444444444444444444444444", operation.AssetSha256);
        Assert.NotNull(operation.Precondition);
        Assert.Equal("2222222222222222222222222222222222222222222222222222222222222222", operation.Precondition.Sha256);
        Assert.Equal(["audio:snd_music", "asset:assets/audio/snd_music.bin"], operation.Reads);
        Assert.Equal(["audio:snd_music"], operation.Writes);
        Assert.Empty(first.TextureReports);
        Assert.Equal(
            first.Operations.Select(operation => operation.Id),
            repeated.Operations.Select(operation => operation.Id));
    }

    [Fact]
    public void ConvertWorkerResult_WhenAudioUnchanged_EmitsNoOperations()
    {
        string fixturePath = Path.Combine(AppContext.BaseDirectory, "fixtures", "audio", "unchanged-worker-result.json");

        GameMakerDiffResult result = GameMakerDiffer.ConvertWorkerResultForTesting(
            File.ReadAllText(fixturePath), "fixture.audio-diff", 100);

        Assert.Empty(result.Operations);
        Assert.Empty(result.Reports);
    }

    [Fact]
    public void ConvertWorkerResult_WhenDuplicateAudioContentChanges_EmitsOneOperationPerName()
    {
        string fixturePath = Path.Combine(AppContext.BaseDirectory, "fixtures", "audio", "duplicate-content-worker-result.json");

        GameMakerDiffResult result = GameMakerDiffer.ConvertWorkerResultForTesting(
            File.ReadAllText(fixturePath), "fixture.audio-diff", 100);

        Assert.Equal(2, result.Operations.Count);
        Assert.All(result.Operations, operation => Assert.Equal("audio.replace", operation.OperationType));
        Assert.Equal(["snd_a", "snd_b"],
            result.Operations.Select(operation => operation.Target.Name).OrderBy(name => name, StringComparer.Ordinal));
    }

    [Fact]
    public void ConvertWorkerResult_WhenAudioEntryIsMalformed_FailsWithoutEmittingOperations()
    {
        string fixturePath = Path.Combine(AppContext.BaseDirectory, "fixtures", "audio", "malformed-worker-result.json");

        Assert.Throws<InvalidDataException>(() => GameMakerDiffer.ConvertWorkerResultForTesting(
            File.ReadAllText(fixturePath), "fixture.audio-diff", 100));
    }
}
