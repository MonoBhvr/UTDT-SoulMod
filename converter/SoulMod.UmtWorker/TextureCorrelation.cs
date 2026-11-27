using System.Security.Cryptography;
using System.Text.Json;
using System.Text.RegularExpressions;
using UndertaleModLib;
using UndertaleModLib.Models;
using UndertaleModLib.Util;

namespace SoulMod.UmtWorker;

internal static class TextureCorrelation
{
    public static List<ChangedTextureResource> Compare(
        UndertaleData baseData,
        UndertaleData patchedData,
        List<WorkerReport> reports,
        Func<string, byte[], WorkerArtifact> writeArtifact)
    {
        TextureSnapshotResult baseSnapshots = SnapshotTextures(baseData, "base", reports);
        TextureSnapshotResult patchedSnapshots = SnapshotTextures(patchedData, "patched", reports);
        AssetCorrelation.TextureMatchResult match = AssetCorrelation.MatchTextures(
            baseSnapshots.Snapshots, patchedSnapshots.Snapshots);
        reports.AddRange(match.Reports);

        var changes = new List<ChangedTextureResource>();
        var artifactNames = new HashSet<string>(StringComparer.Ordinal);
        foreach (AssetCorrelation.TexturePair pair in match.Pairs)
        {
            if (!HasChanged(pair.Base.ImageSha256, pair.Patched.ImageSha256,
                    pair.Base.TpagGraphSha256, pair.Patched.TpagGraphSha256))
            {
                continue;
            }

            if (baseSnapshots.IncompleteOwnerIndices.Contains(pair.Base.Index) ||
                patchedSnapshots.IncompleteOwnerIndices.Contains(pair.Patched.Index))
            {
                reports.Add(new WorkerReport { Reason = "AmbiguousTextureOwner", Name = $"TXTR_{pair.Base.Index}" });
                continue;
            }

            // Texture pages carry no persisted names (UndertaleModLib assigns them
            // only in the editor), so the emitted label addresses the base-game page.
            // Pairing itself is by named-owner signature plus content hash, never by
            // bare ordinal, so reordered pages cannot misassociate.
            string textureName = $"TXTR_{pair.Base.Index}";
            string safeName = Regex.Replace(textureName, "[^A-Za-z0-9._-]", "_");
            if (!artifactNames.Add(safeName))
            {
                reports.Add(new WorkerReport { Reason = "AmbiguousTexturePage", Name = textureName });
                continue;
            }

            byte[] pngBytes = ExportTexturePng(patchedData, pair.Patched.Index);
            WorkerArtifact asset = writeArtifact($"assets/textures/{safeName}.png", pngBytes);
            List<TextureOwner> owners = FindOwners(patchedData, pair.Patched.Index);
            changes.Add(new ChangedTextureResource
            {
                TextureName = textureName,
                TextureIndex = pair.Patched.Index,
                BaseTextureIndex = pair.Base.Index,
                ChangeKind = "replace",
                BaseTextureSha256 = pair.Base.ImageSha256,
                PatchedTextureSha256 = pair.Patched.ImageSha256,
                Reason = GetChangeReason(pair.Base.ImageSha256, pair.Patched.ImageSha256,
                    pair.Base.TpagGraphSha256, pair.Patched.TpagGraphSha256),
                Owners = owners,
                Asset = asset
            });
        }

        return changes.OrderBy(change => change.TextureName, StringComparer.Ordinal).ToList();
    }

    internal sealed record TextureSnapshotResult(
        List<AssetCorrelation.TextureSnapshot> Snapshots,
        HashSet<int> IncompleteOwnerIndices);

