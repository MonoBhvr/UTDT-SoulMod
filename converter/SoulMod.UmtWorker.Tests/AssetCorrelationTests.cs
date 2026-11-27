using SoulMod.UmtWorker;
using Xunit;

namespace SoulMod.UmtWorker.Tests;

public sealed class AssetCorrelationTests
{
    private const string HashA = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
    private const string HashB = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
    private const string HashC = "cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc";
    private const string HashD = "dddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddd";

    [Fact]
    public void DiffSprites_WhenNothingChanged_EmitsNoChangesOrReports()
    {
        var baseSnapshots = new List<AssetCorrelation.SpriteSnapshot>
        {
            new("spr_hero", [new(0, HashA, HashB)]),
            new("spr_villain", [new(0, HashC, HashD), new(1, HashA, HashC)])
        };

        AssetCorrelation.SpriteDiffResult result = AssetCorrelation.DiffSprites(
            baseSnapshots, CloneSprites(baseSnapshots), [], []);

        Assert.Empty(result.Changes);
        Assert.Empty(result.Reports);
    }

    [Fact]
    public void DiffSprites_WhenSingleFrameImageChanges_ReportsChangedFrameOnly()
    {
        var baseSnapshots = new List<AssetCorrelation.SpriteSnapshot>
        {
            new("spr_hero", [new(0, HashA, HashB)])
        };
        var patchedSnapshots = new List<AssetCorrelation.SpriteSnapshot>
        {
            new("spr_hero", [new(0, HashA, HashC)])
        };

        AssetCorrelation.SpriteDiffResult result = AssetCorrelation.DiffSprites(baseSnapshots, patchedSnapshots, [], []);

        AssetCorrelation.SpriteChange change = Assert.Single(result.Changes);
        Assert.Equal("spr_hero", change.Name);
        Assert.NotNull(change.BaseGraphSha256);
        AssetCorrelation.ChangedFrameSnapshot frame = Assert.Single(change.ChangedFrames);
        Assert.Equal(0, frame.Frame);
        Assert.Equal(HashB, frame.BaseImageSha256);
        Assert.Equal(HashC, frame.ImageSha256);
        Assert.Empty(result.Reports);
    }

    [Fact]
    public void DiffSprites_WhenOnlyGeometryChanges_ReportsChangedFrame()
    {
        var baseSnapshots = new List<AssetCorrelation.SpriteSnapshot>
        {
            new("spr_hero", [new(0, HashA, HashB)])
        };
        var patchedSnapshots = new List<AssetCorrelation.SpriteSnapshot>
        {
            new("spr_hero", [new(0, HashC, HashB)])
        };

        AssetCorrelation.SpriteDiffResult result = AssetCorrelation.DiffSprites(baseSnapshots, patchedSnapshots, [], []);

        Assert.Single(result.Changes);
        Assert.Empty(result.Reports);
    }

    [Fact]
    public void DiffSprites_WhenDuplicateContentChangesOnOneName_EmitsOnlyThatName()
    {
        var baseSnapshots = new List<AssetCorrelation.SpriteSnapshot>
        {
            new("spr_copy_a", [new(0, HashA, HashB)]),
            new("spr_copy_b", [new(0, HashA, HashB)])
        };
        var patchedSnapshots = new List<AssetCorrelation.SpriteSnapshot>
        {
            new("spr_copy_a", [new(0, HashA, HashB)]),
            new("spr_copy_b", [new(0, HashA, HashC)])
        };

        AssetCorrelation.SpriteDiffResult result = AssetCorrelation.DiffSprites(baseSnapshots, patchedSnapshots, [], []);

        AssetCorrelation.SpriteChange change = Assert.Single(result.Changes);
        Assert.Equal("spr_copy_b", change.Name);
    }

    [Fact]
    public void DiffSprites_WhenInputsReorder_NamesStillPair()
    {
        var baseSnapshots = new List<AssetCorrelation.SpriteSnapshot>
        {
            new("spr_alpha", [new(0, HashA, HashB)]),
            new("spr_beta", [new(0, HashC, HashD)])
        };
        var patchedSnapshots = new List<AssetCorrelation.SpriteSnapshot>
        {
            new("spr_beta", [new(0, HashC, HashA)]),
            new("spr_alpha", [new(0, HashA, HashB)])
        };

        AssetCorrelation.SpriteDiffResult result = AssetCorrelation.DiffSprites(baseSnapshots, patchedSnapshots, [], []);

        AssetCorrelation.SpriteChange change = Assert.Single(result.Changes);
        Assert.Equal("spr_beta", change.Name);
        Assert.Empty(result.Reports);
    }

