using Microsoft.Win32;

namespace SoulMod.Launcher;

public enum GamePathDetectionSource
{
    DefaultSteamLibrary,
    AdditionalSteamLibrary,
}

public enum GamePathDetectionFailureReason
{
    SteamPathUnavailable,
    SteamPathInvalid,
    LibraryFoldersMissing,
    LibraryFoldersMalformed,
    GameNotFound,
    AmbiguousInstall,
}

public abstract record GamePathDetectionResult
{
    private GamePathDetectionResult() { }

    public sealed record Detected(string InstallPath, GamePathDetectionSource Source) : GamePathDetectionResult;
    public sealed record ManualPathRequired(GamePathDetectionFailureReason Reason, string Message) : GamePathDetectionResult;
}

public interface ISteamRegistry
{
    string? ReadSteamPath();
}

public interface IGamePathFileSystem
{
    bool FileExists(string path);
    string ReadAllText(string path);
}

public sealed class GamePathDetector(ISteamRegistry registry, IGamePathFileSystem fileSystem)
{
    private const string SteamRegistrySubKey = @"Software\Valve\Steam";
    private const string SteamPathValueName = "SteamPath";
    private const string GameDirectoryName = "DELTARUNE";
    private const string GameExecutableName = "DELTARUNE.exe";

    public GamePathDetector() : this(new CurrentUserSteamRegistry(), new PhysicalGamePathFileSystem()) { }

    public GamePathDetectionResult Detect()
    {
        string? steamPath = registry.ReadSteamPath();
        if (string.IsNullOrWhiteSpace(steamPath))
            return Manual(GamePathDetectionFailureReason.SteamPathUnavailable, "SteamPath is unavailable from HKCU.");

        string normalizedSteamPath;
        try
        {
            normalizedSteamPath = Path.GetFullPath(steamPath);
        }
        catch (Exception)
        {
            return Manual(GamePathDetectionFailureReason.SteamPathInvalid, "SteamPath is not a usable path.");
        }

        string defaultInstall = InstallPathForLibrary(normalizedSteamPath);
        if (HasGameExecutable(defaultInstall))
            return new GamePathDetectionResult.Detected(defaultInstall, GamePathDetectionSource.DefaultSteamLibrary);

        string libraryFoldersPath = Path.Combine(normalizedSteamPath, "steamapps", "libraryfolders.vdf");
        if (!fileSystem.FileExists(libraryFoldersPath))
            return Manual(GamePathDetectionFailureReason.LibraryFoldersMissing, "Steam libraryfolders.vdf is unavailable.");

        IReadOnlyList<string> libraries;
        try
        {
            libraries = SteamLibraryFoldersVdf.Parse(fileSystem.ReadAllText(libraryFoldersPath));
        }
        catch (FormatException)
        {
            return Manual(GamePathDetectionFailureReason.LibraryFoldersMalformed, "Steam libraryfolders.vdf is malformed.");
        }
        catch (IOException)
        {
            return Manual(GamePathDetectionFailureReason.LibraryFoldersMissing, "Steam libraryfolders.vdf cannot be read.");
        }
        catch (UnauthorizedAccessException)
        {
            return Manual(GamePathDetectionFailureReason.LibraryFoldersMissing, "Steam libraryfolders.vdf cannot be read.");
        }

        string[] matches = libraries
            .Select(NormalizePath)
            .Where(path => path is not null)
            .Cast<string>()
            .Distinct(PathComparer)
            .OrderBy(path => path, StringComparer.Ordinal)
            .Select(InstallPathForLibrary)
            .Where(HasGameExecutable)
            .ToArray();

        return matches.Length switch
        {
            0 => Manual(GamePathDetectionFailureReason.GameNotFound, "DELTARUNE was not found in configured Steam libraries."),
            1 => new GamePathDetectionResult.Detected(matches[0], GamePathDetectionSource.AdditionalSteamLibrary),
            _ => Manual(GamePathDetectionFailureReason.AmbiguousInstall, "Multiple DELTARUNE installs were found; choose one manually."),
        };
    }

    private static StringComparer PathComparer => OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal;

    private static GamePathDetectionResult.ManualPathRequired Manual(GamePathDetectionFailureReason reason, string message) => new(reason, message);

