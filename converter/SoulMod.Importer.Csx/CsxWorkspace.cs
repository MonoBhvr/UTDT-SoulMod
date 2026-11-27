using System.Security.Cryptography;

namespace SoulMod.Importer.Csx;

internal sealed class CsxWorkspace : IDisposable
{
    private readonly string _root;
    private readonly Dictionary<string, string> _initialFiles;
    internal string Root => _root;
    internal string ScriptPath { get; }
    internal string BasePath { get; }
    internal string TargetPath { get; }
    internal string SandboxRootPath => Path.Combine(_root, "sandbox-root");

    internal CsxWorkspace(string scriptPath, string basePath)
    {
        _root = Path.Combine(Path.GetTempPath(), "soulmod-csx-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(_root);
        ScriptPath = Path.Combine(_root, "trusted.csx");
        BasePath = Path.Combine(_root, "data.win");
        TargetPath = Path.Combine(_root, "patched-data.win");
        Directory.CreateDirectory(SandboxRootPath);
        File.Copy(scriptPath, ScriptPath);
        File.Copy(basePath, BasePath);
        _initialFiles = Snapshot();
    }

    internal bool HasEscapeOrUnexpectedFileChanges(out string detail)
    {
        Dictionary<string, string> after = Snapshot();
        IEnumerable<string> unexpected = after.Keys.Except(_initialFiles.Keys.Append("patched-data.win"), StringComparer.Ordinal);
        if (unexpected.FirstOrDefault() is string unexpectedPath)
        {
            detail = unexpectedPath;
            return true;
        }

        foreach ((string path, string hash) in _initialFiles)
        {
            if (!after.TryGetValue(path, out string? currentHash) || !string.Equals(hash, currentHash, StringComparison.Ordinal))
            {
                detail = path;
                return true;
            }
        }

        detail = string.Empty;
        return false;
    }

    public void Dispose()
    {
        if (Directory.Exists(_root)) Directory.Delete(_root, recursive: true);
    }

    private Dictionary<string, string> Snapshot() => Directory.EnumerateFiles(_root, "*", SearchOption.AllDirectories)
        .ToDictionary(path => Path.GetRelativePath(_root, path), HashFile, StringComparer.Ordinal);

    private static string HashFile(string path)
    {
        using FileStream stream = File.OpenRead(path);
        return Convert.ToHexString(SHA256.HashData(stream)).ToLowerInvariant();
    }
}
