using System.IO;
using Xunit;
using SoulMod.GameMakerDiff;
using SoulMod.Importer.XDelta;

namespace SoulMod.Converter.Tests;

public class DiffTests
{
    [Fact]
    public void SHA256_Calculation_IsCorrect()
    {
        byte[] testBytes = System.Text.Encoding.UTF8.GetBytes("UTDT SoulMod Test");
        using var ms = new MemoryStream(testBytes);

        string hash = GameMakerDiffer.ComputeSha256(ms);
        Assert.NotNull(hash);
        Assert.Equal(64, hash.Length);
    }

    [Fact]
    public void CompareDataFiles_WhenInputsMatch_ReturnsNoOperationsWithoutWorker()
    {
        string path = Path.Combine(Path.GetTempPath(), $"SoulMod_Diff_{Path.GetRandomFileName()}.win");
        try
        {
            File.WriteAllBytes(path, [0x46, 0x4F, 0x52, 0x4D]);
            GameMakerDiffResult result = GameMakerDiffer.CompareDataFiles(path, path, new GameMakerDiffOptions());

            Assert.Empty(result.Operations);
            Assert.Empty(result.Assets);
            Assert.Equal("generated.mod", result.Manifest.Id);
            Assert.Equal("Generated Mod", result.Manifest.Name);
        }
        finally
        {
            if (File.Exists(path))
            {
                File.Delete(path);
            }
        }
    }

    [Fact]
    public void ConvertWorkerResult_WhenProtocolVersionIsStale_ThrowsWithoutEmittingOperations()
    {
        string staleJson = """
            {
              "protocolVersion": 4,
              "parserVersion": "undertalemodlib-0.8.4.1",
              "baseSha256": "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
              "patchedSha256": "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb",
              "resources": [],
              "baseCodes": [],
              "patchedCodes": [],
              "reports": [],
              "textureChanges": []
            }
            """;

        InvalidDataException exception = Assert.Throws<InvalidDataException>(() =>
            GameMakerDiffer.ConvertWorkerResultForTesting(staleJson, "fixture.stale-protocol", 100));

        Assert.Contains("did not match the request", exception.Message, StringComparison.Ordinal);
    }

    [Fact]
    public void ConvertWorkerResult_WhenFontDescriptorIsMalformed_EmitsManualReviewReportInsteadOfOperation()
    {
        string malformedFontJson = """
            {
              "protocolVersion": 5,
              "parserVersion": "undertalemodlib-0.8.4.1",
              "baseSha256": "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
              "patchedSha256": "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb",
              "resources": [
                {
                  "type": "font",
                  "name": "fnt_broken",
                  "changeKind": "replace",
                  "baseGraphSha256": "cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc",
                  "fontSize": 0,
                  "bold": false,
                  "italic": false,
                  "rangeFirst": 32,
                  "rangeLast": 127,
                  "metadata": {
                    "relativePath": "assets/fonts/fnt_broken.json",
                    "sha256": "dddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddd"
                  },
                  "atlas": {
                    "relativePath": "assets/fonts/fnt_broken.atlas.png",
                    "sha256": "eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee"
                  }
                }
              ],
              "baseCodes": [],
              "patchedCodes": [],
              "reports": [],
              "textureChanges": [],
              "sprites": [],
              "audio": []
            }
            """;

        GameMakerDiffResult result = GameMakerDiffer.ConvertWorkerResultForTesting(
            malformedFontJson, "fixture.malformed-font", 100);

        Assert.Empty(result.Operations);
        CodeDiffReport report = Assert.Single(result.Reports);
        Assert.Equal(CodeDiffReportKind.ManualReviewRequired, report.Kind);
        Assert.Equal("MalformedFontDescriptor", report.Reason);
        Assert.Equal("fnt_broken", report.Name);
    }

    [Fact]
    public void ConvertWorkerResult_WhenFontsChange_EmitsFontRegisterOperationsWithSelectors()
    {
        string fontJson = """
            {
              "protocolVersion": 5,
              "parserVersion": "undertalemodlib-0.8.4.1",
              "baseSha256": "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
              "patchedSha256": "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb",
              "resources": [
                {
                  "type": "font",
                  "name": "fnt_main",
                  "changeKind": "replace",
                  "baseGraphSha256": "cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc",
                  "fontSize": 12,
                  "bold": false,
                  "italic": false,
                  "rangeFirst": 32,
                  "rangeLast": 127,
                  "metadata": {
                    "relativePath": "assets/fonts/fnt_main.json",
                    "sha256": "dddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddd"
                  },
                  "atlas": {
                    "relativePath": "assets/fonts/fnt_main.atlas.png",
                    "sha256": "eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee"
                  }
                },
                {
                  "type": "font",
                  "name": "fnt_extra",
                  "changeKind": "add",
                  "fontSize": 10,
                  "bold": true,
                  "italic": false,
                  "rangeFirst": 32,
                  "rangeLast": 55203,
                  "metadata": {
                    "relativePath": "assets/fonts/fnt_extra.json",
                    "sha256": "ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff"
                  },
                  "atlas": {
                    "relativePath": "assets/fonts/fnt_extra.atlas.png",
                    "sha256": "1111111111111111111111111111111111111111111111111111111111111111"
                  }
                }
              ],
              "baseCodes": [],
              "patchedCodes": [],
              "reports": [],
              "textureChanges": [],
              "sprites": [],
              "audio": []
            }
            """;

        GameMakerDiffResult result = GameMakerDiffer.ConvertWorkerResultForTesting(
            fontJson, "fixture.font-register", 100);

        Assert.Equal(2, result.Operations.Count);
        SoulMod.Package.Operation replacement = Assert.Single(result.Operations,
            operation => operation.Target.Name == "fnt_main");
        Assert.Equal("font.register", replacement.OperationType);
        Assert.Equal("assets/fonts/fnt_main.json", replacement.AssetPath);
        Assert.NotNull(replacement.Precondition);
        Assert.Equal("cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc", replacement.Precondition.Sha256);
        Assert.NotNull(replacement.Selector);
        Assert.Equal(12, Assert.IsType<int>(replacement.Selector["size"]));
        Assert.Equal(false, Assert.IsType<bool>(replacement.Selector["bold"]));
        Assert.Equal(32, Assert.IsType<int>(replacement.Selector["first"]));
        Assert.Equal(127, Assert.IsType<int>(replacement.Selector["last"]));
        SoulMod.Package.Operation addition = Assert.Single(result.Operations,
            operation => operation.Target.Name == "fnt_extra");
        Assert.Equal("font.register", addition.OperationType);
        Assert.Null(addition.Precondition);
        Assert.Empty(result.TextureReports);
    }

