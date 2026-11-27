using System.Security.Cryptography;
using System.Text.Json;

namespace SoulMod.UmtWorker;

/// <summary>
/// Pure, name-keyed snapshot comparison for non-code assets.
/// Matching is always by stable persisted name (sprite, sound, font) or by
/// named-owner signature (texture pages, which carry no persisted names),
/// never by bare list ordinal, so reorders and duplicate content cannot misassociate.
/// </summary>
internal static class AssetCorrelation
{
    private static readonly JsonSerializerOptions SnapshotJsonOptions = new()
    {
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase
    };

    internal sealed record NamePair<T>(T Base, T Patched);

    internal sealed record NameMatch<T>(
        List<NamePair<T>> Pairs,
        List<string> AddedNames,
        List<string> RemovedNames,
        List<string> DuplicateNames,
        int MalformedCount);

    internal static NameMatch<T> MatchByName<T>(
        IReadOnlyList<T> baseItems,
        IReadOnlyList<T> patchedItems,
        Func<T, string?> nameOf)
    {
        Dictionary<string, List<T>> baseByName = GroupByName(baseItems, nameOf, out int baseMalformed);
        Dictionary<string, List<T>> patchedByName = GroupByName(patchedItems, nameOf, out int patchedMalformed);
        var pairs = new List<NamePair<T>>();
        var added = new List<string>();
        var removed = new List<string>();
        var duplicates = new List<string>();

        foreach (string name in baseByName.Keys.Union(patchedByName.Keys, StringComparer.Ordinal)
                     .OrderBy(value => value, StringComparer.Ordinal))
        {
            baseByName.TryGetValue(name, out List<T>? baseMatches);
            patchedByName.TryGetValue(name, out List<T>? patchedMatches);
            baseMatches ??= [];
            patchedMatches ??= [];
            if (baseMatches.Count > 1 || patchedMatches.Count > 1)
            {
                duplicates.Add(name);
                continue;
            }

            if (baseMatches.Count == 1 && patchedMatches.Count == 1)
            {
                pairs.Add(new NamePair<T>(baseMatches[0], patchedMatches[0]));
                continue;
            }

            if (baseMatches.Count == 1)
            {
                removed.Add(name);
            }
            else
            {
                added.Add(name);
            }
        }

        return new NameMatch<T>(pairs, added, removed, duplicates, baseMalformed + patchedMalformed);
    }

    private static Dictionary<string, List<T>> GroupByName<T>(
        IReadOnlyList<T> items,
        Func<T, string?> nameOf,
        out int malformedCount)
    {
        var grouped = new Dictionary<string, List<T>>(StringComparer.Ordinal);
        malformedCount = 0;
        foreach (T item in items)
        {
            string? name = nameOf(item);
            if (string.IsNullOrWhiteSpace(name))
            {
                malformedCount++;
                continue;
            }

            if (!grouped.TryGetValue(name, out List<T>? matches))
            {
                matches = [];
                grouped[name] = matches;
            }

            matches.Add(item);
        }

        return grouped;
    }

    internal sealed record SpriteFrameSnapshot(int Frame, string GeometrySha256, string ImageSha256);
    internal sealed record SpriteSnapshot(string Name, List<SpriteFrameSnapshot> Frames)
    {
        public string GraphSha256 => HashBytes(JsonSerializer.SerializeToUtf8Bytes(
            Frames.OrderBy(frame => frame.Frame)
                .Select(frame => new SpriteFrameDigest(frame.Frame, frame.GeometrySha256, frame.ImageSha256)).ToList(),
            SnapshotJsonOptions));
    }

    internal sealed record SpriteFrameDigest(int Frame, string GeometrySha256, string ImageSha256);

    internal sealed record ChangedFrameSnapshot(
        int Frame,
        string? BaseImageSha256,
        string? BaseGeometrySha256,
        string ImageSha256,
        string GeometrySha256);

    internal sealed record SpriteChange(
        string Name,
        string? BaseGraphSha256,
        string PatchedGraphSha256,
        List<ChangedFrameSnapshot> ChangedFrames);

    internal sealed record SpriteDiffResult(
        List<SpriteChange> Changes,
        List<WorkerReport> Reports);

