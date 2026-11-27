using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
using System.Text.Json.Serialization;

namespace SoulMod.Package;

public enum CompatibilityStatus
{
    Exact,
    Compatible,
    Partial,
    Incompatible,
    InvalidInput
}

public enum CompatibilityTargetStatus
{
    Exact,
    Remapped,
    Missing,
    MissingFingerprint,
    ChangedFingerprint
}

public sealed record GameFingerprint(
    [property: JsonPropertyName("executableSha256")] string? ExecutableSha256,
    [property: JsonPropertyName("engineSymbolSha256")] string? EngineSymbolSha256,
    [property: JsonPropertyName("engine")] string? Engine);

public sealed record CompatibilityTargetResolution(
    [property: JsonPropertyName("id")] string Id,
    [property: JsonPropertyName("status")] CompatibilityTargetStatus Status,
    [property: JsonPropertyName("declaredPath")] string DeclaredPath,
    [property: JsonPropertyName("resolvedPath")] string? ResolvedPath,
    [property: JsonPropertyName("declaredSha256")] string? DeclaredSha256,
    [property: JsonPropertyName("actualSha256")] string? ActualSha256);

public sealed record CompatibilityCheckResult(
    [property: JsonPropertyName("status")] CompatibilityStatus Status,
    [property: JsonPropertyName("message")] string Message,
    [property: JsonPropertyName("game")] GameFingerprint? Game,
    [property: JsonPropertyName("targets")] IReadOnlyList<CompatibilityTargetResolution> Targets);

public static class CompatibilityResolver
{
    private static readonly Regex EngineSymbol = new(@"(draw_text[a-zA-Z0-9_]*|draw_set_[a-zA-Z0-9_]*|font_[a-zA-Z0-9_]*|gml_[a-zA-Z0-9_]+)", RegexOptions.Compiled);

    public static CompatibilityCheckResult Check(Manifest manifest, string gameDirectory)
    {
        if (string.IsNullOrWhiteSpace(gameDirectory) || !Directory.Exists(gameDirectory))
        {
            return new CompatibilityCheckResult(CompatibilityStatus.InvalidInput, "Game directory does not exist.", null, []);
        }

        string root = Path.GetFullPath(gameDirectory);
        IReadOnlyList<string> files = Directory.EnumerateFiles(root, "*", SearchOption.AllDirectories)
            .Select(path => Path.GetFullPath(path))
            .Where(path => IsContained(root, path))
            .OrderBy(path => path, StringComparer.Ordinal)
            .ToArray();
        GameFingerprint game = InspectGame(files);
        CompatibilityTargetResolution[] targets = manifest.Targets
            .OrderBy(target => target.Id, StringComparer.Ordinal)
            .Select(target => ResolveTarget(root, files, target))
            .ToArray();
        CompatibilityStatus status = SelectStatus(targets);
        return new CompatibilityCheckResult(status, Message(status), game, targets);
    }

    private static GameFingerprint InspectGame(IReadOnlyList<string> files)
    {
        string? executable = files.FirstOrDefault(path => Path.GetExtension(path).Equals(".exe", StringComparison.OrdinalIgnoreCase));
        if (executable is null) return new GameFingerprint(null, null, null);

        byte[] contents = File.ReadAllBytes(executable);
        string[] symbols = EngineSymbol.Matches(Encoding.ASCII.GetString(contents))
            .Select(match => match.Value)
            .Distinct(StringComparer.Ordinal)
            .OrderBy(symbol => symbol, StringComparer.Ordinal)
            .ToArray();
        string? engineSymbolSha256 = symbols.Length == 0 ? null : Hash(Encoding.UTF8.GetBytes(string.Join('\n', symbols)));
        return new GameFingerprint(Hash(contents), engineSymbolSha256, engineSymbolSha256 is null ? null : "GameMaker");
    }

    private static CompatibilityTargetResolution ResolveTarget(string root, IReadOnlyList<string> files, CompatibilityTarget target)
    {
        if (target.TargetDataSha256 is null)
        {
            return new CompatibilityTargetResolution(target.Id, CompatibilityTargetStatus.MissingFingerprint, target.TargetFile, null, null, null);
        }

        string? exactPath = ResolveContainedPath(root, target.TargetFile);
        if (exactPath is not null && File.Exists(exactPath))
        {
            string actualSha256 = HashFile(exactPath);
            return new CompatibilityTargetResolution(target.Id,
                actualSha256.Equals(target.TargetDataSha256, StringComparison.OrdinalIgnoreCase) ? CompatibilityTargetStatus.Exact : CompatibilityTargetStatus.ChangedFingerprint,
                target.TargetFile, RelativePath(root, exactPath), target.TargetDataSha256, actualSha256);
        }

        string[] remaps = files.Where(path => Path.GetFileName(path).Equals(Path.GetFileName(target.TargetFile), StringComparison.OrdinalIgnoreCase))
            .Where(path => HashFile(path).Equals(target.TargetDataSha256, StringComparison.OrdinalIgnoreCase))
            .ToArray();
        return remaps.Length == 1
            ? new CompatibilityTargetResolution(target.Id, CompatibilityTargetStatus.Remapped, target.TargetFile, RelativePath(root, remaps[0]), target.TargetDataSha256, target.TargetDataSha256.ToLowerInvariant())
            : new CompatibilityTargetResolution(target.Id, CompatibilityTargetStatus.Missing, target.TargetFile, null, target.TargetDataSha256, null);
    }

    private static CompatibilityStatus SelectStatus(IReadOnlyList<CompatibilityTargetResolution> targets)
    {
        if (targets.Any(target => target.Status == CompatibilityTargetStatus.ChangedFingerprint)) return CompatibilityStatus.Incompatible;
        if (targets.Any(target => target.Status is CompatibilityTargetStatus.Missing or CompatibilityTargetStatus.MissingFingerprint)) return CompatibilityStatus.Partial;
        return targets.Any(target => target.Status == CompatibilityTargetStatus.Remapped) ? CompatibilityStatus.Compatible : CompatibilityStatus.Exact;
    }

    private static string Message(CompatibilityStatus status) => status switch
    {
        CompatibilityStatus.Exact => "All declared target fingerprints match.",
        CompatibilityStatus.Compatible => "All declared targets resolved through deterministic name and fingerprint remapping.",
        CompatibilityStatus.Partial => "One or more targets could not be resolved safely.",
        CompatibilityStatus.Incompatible => "A declared target exists but has a changed fingerprint.",
        CompatibilityStatus.InvalidInput => "Game directory does not exist.",
        _ => throw new ArgumentOutOfRangeException(nameof(status))
    };

    private static string? ResolveContainedPath(string root, string relativePath)
    {
        string candidate = Path.GetFullPath(Path.Combine(root, relativePath));
        return IsContained(root, candidate) ? candidate : null;
    }

    private static bool IsContained(string root, string path) => path.StartsWith(root + Path.DirectorySeparatorChar, StringComparison.Ordinal) || path.Equals(root, StringComparison.Ordinal);

    private static string RelativePath(string root, string path) => Path.GetRelativePath(root, path).Replace(Path.DirectorySeparatorChar, '/');

    private static string HashFile(string path)
    {
        using FileStream stream = File.OpenRead(path);
        return Hash(stream);
    }

    private static string Hash(Stream stream) => Convert.ToHexString(SHA256.HashData(stream)).ToLowerInvariant();

    private static string Hash(byte[] bytes) => Convert.ToHexString(SHA256.HashData(bytes)).ToLowerInvariant();
}
