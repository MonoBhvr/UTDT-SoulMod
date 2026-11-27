using SoulMod.Launcher;
using Xunit;

namespace SoulMod.Launcher.Tests;

public sealed class GamePathDetectorTests
{
    [Fact]
    public void Detect_returns_manual_fallback_when_HKCU_SteamPath_is_absent()
    {
        using TestFileSystem fileSystem = new();
        GamePathDetectionResult result = new GamePathDetector(new FakeSteamRegistry(null), fileSystem).Detect();

        Assert.IsType<GamePathDetectionResult.ManualPathRequired>(result);
    }

    [Fact]
    public void Detect_returns_default_library_install_when_executable_exists()
    {
        using TestFileSystem fileSystem = new();
        string steamPath = fileSystem.CreateDirectory("Steam");
        string expected = fileSystem.CreateGameInstall(Path.Combine(steamPath, "steamapps", "common", "DELTARUNE"));

        GamePathDetectionResult result = new GamePathDetector(new FakeSteamRegistry(steamPath), fileSystem).Detect();

        GamePathDetectionResult.Detected detected = Assert.IsType<GamePathDetectionResult.Detected>(result);
        Assert.Equal(GamePathDetectionSource.DefaultSteamLibrary, detected.Source);
        Assert.Equal(expected, detected.InstallPath);
    }

    [Fact]
    public void Detect_resolves_escaped_path_from_additional_library()
    {
        using TestFileSystem fileSystem = new();
        string steamPath = fileSystem.CreateDirectory("Steam");
        string libraryPath = fileSystem.CreateDirectory("Games\\SteamLibrary");
        string expected = fileSystem.CreateGameInstall(Path.Combine(libraryPath, "steamapps", "common", "DELTARUNE"));
        string escapedLibraryPath = libraryPath.Replace("\\", "\\\\", StringComparison.Ordinal);
        fileSystem.WriteSteamLibraryFolders(steamPath, $"\"libraryfolders\"\n{{\n    \"0\" {{ \"path\" \"{escapedLibraryPath}\" }}\n}}");

        GamePathDetectionResult result = new GamePathDetector(new FakeSteamRegistry(steamPath), fileSystem).Detect();

        GamePathDetectionResult.Detected detected = Assert.IsType<GamePathDetectionResult.Detected>(result);
        Assert.Equal(GamePathDetectionSource.AdditionalSteamLibrary, detected.Source);
        Assert.Equal(expected, detected.InstallPath);
    }

    [Fact]
    public void Detect_requires_manual_path_when_multiple_additional_libraries_match()
    {
        using TestFileSystem fileSystem = new();
        string steamPath = fileSystem.CreateDirectory("Steam");
        string laterLibrary = fileSystem.CreateDirectory("Library-Z");
        string earlierLibrary = fileSystem.CreateDirectory("Library-A");
        fileSystem.CreateGameInstall(Path.Combine(earlierLibrary, "steamapps", "common", "DELTARUNE"));
        fileSystem.CreateGameInstall(Path.Combine(laterLibrary, "steamapps", "common", "DELTARUNE"));
        string escapedLaterLibrary = laterLibrary.Replace("\\", "\\\\", StringComparison.Ordinal);
        string escapedEarlierLibrary = earlierLibrary.Replace("\\", "\\\\", StringComparison.Ordinal);
        fileSystem.WriteSteamLibraryFolders(steamPath, $"\"libraryfolders\" {{ \"1\" {{ \"path\" \"{escapedLaterLibrary}\" }} \"2\" {{ \"path\" \"{escapedEarlierLibrary}\" }} }}");

        GamePathDetectionResult result = new GamePathDetector(new FakeSteamRegistry(steamPath), fileSystem).Detect();

        GamePathDetectionResult.ManualPathRequired manual = Assert.IsType<GamePathDetectionResult.ManualPathRequired>(result);
        Assert.Equal(GamePathDetectionFailureReason.AmbiguousInstall, manual.Reason);
    }