    private static string InstallPathForLibrary(string libraryPath) => Path.Combine(libraryPath, "steamapps", "common", GameDirectoryName);

    private bool HasGameExecutable(string installPath) => fileSystem.FileExists(Path.Combine(installPath, GameExecutableName));

    private static string? NormalizePath(string path)
    {
        try
        {
            return string.IsNullOrWhiteSpace(path) ? null : Path.GetFullPath(path);
        }
        catch (Exception)
        {
            return null;
        }
    }

    private sealed class CurrentUserSteamRegistry : ISteamRegistry
    {
        public string? ReadSteamPath()
        {
            if (!OperatingSystem.IsWindows()) return null;

            try
            {
                using RegistryKey? steamKey = Registry.CurrentUser.OpenSubKey(SteamRegistrySubKey, writable: false);
                return steamKey?.GetValue(SteamPathValueName) as string;
            }
            catch (Exception)
            {
                return null;
            }
        }
    }

    private sealed class PhysicalGamePathFileSystem : IGamePathFileSystem
    {
        public bool FileExists(string path) => File.Exists(path);
        public string ReadAllText(string path) => File.ReadAllText(path);
    }

    private static class SteamLibraryFoldersVdf
    {
        public static IReadOnlyList<string> Parse(string contents)
        {
            VdfObject root = new VdfParser(contents).ParseRoot();
            if (!root.Values.TryGetValue("libraryfolders", out VdfValue? libraryFolders) || libraryFolders is not VdfObject folders)
                throw new FormatException("libraryfolders root object is missing.");

            return folders.Values
                .OrderBy(pair => pair.Key, StringComparer.Ordinal)
                .Select(ExtractLibraryPath)
                .Where(path => path is not null)
                .Select(path => path!)
                .ToArray();
        }

        private static string? ExtractLibraryPath(KeyValuePair<string, VdfValue> folder) => folder.Value switch
        {
            VdfString path => path.Value,
            VdfObject values when values.Values.TryGetValue("path", out VdfValue? path) => (path as VdfString)?.Value,
            _ => null,
        };

        private abstract record VdfValue;
        private sealed record VdfString(string Value) : VdfValue;
        private sealed record VdfObject(IReadOnlyDictionary<string, VdfValue> Values) : VdfValue;

        private sealed class VdfParser(string contents)
        {
            private int _position;

            public VdfObject ParseRoot()
            {
                Dictionary<string, VdfValue> values = ParseObjectBody();
                SkipWhitespace();
                if (_position != contents.Length) throw new FormatException("Unexpected VDF content.");
                return new VdfObject(values);
            }

            private Dictionary<string, VdfValue> ParseObjectBody()
            {
                Dictionary<string, VdfValue> values = new(StringComparer.Ordinal);
                while (true)
                {
                    SkipWhitespace();
                    if (_position == contents.Length || contents[_position] == '}') return values;
                    string key = ParseQuotedString();
                    SkipWhitespace();
                    VdfValue value = _position < contents.Length && contents[_position] == '{'
                        ? ParseObject()
                        : new VdfString(ParseQuotedString());
                    if (!values.TryAdd(key, value)) throw new FormatException("Duplicate VDF key.");
                }
            }

            private VdfObject ParseObject()
            {
                _position++;
                Dictionary<string, VdfValue> values = ParseObjectBody();
                if (_position == contents.Length || contents[_position] != '}') throw new FormatException("Unclosed VDF object.");
                _position++;
                return new VdfObject(values);
            }

            private string ParseQuotedString()
            {
                if (_position == contents.Length || contents[_position++] != '"') throw new FormatException("Expected quoted VDF string.");
                System.Text.StringBuilder value = new();
                while (_position < contents.Length)
                {
                    char current = contents[_position++];
                    if (current == '"') return value.ToString();
                    if (current != '\\') { value.Append(current); continue; }
                    if (_position == contents.Length) throw new FormatException("Unfinished VDF escape.");
                    char escaped = contents[_position++];
                    value.Append(escaped switch { '\\' => '\\', '"' => '"', _ => throw new FormatException("Invalid VDF escape.") });
                }
                throw new FormatException("Unclosed VDF string.");
            }

            private void SkipWhitespace()
            {
                while (_position < contents.Length && char.IsWhiteSpace(contents[_position])) _position++;
            }
        }
    }
}