    internal static SpriteDiffResult DiffSprites(
        IReadOnlyList<SpriteSnapshot> baseSprites,
        IReadOnlyList<SpriteSnapshot> patchedSprites,
        IReadOnlyList<string?> malformedBaseNames,
        IReadOnlyList<string?> malformedPatchedNames)
    {
        NameMatch<SpriteSnapshot> match = MatchByName(baseSprites, patchedSprites, snapshot => snapshot.Name);
        var changes = new List<SpriteChange>();
        var reports = new List<WorkerReport>();

        if (match.MalformedCount != 0)
        {
            reports.Add(new WorkerReport { Reason = "MissingSpriteName" });
        }

        foreach (string? name in malformedBaseNames.Concat(malformedPatchedNames)
                     .Distinct(EqualityComparer<string?>.Default))
        {
            reports.Add(new WorkerReport { Reason = "MalformedSpriteFrame", Name = name });
        }

        foreach (string name in match.DuplicateNames)
        {
            reports.Add(new WorkerReport { Reason = "AmbiguousSpriteName", Name = name });
        }

        foreach (string name in match.RemovedNames)
        {
            reports.Add(new WorkerReport { Reason = "RenamedOrRemovedSprite", Name = name });
        }

        foreach (string name in match.AddedNames)
        {
            reports.Add(new WorkerReport { Reason = "RenamedOrAddedSprite", Name = name });
        }

        foreach (NamePair<SpriteSnapshot> pair in match.Pairs.OrderBy(value => value.Base.Name, StringComparer.Ordinal))
        {
            if (pair.Base.GraphSha256 == pair.Patched.GraphSha256)
            {
                continue;
            }

            Dictionary<int, SpriteFrameSnapshot> baseFrames = pair.Base.Frames.ToDictionary(frame => frame.Frame);
            Dictionary<int, SpriteFrameSnapshot> patchedFrames = pair.Patched.Frames.ToDictionary(frame => frame.Frame);
            var changedFrames = new List<ChangedFrameSnapshot>();
            foreach (int frame in baseFrames.Keys.Union(patchedFrames.Keys).OrderBy(value => value))
            {
                bool hasBase = baseFrames.TryGetValue(frame, out SpriteFrameSnapshot? baseFrame);
                bool hasPatched = patchedFrames.TryGetValue(frame, out SpriteFrameSnapshot? patchedFrame);
                if (hasBase && hasPatched)
                {
                    if (baseFrame!.GeometrySha256 != patchedFrame!.GeometrySha256 ||
                        baseFrame.ImageSha256 != patchedFrame.ImageSha256)
                    {
                        changedFrames.Add(new ChangedFrameSnapshot(frame,
                            baseFrame.ImageSha256, baseFrame.GeometrySha256,
                            patchedFrame.ImageSha256, patchedFrame.GeometrySha256));
                    }
                }
                else if (hasPatched)
                {
                    reports.Add(new WorkerReport { Reason = "RenamedOrAddedSpriteFrame", Name = $"{pair.Base.Name}[{frame}]" });
                }
                else
                {
                    reports.Add(new WorkerReport { Reason = "RenamedOrRemovedSpriteFrame", Name = $"{pair.Base.Name}[{frame}]" });
                }
            }

            if (changedFrames.Count != 0)
            {
                changes.Add(new SpriteChange(pair.Base.Name, pair.Base.GraphSha256, pair.Patched.GraphSha256, changedFrames));
            }
        }

        return new SpriteDiffResult(
            changes.OrderBy(change => change.Name, StringComparer.Ordinal).ToList(),
            reports.OrderBy(report => report.Reason, StringComparer.Ordinal)
                .ThenBy(report => report.Name, StringComparer.Ordinal).ToList());
    }

    internal sealed record AudioSnapshot(string Name, string ContentSha256, string? Format);
    internal sealed record AudioChange(string Name, string? BaseContentSha256, string ContentSha256, string? Format);
    internal sealed record AudioDiffResult(List<AudioChange> Changes, List<WorkerReport> Reports);

    internal static AudioDiffResult DiffAudio(
        IReadOnlyList<AudioSnapshot> baseAudio,
        IReadOnlyList<AudioSnapshot> patchedAudio,
        IReadOnlyList<string?> malformedBaseNames,
        IReadOnlyList<string?> malformedPatchedNames)
    {
        NameMatch<AudioSnapshot> match = MatchByName(baseAudio, patchedAudio, snapshot => snapshot.Name);
        var changes = new List<AudioChange>();
        var reports = new List<WorkerReport>();

        if (match.MalformedCount != 0)
        {
            reports.Add(new WorkerReport { Reason = "MissingAudioName" });
        }

        foreach (string? name in malformedBaseNames.Concat(malformedPatchedNames)
                     .Distinct(EqualityComparer<string?>.Default))
        {
            reports.Add(new WorkerReport { Reason = "MalformedAudioContent", Name = name });
        }

        foreach (string name in match.DuplicateNames)
        {
            reports.Add(new WorkerReport { Reason = "AmbiguousAudioName", Name = name });
        }

        foreach (string name in match.RemovedNames)
        {
            reports.Add(new WorkerReport { Reason = "RenamedOrRemovedAudio", Name = name });
        }

        foreach (string name in match.AddedNames)
        {
            reports.Add(new WorkerReport { Reason = "RenamedOrAddedAudio", Name = name });
        }

        foreach (NamePair<AudioSnapshot> pair in match.Pairs.OrderBy(value => value.Base.Name, StringComparer.Ordinal))
        {
            if (pair.Base.ContentSha256 == pair.Patched.ContentSha256)
            {
                continue;
            }

            changes.Add(new AudioChange(pair.Base.Name, pair.Base.ContentSha256, pair.Patched.ContentSha256, pair.Patched.Format));
        }

        return new AudioDiffResult(
            changes.OrderBy(change => change.Name, StringComparer.Ordinal).ToList(),
            reports.OrderBy(report => report.Reason, StringComparer.Ordinal)
                .ThenBy(report => report.Name, StringComparer.Ordinal).ToList());
    }