    [Fact]
    public void DiffSprites_WhenDuplicateNames_EmitsAmbiguousReportWithoutChanges()
    {
        var baseSnapshots = new List<AssetCorrelation.SpriteSnapshot>
        {
            new("spr_dup", [new(0, HashA, HashB)]),
            new("spr_dup", [new(0, HashC, HashD)])
        };
        var patchedSnapshots = new List<AssetCorrelation.SpriteSnapshot>
        {
            new("spr_dup", [new(0, HashA, HashB)])
        };

        AssetCorrelation.SpriteDiffResult result = AssetCorrelation.DiffSprites(baseSnapshots, patchedSnapshots, [], []);

        Assert.Empty(result.Changes);
        Assert.Contains(result.Reports, report => report.Reason == "AmbiguousSpriteName" && report.Name == "spr_dup");
    }

    [Fact]
    public void DiffSprites_WhenFramesAddedOrRemoved_EmitsReportsWithoutGuessing()
    {
        var baseSnapshots = new List<AssetCorrelation.SpriteSnapshot>
        {
            new("spr_multi", [new(0, HashA, HashB)])
        };
        var patchedSnapshots = new List<AssetCorrelation.SpriteSnapshot>
        {
            new("spr_multi", [new(0, HashA, HashB), new(1, HashC, HashD)])
        };

        AssetCorrelation.SpriteDiffResult result = AssetCorrelation.DiffSprites(baseSnapshots, patchedSnapshots, [], []);

        Assert.Empty(result.Changes);
        Assert.Contains(result.Reports,
            report => report.Reason == "RenamedOrAddedSpriteFrame" && report.Name == "spr_multi[1]");
    }

    [Fact]
    public void DiffSprites_WhenSpriteAddedOrRemoved_EmitsReports()
    {
        var baseSnapshots = new List<AssetCorrelation.SpriteSnapshot>
        {
            new("spr_gone", [new(0, HashA, HashB)])
        };
        var patchedSnapshots = new List<AssetCorrelation.SpriteSnapshot>
        {
            new("spr_new", [new(0, HashA, HashB)])
        };

        AssetCorrelation.SpriteDiffResult result = AssetCorrelation.DiffSprites(baseSnapshots, patchedSnapshots, [], []);

        Assert.Empty(result.Changes);
        Assert.Contains(result.Reports,
            report => report.Reason == "RenamedOrRemovedSprite" && report.Name == "spr_gone");
        Assert.Contains(result.Reports,
            report => report.Reason == "RenamedOrAddedSprite" && report.Name == "spr_new");
    }

    [Fact]
    public void DiffAudio_WhenContentChanges_EmitsChangeByName()
    {
        var baseSnapshots = new List<AssetCorrelation.AudioSnapshot>
        {
            new("snd_same", HashA, ".wav"),
            new("snd_music", HashB, ".ogg")
        };
        var patchedSnapshots = new List<AssetCorrelation.AudioSnapshot>
        {
            new("snd_same", HashA, ".wav"),
            new("snd_music", HashC, ".ogg")
        };

        AssetCorrelation.AudioDiffResult result = AssetCorrelation.DiffAudio(baseSnapshots, patchedSnapshots, [], []);

        AssetCorrelation.AudioChange change = Assert.Single(result.Changes);
        Assert.Equal("snd_music", change.Name);
        Assert.Equal(HashB, change.BaseContentSha256);
        Assert.Equal(HashC, change.ContentSha256);
        Assert.Empty(result.Reports);
    }

    [Fact]
    public void DiffAudio_WhenDuplicateContentAndReorder_DoesNotMisassociate()
    {
        var baseSnapshots = new List<AssetCorrelation.AudioSnapshot>
        {
            new("snd_a", HashA, ".wav"),
            new("snd_b", HashA, ".wav")
        };
        var patchedSnapshots = new List<AssetCorrelation.AudioSnapshot>
        {
            new("snd_b", HashA, ".wav"),
            new("snd_a", HashA, ".wav")
        };

        AssetCorrelation.AudioDiffResult result = AssetCorrelation.DiffAudio(baseSnapshots, patchedSnapshots, [], []);

        Assert.Empty(result.Changes);
        Assert.Empty(result.Reports);
    }