    internal static TextureSnapshotResult SnapshotTextures(
        UndertaleData data,
        string inputName,
        List<WorkerReport> reports)
    {
        var snapshots = new List<AssetCorrelation.TextureSnapshot>();
        var incomplete = new HashSet<int>();
        for (int textureIndex = 0; textureIndex < data.EmbeddedTextures.Count; textureIndex++)
        {
            string imageHash;
            try
            {
                imageHash = HashTexture(data.EmbeddedTextures[textureIndex], inputName, textureIndex);
            }
            catch (InvalidDataException)
            {
                reports.Add(new WorkerReport { Reason = "MalformedTexturePage", Name = $"TXTR_{textureIndex}" });
                continue;
            }

            List<UndertaleTexturePageItem> pageItems = FindTexturePageItems(data, textureIndex);
            var owners = new List<TextureOwner>();
            bool ownersComplete = CollectOwners(data, textureIndex, owners);
            if (!ownersComplete)
            {
                incomplete.Add(textureIndex);
                reports.Add(new WorkerReport { Reason = "MalformedTextureOwner", Name = $"TXTR_{textureIndex}" });
            }

            snapshots.Add(new AssetCorrelation.TextureSnapshot(
                textureIndex,
                imageHash,
                HashTexturePageGraph(pageItems, owners),
                owners.OrderBy(owner => owner.Type, StringComparer.Ordinal)
                    .ThenBy(owner => owner.Name, StringComparer.Ordinal)
                    .ThenBy(owner => owner.TexturePageItemSha256, StringComparer.Ordinal)
                    .Select(owner => new TexturePageOwnerSnapshot(owner.Type, owner.Name, owner.TexturePageItemSha256)).ToList()));
        }

        return new TextureSnapshotResult(snapshots, incomplete);
    }

    internal static bool HasChanged(
        string baseTextureSha256,
        string patchedTextureSha256,
        string baseTexturePageGraphSha256,
        string patchedTexturePageGraphSha256) =>
        baseTextureSha256 != patchedTextureSha256 || baseTexturePageGraphSha256 != patchedTexturePageGraphSha256;

    private static string GetChangeReason(
        string baseTextureSha256,
        string patchedTextureSha256,
        string baseTexturePageGraphSha256,
        string patchedTexturePageGraphSha256) =>
        (baseTextureSha256 != patchedTextureSha256, baseTexturePageGraphSha256 != patchedTexturePageGraphSha256) switch
        {
            (true, true) => "TXTRAndTPAGChanged",
            (true, false) => "TXTRChanged",
            (false, true) => "TPAGChanged",
            _ => throw new InvalidOperationException("A texture change reason requires a changed TXTR or TPAG graph.")
        };

