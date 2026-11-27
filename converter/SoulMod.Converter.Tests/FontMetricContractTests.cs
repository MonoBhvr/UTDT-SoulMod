using System.Security.Cryptography;
using System.Text.Json;
using SoulMod.Package;
using Xunit;

namespace SoulMod.Converter.Tests;

public sealed class FontMetricContractTests
{
    [Fact]
    public void Shared_schema_declares_optional_font_metric_bounds()
    {
        string schemaPath = FindRepositoryPath("shared", "schema", "operations.schema.json");
        using JsonDocument schema = JsonDocument.Parse(File.ReadAllText(schemaPath));
        JsonElement properties = schema.RootElement.GetProperty("$defs").GetProperty("fontSelector").GetProperty("properties");

        Assert.Equal(1, properties.GetProperty("advance").GetProperty("minimum").GetInt32());
        Assert.Equal(32767, properties.GetProperty("advance").GetProperty("maximum").GetInt32());
        Assert.Equal(1, properties.GetProperty("width").GetProperty("minimum").GetInt32());
        Assert.Equal(32767, properties.GetProperty("width").GetProperty("maximum").GetInt32());
        Assert.Equal(1, properties.GetProperty("lineHeight").GetProperty("minimum").GetInt32());
        Assert.Equal(32767, properties.GetProperty("lineHeight").GetProperty("maximum").GetInt32());
        Assert.Equal(-32768, properties.GetProperty("offsetY").GetProperty("minimum").GetInt32());
        Assert.Equal(32767, properties.GetProperty("offsetY").GetProperty("maximum").GetInt32());
        Assert.DoesNotContain("advance", schema.RootElement.GetProperty("$defs").GetProperty("fontSelector").GetProperty("required").EnumerateArray().Select(value => value.GetString()));
    }

    [Fact]
    public void PackDirectory_accepts_font_metrics_when_every_override_is_in_range()
    {
        using FontPackageFixture fixture = new(new Dictionary<string, object>
        {
            ["advance"] = 14,
            ["width"] = 12,
            ["lineHeight"] = 18,
            ["offsetY"] = 0,
        });

        PackageBuilder.PackDirectory(fixture.DirectoryPath, fixture.ArchivePath);

        PackageDocument package = PackageBuilder.ReadPackageFromZip(fixture.ArchivePath);
        Assert.Single(package.Operations);
    }

    [Fact]
    public void PackDirectory_accepts_font_selector_when_metric_overrides_are_omitted()
    {
        using FontPackageFixture fixture = new();

        PackageBuilder.PackDirectory(fixture.DirectoryPath, fixture.ArchivePath);

        PackageDocument package = PackageBuilder.ReadPackageFromZip(fixture.ArchivePath);
        Assert.Single(package.Operations);
    }

    [Theory]
    [InlineData("advance", 0)]
    [InlineData("advance", 32768)]
    [InlineData("width", 0)]
    [InlineData("width", 32768)]
    [InlineData("lineHeight", 0)]
    [InlineData("lineHeight", 32768)]
    [InlineData("offsetY", -32769)]
    [InlineData("offsetY", 32768)]
    public void PackDirectory_rejects_font_metric_when_value_is_out_of_range(string field, int value)
    {
        using FontPackageFixture fixture = new(new Dictionary<string, object> { [field] = value });

        InvalidDataException error = Assert.Throws<InvalidDataException>(
            () => PackageBuilder.PackDirectory(fixture.DirectoryPath, fixture.ArchivePath));

        Assert.Contains(field, error.Message, StringComparison.Ordinal);
    }

    private sealed class FontPackageFixture : IDisposable
    {
        public FontPackageFixture(IReadOnlyDictionary<string, object>? metrics = null)
        {
            DirectoryPath = Path.Combine(Path.GetTempPath(), $"SoulModFontMetrics_{Path.GetRandomFileName()}");
            ArchivePath = $"{DirectoryPath}.soulmod";
            Directory.CreateDirectory(Path.Combine(DirectoryPath, "assets"));
            byte[] fontBytes = "font-metric-fixture"u8.ToArray();
            File.WriteAllBytes(Path.Combine(DirectoryPath, "assets", "font.ttf"), fontBytes);
            File.WriteAllText(Path.Combine(DirectoryPath, "manifest.json"), JsonSerializer.Serialize(new
            {
                formatVersion = 1,
                id = "font.metric.fixture",
                name = "Font metric fixture",
                version = "1.0.0",
                targetFile = "data.win",
                targets = new[] { new { id = "deltarune.chapter1", targetFile = "data.win" } },
                operationsFile = "operations.json",
            }));

            Dictionary<string, object> selector = new()
            {
                ["size"] = 10,
                ["bold"] = false,
                ["italic"] = false,
                ["first"] = 32,
                ["last"] = 55203,
            };
            if (metrics is not null)
            {
                foreach ((string key, object metricValue) in metrics) selector[key] = metricValue;
            }

            File.WriteAllText(Path.Combine(DirectoryPath, "operations.json"), JsonSerializer.Serialize(new[]
            {
                new
                {
                    id = "font.metric.register",
                    operationVersion = 1,
                    modId = "font.metric.fixture",
                    target = new { type = "font", name = "soulmod.galmuri" },
                    operation = "font.register",
                    selector,
                    assetPath = "assets/font.ttf",
                    assetSha256 = Convert.ToHexString(SHA256.HashData(fontBytes)).ToLowerInvariant(),
                    reads = new[] { "asset:assets/font.ttf" },
                    writes = new[] { "font:soulmod.galmuri" },
                },
            }));
        }

        public string DirectoryPath { get; }
        public string ArchivePath { get; }

        public void Dispose()
        {
            if (File.Exists(ArchivePath)) File.Delete(ArchivePath);
            if (Directory.Exists(DirectoryPath)) Directory.Delete(DirectoryPath, true);
        }
    }

    private static string FindRepositoryPath(params string[] relativeSegments)
    {
        for (DirectoryInfo? current = new(AppContext.BaseDirectory); current is not null; current = current.Parent)
        {
            if (Directory.Exists(Path.Combine(current.FullName, "shared", "schema")))
            {
                return Path.Combine([current.FullName, .. relativeSegments]);
            }
        }

        throw new DirectoryNotFoundException("Could not locate the repository root.");
    }
}