    [Fact]
    public void Detect_returns_manual_fallback_when_libraryfolders_vdf_is_malformed()
    {
        using TestFileSystem fileSystem = new();
        string steamPath = fileSystem.CreateDirectory("Steam");
        fileSystem.WriteSteamLibraryFolders(steamPath, "\"libraryfolders\" { \"1\" { \"path\" \"broken }");

        GamePathDetectionResult result = new GamePathDetector(new FakeSteamRegistry(steamPath), fileSystem).Detect();

        Assert.IsType<GamePathDetectionResult.ManualPathRequired>(result);
    }

    [Fact]
    public void Detect_returns_manual_fallback_when_libraryfolders_vdf_has_an_invalid_escape()
    {
        using TestFileSystem fileSystem = new();
        string steamPath = fileSystem.CreateDirectory("Steam");
        fileSystem.WriteSteamLibraryFolders(steamPath, "\"libraryfolders\" { \"1\" { \"path\" \"C:\\invalid\" } }");

        GamePathDetectionResult result = new GamePathDetector(new FakeSteamRegistry(steamPath), fileSystem).Detect();

        GamePathDetectionResult.ManualPathRequired manual = Assert.IsType<GamePathDetectionResult.ManualPathRequired>(result);
        Assert.Equal(GamePathDetectionFailureReason.LibraryFoldersMalformed, manual.Reason);
    }

    [Fact]
    public void Detect_returns_manual_fallback_when_no_library_contains_Deltarune()
    {
        using TestFileSystem fileSystem = new();
        string steamPath = fileSystem.CreateDirectory("Steam");
        string libraryPath = fileSystem.CreateDirectory("Library");
        string escapedLibraryPath = libraryPath.Replace("\\", "\\\\", StringComparison.Ordinal);
        fileSystem.WriteSteamLibraryFolders(steamPath, $"\"libraryfolders\" {{ \"1\" {{ \"path\" \"{escapedLibraryPath}\" }} }}");

        GamePathDetectionResult result = new GamePathDetector(new FakeSteamRegistry(steamPath), fileSystem).Detect();

        Assert.IsType<GamePathDetectionResult.ManualPathRequired>(result);
    }

    [Fact]
    public void Detect_resolves_legacy_libraryfolders_path_value()
    {
        using TestFileSystem fileSystem = new();
        string steamPath = fileSystem.CreateDirectory("Steam");
        string libraryPath = fileSystem.CreateDirectory("LegacyLibrary");
        string expected = fileSystem.CreateGameInstall(Path.Combine(libraryPath, "steamapps", "common", "DELTARUNE"));
        string escapedLibraryPath = libraryPath.Replace("\\", "\\\\", StringComparison.Ordinal);
        fileSystem.WriteSteamLibraryFolders(steamPath, $"\"libraryfolders\" {{ \"1\" \"{escapedLibraryPath}\" }}");

        GamePathDetectionResult result = new GamePathDetector(new FakeSteamRegistry(steamPath), fileSystem).Detect();

        GamePathDetectionResult.Detected detected = Assert.IsType<GamePathDetectionResult.Detected>(result);
        Assert.Equal(expected, detected.InstallPath);
    }

    private sealed class FakeSteamRegistry(string? steamPath) : ISteamRegistry
    {
        public string? ReadSteamPath() => steamPath;
    }

    private sealed class TestFileSystem : IGamePathFileSystem, IDisposable
    {
        private readonly string _root = Path.Combine(Path.GetTempPath(), "soulmod-game-path-" + Guid.NewGuid().ToString("N"));

        public TestFileSystem() => Directory.CreateDirectory(_root);

        public string CreateDirectory(string relativePath)
        {
            string path = Path.Combine(_root, relativePath);
            Directory.CreateDirectory(path);
            return Path.GetFullPath(path);
        }

        public string CreateGameInstall(string path)
        {
            Directory.CreateDirectory(path);
            File.WriteAllText(Path.Combine(path, "DELTARUNE.exe"), "test executable");
            return Path.GetFullPath(path);
        }

        public void WriteSteamLibraryFolders(string steamPath, string contents)
        {
            string steamApps = Path.Combine(steamPath, "steamapps");
            Directory.CreateDirectory(steamApps);
            File.WriteAllText(Path.Combine(steamApps, "libraryfolders.vdf"), contents);
        }

        public bool FileExists(string path) => File.Exists(path);
        public string ReadAllText(string path) => File.ReadAllText(path);
        public void Dispose() => Directory.Delete(_root, recursive: true);
    }
}