    internal static byte[] ExportFramePng(TextureWorker textureWorker, UndertaleTexturePageItem texturePageItem)
    {
        string path = Path.Combine(Path.GetTempPath(), $"SoulMod_UmtWorker_{Path.GetRandomFileName()}.png");
        try
        {
            textureWorker.ExportAsPNG(texturePageItem, path);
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

    private static byte[] ExportTexturePng(UndertaleData data, int textureIndex)
    {
        string path = Path.Combine(Path.GetTempPath(), $"SoulMod_UmtWorker_{Path.GetRandomFileName()}.png");
        try
        {
            using var textureWorker = new TextureWorker();
            TextureWorker.SaveImageToFile(
                textureWorker.GetEmbeddedTexture(data.EmbeddedTextures[textureIndex]), path);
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

    private static List<TextureOwner> FindOwners(UndertaleData data, int textureIndex)
    {
        var owners = new List<TextureOwner>();
        CollectOwners(data, textureIndex, owners);
        return owners.OrderBy(owner => owner.Type, StringComparer.Ordinal)
            .ThenBy(owner => owner.Name, StringComparer.Ordinal)
            .ThenBy(owner => owner.TexturePageItemIndex).ToList();
    }

    private static bool CollectOwners(UndertaleData data, int textureIndex, List<TextureOwner> owners)
    {
        var texturePageIndices = new Dictionary<UndertaleTexturePageItem, int>();
        for (int index = 0; index < data.TexturePageItems.Count; index++)
        {
            UndertaleTexturePageItem texturePageItem = data.TexturePageItems[index];
            if (texturePageItem.TexturePage is null)
            {
                continue;
            }
            if (data.EmbeddedTextures.IndexOf(texturePageItem.TexturePage) == textureIndex)
            {
                texturePageIndices.Add(texturePageItem, index);
            }
        }

        bool complete = true;
        foreach (UndertaleFont font in data.Fonts)
        {
            complete &= AddOwner(owners, texturePageIndices, font.Texture, "font", font.Name?.Content);
        }
        foreach (UndertaleBackground background in data.Backgrounds)
        {
            complete &= AddOwner(owners, texturePageIndices, background.Texture, "background", background.Name?.Content);
        }
        foreach (UndertaleSprite sprite in data.Sprites)
        {
            foreach (UndertaleSprite.TextureEntry textureEntry in sprite.Textures)
            {
                complete &= AddOwner(owners, texturePageIndices, textureEntry.Texture, "sprite", sprite.Name?.Content);
            }
        }

        return complete;
    }

    private static List<UndertaleTexturePageItem> FindTexturePageItems(UndertaleData data, int textureIndex) =>
        data.TexturePageItems.Where(texturePageItem => texturePageItem.TexturePage is not null &&
            data.EmbeddedTextures.IndexOf(texturePageItem.TexturePage) == textureIndex).ToList();

    private static bool AddOwner(
        List<TextureOwner> owners,
        IReadOnlyDictionary<UndertaleTexturePageItem, int> texturePageIndices,
        UndertaleTexturePageItem? texturePageItem,
        string type,
        string? name)
    {
        if (texturePageItem is null || !texturePageIndices.TryGetValue(texturePageItem, out int texturePageItemIndex))
        {
            return true;
        }
        if (string.IsNullOrWhiteSpace(name))
        {
            return false;
        }

        owners.Add(new TextureOwner
        {
            Type = type,
            Name = name,
            TexturePageItemIndex = texturePageItemIndex,
            TexturePageItemSha256 = HashTexturePageItem(texturePageItem)
        });
        return true;
    }

    private static string HashTexture(UndertaleEmbeddedTexture texture, string inputName, int textureIndex)
    {
        if (texture.TextureData?.Image is null)
        {
            throw new InvalidDataException($"{inputName} TXTR {textureIndex} has no texture blob.");
        }

        using var textureWorker = new TextureWorker();
        return HashBytes(textureWorker.GetEmbeddedTexture(texture).ToByteArray());
    }

    internal static string HashTexturePageItem(UndertaleTexturePageItem texturePageItem) => HashBytes(
        JsonSerializer.SerializeToUtf8Bytes(new TexturePageItemSnapshot(
            texturePageItem.SourceX,
            texturePageItem.SourceY,
            texturePageItem.SourceWidth,
            texturePageItem.SourceHeight,
            texturePageItem.TargetX,
            texturePageItem.TargetY,
            texturePageItem.TargetWidth,
            texturePageItem.TargetHeight,
            texturePageItem.BoundingWidth,
            texturePageItem.BoundingHeight)));

    private static string HashTexturePageGraph(
        IEnumerable<UndertaleTexturePageItem> texturePageItems,
        IEnumerable<TextureOwner> owners) => HashBytes(
        JsonSerializer.SerializeToUtf8Bytes(new TexturePageGraphSnapshot(
            texturePageItems.Select(HashTexturePageItem).OrderBy(hash => hash, StringComparer.Ordinal).ToList(),
            owners.OrderBy(owner => owner.Type, StringComparer.Ordinal)
                .ThenBy(owner => owner.Name, StringComparer.Ordinal)
                .ThenBy(owner => owner.TexturePageItemSha256, StringComparer.Ordinal)
                .Select(owner => new TexturePageOwnerSnapshot(owner.Type, owner.Name, owner.TexturePageItemSha256)).ToList())));

    private static string HashBytes(byte[] bytes) => Convert.ToHexString(SHA256.HashData(bytes)).ToLowerInvariant();
}

internal sealed record TexturePageItemSnapshot(
    ushort SourceX,
    ushort SourceY,
    ushort SourceWidth,
    ushort SourceHeight,
    ushort TargetX,
    ushort TargetY,
    ushort TargetWidth,
    ushort TargetHeight,
    ushort BoundingWidth,
    ushort BoundingHeight);

internal sealed record TexturePageOwnerSnapshot(string Type, string Name, string TexturePageItemSha256);
internal sealed record TexturePageGraphSnapshot(List<string> TexturePageItemSha256, List<TexturePageOwnerSnapshot> Owners);
