using System.Security.Cryptography;
using SoulMod.Package;
using Xunit;

namespace SoulMod.Converter.Tests;

public sealed class CompatibilityResolverTests
{
    [Fact]
    public void Check_returns_exact_when_declared_file_matches_fingerprint()
    {
        using GameFixture fixture = new();
        fixture.WriteFile("data.win", "original-data");
        fixture.WriteFile("DELTARUNE.exe", "draw_text draw_set_font");
        Manifest manifest = fixture.Manifest(("chapter.one", "data.win", fixture.Hash("data.win")));

        CompatibilityCheckResult result = CompatibilityResolver.Check(manifest, fixture.Root);

        Assert.Equal(CompatibilityStatus.Exact, result.Status);
        CompatibilityTargetResolution target = Assert.Single(result.Targets);
        Assert.Equal(CompatibilityTargetStatus.Exact, target.Status);
        Assert.NotNull(result.Game);
        Assert.NotNull(result.Game!.EngineSymbolSha256);
    }

    [Fact]
    public void Check_returns_compatible_when_unique_name_and_fingerprint_remap_matches()
    {
        using GameFixture fixture = new();
        fixture.WriteFile("renamed/data.win", "original-data");
        Manifest manifest = fixture.Manifest(("chapter.one", "chapter-one/data.win", fixture.Hash("renamed/data.win")));

        CompatibilityCheckResult result = CompatibilityResolver.Check(manifest, fixture.Root);

        Assert.Equal(CompatibilityStatus.Compatible, result.Status);
        CompatibilityTargetResolution target = Assert.Single(result.Targets);
        Assert.Equal(CompatibilityTargetStatus.Remapped, target.Status);
        Assert.Equal("renamed/data.win", target.ResolvedPath);
    }

    [Fact]
    public void Check_returns_incompatible_when_declared_target_fingerprint_changed()
    {
        using GameFixture fixture = new();
        fixture.WriteFile("data.win", "changed-data");
        Manifest manifest = fixture.Manifest(("chapter.one", "data.win", Hash("original-data")));

        CompatibilityCheckResult result = CompatibilityResolver.Check(manifest, fixture.Root);

        Assert.Equal(CompatibilityStatus.Incompatible, result.Status);
        Assert.Equal(CompatibilityTargetStatus.ChangedFingerprint, Assert.Single(result.Targets).Status);
    }

    [Fact]
    public void Check_returns_partial_when_one_target_cannot_be_resolved()
    {
        using GameFixture fixture = new();
        fixture.WriteFile("data.win", "original-data");
        Manifest manifest = fixture.Manifest(
            ("chapter.one", "data.win", fixture.Hash("data.win")),
            ("chapter.two", "missing.win", Hash("missing-data")));

        CompatibilityCheckResult result = CompatibilityResolver.Check(manifest, fixture.Root);

        Assert.Equal(CompatibilityStatus.Partial, result.Status);
        Assert.Equal(CompatibilityTargetStatus.Exact, result.Targets[0].Status);
        Assert.Equal(CompatibilityTargetStatus.Missing, result.Targets[1].Status);
    }

    [Fact]
    public void Check_returns_partial_when_target_fingerprint_is_not_declared()
    {
        using GameFixture fixture = new();
        fixture.WriteFile("data.win", "original-data");
        Manifest manifest = fixture.Manifest(("chapter.one", "data.win", null));

        CompatibilityCheckResult result = CompatibilityResolver.Check(manifest, fixture.Root);

        Assert.Equal(CompatibilityStatus.Partial, result.Status);
        Assert.Equal(CompatibilityTargetStatus.MissingFingerprint, Assert.Single(result.Targets).Status);
    }

    [Fact]
    public void Check_does_not_follow_malformed_target_path_outside_game_directory()
    {
        using GameFixture fixture = new();
        Manifest manifest = fixture.Manifest(("chapter.one", "../outside.win", Hash("outside-data")));

        CompatibilityCheckResult result = CompatibilityResolver.Check(manifest, fixture.Root);

        Assert.Equal(CompatibilityStatus.Partial, result.Status);
        Assert.Equal(CompatibilityTargetStatus.Missing, Assert.Single(result.Targets).Status);
    }

    [Theory]
    [InlineData("")]
    [InlineData("missing")]
    public void Check_returns_invalid_input_when_game_directory_is_missing(string directory)
    {
        using GameFixture fixture = new();
        Manifest manifest = fixture.Manifest(("chapter.one", "data.win", Hash("original-data")));
        string gameDirectory = directory.Length == 0 ? directory : Path.Combine(fixture.Root, directory);

        CompatibilityCheckResult result = CompatibilityResolver.Check(manifest, gameDirectory);

        Assert.Equal(CompatibilityStatus.InvalidInput, result.Status);
        Assert.Null(result.Game);
    }

    private static string Hash(string value) => Convert.ToHexString(SHA256.HashData(System.Text.Encoding.UTF8.GetBytes(value))).ToLowerInvariant();
}

internal sealed class GameFixture : IDisposable
{
    internal string Root { get; } = Path.Combine(Path.GetTempPath(), "soulmod-compat-" + Guid.NewGuid().ToString("N"));

    internal GameFixture() => Directory.CreateDirectory(Root);

    internal void WriteFile(string relativePath, string contents)
    {
        string path = Path.Combine(Root, relativePath);
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        File.WriteAllText(path, contents);
    }

    internal string Hash(string relativePath) => Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(Path.Combine(Root, relativePath)))).ToLowerInvariant();

    internal Manifest Manifest(params (string Id, string TargetFile, string? Hash)[] targets) => new()
    {
        Id = "compat.fixture",
        Name = "Compatibility Fixture",
        Version = "1.0.0",
        TargetFile = targets[0].TargetFile,
        Targets = targets.Select(target => new CompatibilityTarget
        {
            Id = target.Id,
            TargetFile = target.TargetFile,
            TargetDataSha256 = target.Hash
        }).ToList()
    };

    public void Dispose()
    {
        if (Directory.Exists(Root)) Directory.Delete(Root, recursive: true);
    }
}