    [Fact]
    public void DiffAudio_WhenMalformedOrAmbiguous_EmitsReportsWithoutChanges()
    {
        var baseSnapshots = new List<AssetCorrelation.AudioSnapshot>
        {
            new("snd_dup", HashA, ".wav"),
            new("snd_dup", HashB, ".wav")
        };

        AssetCorrelation.AudioDiffResult result = AssetCorrelation.DiffAudio(
            baseSnapshots, [], ["snd_broken", null], []);

        Assert.Empty(result.Changes);
        Assert.Contains(result.Reports,
            report => report.Reason == "AmbiguousAudioName" && report.Name == "snd_dup");
        Assert.Contains(result.Reports,
            report => report.Reason == "MalformedAudioContent" && report.Name == "snd_broken");
        Assert.Contains(result.Reports,
            report => report.Reason == "MalformedAudioContent" && report.Name == null);
    }

    [Fact]
    public void MatchTextures_WhenReordered_PairsByOwnerSignature()
    {
        var baseSnapshots = new List<AssetCorrelation.TextureSnapshot>
        {
            new(0, HashA, HashB, [new("sprite", "spr_hero", "geometry-a")]),
            new(1, HashC, HashD, [new("font", "fnt_main", "geometry-b")])
        };
        var patchedSnapshots = new List<AssetCorrelation.TextureSnapshot>
        {
            new(1, HashA, HashB, [new("sprite", "spr_hero", "geometry-a")]),
            new(0, HashC, HashC, [new("font", "fnt_main", "geometry-b")])
        };

        AssetCorrelation.TextureMatchResult result =
            AssetCorrelation.MatchTextures(baseSnapshots, patchedSnapshots);

        Assert.Equal(2, result.Pairs.Count);
        Assert.Contains(result.Pairs, pair => pair.Base.Index == 0 && pair.Patched.Index == 1);
        Assert.Contains(result.Pairs, pair => pair.Base.Index == 1 && pair.Patched.Index == 0);
        Assert.Empty(result.Reports);
    }

    [Fact]
    public void MatchTextures_WhenDuplicateSignatures_EmitsAmbiguousReports()
    {
        var baseSnapshots = new List<AssetCorrelation.TextureSnapshot>
        {
            new(0, HashA, HashB, []),
            new(1, HashA, HashB, [])
        };
        var patchedSnapshots = new List<AssetCorrelation.TextureSnapshot>
        {
            new(0, HashA, HashB, [])
        };

        AssetCorrelation.TextureMatchResult result =
            AssetCorrelation.MatchTextures(baseSnapshots, patchedSnapshots);

        Assert.Empty(result.Pairs);
        Assert.NotEmpty(result.Reports);
        Assert.All(result.Reports, report => Assert.Equal("AmbiguousTexturePage", report.Reason));
    }

    [Fact]
    public void MatchTextures_WhenSignatureAddedOrRemoved_EmitsRenameReports()
    {
        var baseSnapshots = new List<AssetCorrelation.TextureSnapshot>
        {
            new(0, HashA, HashB, [new("sprite", "spr_old", "geometry-a")])
        };
        var patchedSnapshots = new List<AssetCorrelation.TextureSnapshot>
        {
            new(0, HashA, HashB, [new("sprite", "spr_new", "geometry-a")])
        };

        AssetCorrelation.TextureMatchResult result =
            AssetCorrelation.MatchTextures(baseSnapshots, patchedSnapshots);

        Assert.Empty(result.Pairs);
        Assert.Contains(result.Reports, report => report.Reason == "RenamedOrRemovedTexturePage");
        Assert.Contains(result.Reports, report => report.Reason == "RenamedOrAddedTexturePage");
    }

    private static List<AssetCorrelation.SpriteSnapshot> CloneSprites(
        List<AssetCorrelation.SpriteSnapshot> snapshots) =>
        snapshots.Select(snapshot => new AssetCorrelation.SpriteSnapshot(
            snapshot.Name,
            snapshot.Frames.Select(frame =>
                new AssetCorrelation.SpriteFrameSnapshot(frame.Frame, frame.GeometrySha256, frame.ImageSha256)).ToList())).ToList();
}