    internal sealed record TextureSnapshot(
        int Index,
        string ImageSha256,
        string TpagGraphSha256,
        List<TexturePageOwnerSnapshot> Owners)
    {
        public string SignatureSha256 => HashBytes(JsonSerializer.SerializeToUtf8Bytes(
            Owners.OrderBy(owner => owner.Type, StringComparer.Ordinal)
                .ThenBy(owner => owner.Name, StringComparer.Ordinal)
                .ThenBy(owner => owner.TexturePageItemSha256, StringComparer.Ordinal).ToList(),
            SnapshotJsonOptions));
    }

    internal sealed record TexturePair(TextureSnapshot Base, TextureSnapshot Patched);
    internal sealed record TextureMatchResult(List<TexturePair> Pairs, List<WorkerReport> Reports);

    /// <summary>
    /// Pairs texture pages by named-owner signature. Texture pages carry no
    /// persisted names, so pairing uses the sorted named-owner set plus TPAG
    /// geometry; bare ordinals are never used for pairing.
    /// </summary>
    internal static TextureMatchResult MatchTextures(
        IReadOnlyList<TextureSnapshot> baseSnapshots,
        IReadOnlyList<TextureSnapshot> patchedSnapshots)
    {
        Dictionary<string, List<TextureSnapshot>> baseBySignature = GroupBySignature(baseSnapshots);
        Dictionary<string, List<TextureSnapshot>> patchedBySignature = GroupBySignature(patchedSnapshots);
        var pairs = new List<TexturePair>();
        var reports = new List<WorkerReport>();

        foreach (string signature in baseBySignature.Keys.Union(patchedBySignature.Keys, StringComparer.Ordinal)
                     .OrderBy(value => value, StringComparer.Ordinal))
        {
            baseBySignature.TryGetValue(signature, out List<TextureSnapshot>? baseMatches);
            patchedBySignature.TryGetValue(signature, out List<TextureSnapshot>? patchedMatches);
            baseMatches ??= [];
            patchedMatches ??= [];
            if (baseMatches.Count == 1 && patchedMatches.Count == 1)
            {
                pairs.Add(new TexturePair(baseMatches[0], patchedMatches[0]));
                continue;
            }

            if (baseMatches.Count == 1 && patchedMatches.Count == 0)
            {
                reports.Add(new WorkerReport { Reason = "RenamedOrRemovedTexturePage", Name = $"TXTR_{baseMatches[0].Index}" });
                continue;
            }

            if (baseMatches.Count == 0 && patchedMatches.Count == 1)
            {
                reports.Add(new WorkerReport { Reason = "RenamedOrAddedTexturePage", Name = $"TXTR_{patchedMatches[0].Index}" });
                continue;
            }

            foreach (TextureSnapshot snapshot in baseMatches.OrderBy(value => value.Index))
            {
                reports.Add(new WorkerReport { Reason = "AmbiguousTexturePage", Name = $"TXTR_{snapshot.Index}" });
            }

            foreach (TextureSnapshot snapshot in patchedMatches.OrderBy(value => value.Index))
            {
                reports.Add(new WorkerReport { Reason = "AmbiguousTexturePage", Name = $"TXTR_{snapshot.Index}" });
            }
        }

        return new TextureMatchResult(
            pairs.OrderBy(pair => pair.Base.Index).ToList(),
            reports.OrderBy(report => report.Reason, StringComparer.Ordinal)
                .ThenBy(report => report.Name, StringComparer.Ordinal).ToList());
    }

    private static Dictionary<string, List<TextureSnapshot>> GroupBySignature(IReadOnlyList<TextureSnapshot> snapshots)
    {
        var grouped = new Dictionary<string, List<TextureSnapshot>>(StringComparer.Ordinal);
        foreach (TextureSnapshot snapshot in snapshots)
        {
            if (!grouped.TryGetValue(snapshot.SignatureSha256, out List<TextureSnapshot>? matches))
            {
                matches = [];
                grouped[snapshot.SignatureSha256] = matches;
            }

            matches.Add(snapshot);
        }

        return grouped;
    }

    internal static string HashBytes(byte[] bytes) =>
        Convert.ToHexString(SHA256.HashData(bytes)).ToLowerInvariant();
}