    [Fact]
    public void PackDirectory_AcceptsEmittedAssetOperationsAndRejectsHashMismatch()
    {
        string temporaryRoot = Path.Combine(Path.GetTempPath(), $"SoulModAssetOps_{Path.GetRandomFileName()}");
        string packagePath = $"{temporaryRoot}.soulmod";
        try
        {
            Directory.CreateDirectory(Path.Combine(temporaryRoot, "assets"));
            var assets = new Dictionary<string, byte[]>
            {
                ["assets/spr.png"] = "sprite-bytes"u8.ToArray(),
                ["assets/spr-frame.png"] = "frame-bytes"u8.ToArray(),
                ["assets/tex.png"] = "texture-bytes"u8.ToArray(),
                ["assets/snd.bin"] = "audio-bytes"u8.ToArray(),
                ["assets/font.json"] = "font-meta"u8.ToArray()
            };
            foreach ((string path, byte[] content) in assets)
            {
                File.WriteAllBytes(Path.Combine(temporaryRoot, path), content);
            }
            File.WriteAllText(Path.Combine(temporaryRoot, "manifest.json"), """
                {"formatVersion":1,"id":"fixture.asset-ops","name":"Fixture","version":"1.0.0","targetFile":"data.win","targets":[{"id":"fixture","targetFile":"data.win"}],"operationsFile":"operations.json"}
                """);
            SoulMod.Package.Operation[] operations =
            [
                AssetOperation(SoulMod.Package.OperationKind.SpriteReplace, "op1", "sprite", "spr_hero", "assets/spr.png", assets),
                AssetOperation(SoulMod.Package.OperationKind.SpriteFrameReplace, "op2", "sprite", "spr_multi", "assets/spr-frame.png", assets,
                    new Dictionary<string, object> { ["frame"] = 1 }),
                AssetOperation(SoulMod.Package.OperationKind.TextureReplace, "op3", "texture", "TXTR_4", "assets/tex.png", assets),
                AssetOperation(SoulMod.Package.OperationKind.AudioReplace, "op4", "audio", "snd_music", "assets/snd.bin", assets),
                AssetOperation(SoulMod.Package.OperationKind.FontRegister, "op5", "font", "fnt_main", "assets/font.json", assets,
                    new Dictionary<string, object> { ["size"] = 12, ["bold"] = false, ["italic"] = false, ["first"] = 32, ["last"] = 127 })
            ];
            File.WriteAllText(Path.Combine(temporaryRoot, "operations.json"),
                System.Text.Json.JsonSerializer.Serialize(operations));

            SoulMod.Package.PackageBuilder.PackDirectory(temporaryRoot, packagePath);
            Assert.True(File.Exists(packagePath));

            File.WriteAllBytes(Path.Combine(temporaryRoot, "assets/snd.bin"), "tampered"u8.ToArray());
            Assert.Throws<InvalidDataException>(() =>
                SoulMod.Package.PackageBuilder.PackDirectory(temporaryRoot, packagePath));
        }
        finally
        {
            if (File.Exists(packagePath)) File.Delete(packagePath);
            if (Directory.Exists(temporaryRoot)) Directory.Delete(temporaryRoot, true);
        }
    }

    private static SoulMod.Package.Operation AssetOperation(
        SoulMod.Package.OperationKind kind,
        string id,
        string targetType,
        string targetName,
        string assetPath,
        IReadOnlyDictionary<string, byte[]> assets,
        Dictionary<string, object>? selector = null)
    {
        using System.Security.Cryptography.SHA256 sha = System.Security.Cryptography.SHA256.Create();
        string hash = Convert.ToHexString(sha.ComputeHash(assets[assetPath])).ToLowerInvariant();
        return new SoulMod.Package.Operation
        {
            Id = id,
            ModId = "fixture.asset-ops",
            Kind = kind,
            Target = new SoulMod.Package.OperationTarget { Type = targetType, Name = targetName },
            AssetPath = assetPath,
            AssetSha256 = hash,
            Selector = selector,
            Priority = 100,
            Reads = [$"{targetType}:{targetName}", $"asset:{assetPath}"],
            Writes = [$"{targetType}:{targetName}"]
        };
    }

    [Fact]
    public void ImportOptions_DefaultToNeutralGeneratedMetadata()
    {
        var options = new XDeltaImporterOptions
        {
            XDeltaExecutablePath = "xdelta3.exe",
            BaseDataWinPath = "base.win",
            PatchFilePath = "patch.xdelta",
            OutputSoulModPath = "output.soulmod"
        };

        Assert.Equal("generated.mod", options.ModId);
        Assert.Equal("Generated Mod", options.ModName);
    }

}
