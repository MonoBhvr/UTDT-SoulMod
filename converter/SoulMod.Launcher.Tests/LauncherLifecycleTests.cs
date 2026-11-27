using System.Security.Cryptography;
using SoulMod.ExecutionCopy;
using SoulMod.Launcher;
using SoulMod.Package;
using Xunit;
using ManagedExecutionCopy = SoulMod.ExecutionCopy.ExecutionCopy;

namespace SoulMod.Launcher.Tests;

public sealed class LauncherLifecycleTests
{
    [Fact]
    public void InstallAndRemove_launches_only_the_managed_copy_and_preserves_source()
    {
        using LauncherFixture fixture = new();
        LauncherService service = new(fixture.Runtime);

        LauncherOutcome.Launched launched = Assert.IsType<LauncherOutcome.Launched>(service.InstallAndLaunch(fixture.Request()));

        Assert.Equal(launched.Copy.ExecutablePath, fixture.Runtime.LaunchedExecutablePath);
        Assert.Equal(launched.Copy.ManagedRootPath, fixture.Runtime.DeployedRootPath);
        Assert.Equal(fixture.SourceFingerprint, fixture.SourceFingerprintNow());
        Assert.IsType<LauncherRemoveOutcome.Removed>(service.Remove(launched.Session));
        Assert.False(Directory.Exists(launched.Copy.ManagedRootPath));
    }

    [Fact]
    public void InstallAndLaunch_recovers_an_interrupted_owned_copy_before_installing()
    {
        using LauncherFixture fixture = new();
        fixture.CreateInterruptedManagedCopy();

        LauncherOutcome.Launched launched = Assert.IsType<LauncherOutcome.Launched>(new LauncherService(fixture.Runtime).InstallAndLaunch(fixture.Request()));

        Assert.True(File.Exists(launched.Copy.ExecutablePath));
        Assert.Equal(fixture.SourceFingerprint, fixture.SourceFingerprintNow());
    }

    [Fact]
    public void InstallAndLaunch_refuses_an_unowned_managed_root()
    {
        using LauncherFixture fixture = new();
        fixture.CreateUnownedManagedRoot();

        LauncherOutcome.Failed failed = Assert.IsType<LauncherOutcome.Failed>(new LauncherService(fixture.Runtime).InstallAndLaunch(fixture.Request()));

        Assert.Equal(LauncherFailureReason.ManagedRootUnowned, failed.Failure.Reason);
        Assert.True(File.Exists(fixture.UnownedSentinelPath));
    }

    [Fact]
    public void InstallAndLaunch_rejects_a_corrupt_package_without_copying_source()
    {
        using LauncherFixture fixture = new();

        LauncherOutcome.Failed failed = Assert.IsType<LauncherOutcome.Failed>(new LauncherService(fixture.Runtime).InstallAndLaunch(fixture.Request(fixture.CorruptArchivePath)));

        Assert.Equal(LauncherFailureReason.PackageInvalid, failed.Failure.Reason);
        Assert.False(Directory.Exists(fixture.ManagedRoot));
        Assert.Equal(fixture.SourceFingerprint, fixture.SourceFingerprintNow());
    }

    [Fact]
    public void InstallAndLaunch_blocks_an_incompatible_target_before_copying_source()
    {
        using LauncherFixture fixture = new();

        LauncherOutcome.Failed failed = Assert.IsType<LauncherOutcome.Failed>(new LauncherService(fixture.Runtime).InstallAndLaunch(fixture.Request(fixture.IncompatibleArchivePath)));

        Assert.Equal(LauncherFailureReason.IncompatibleTarget, failed.Failure.Reason);
        Assert.False(Directory.Exists(fixture.ManagedRoot));
        Assert.Equal(fixture.SourceFingerprint, fixture.SourceFingerprintNow());
    }

    [Fact]
    public void InstallAndLaunch_blocks_conflicting_profile_before_copying_source()
    {
        using LauncherFixture fixture = new();

        LauncherOutcome.Failed failed = Assert.IsType<LauncherOutcome.Failed>(new LauncherService(fixture.Runtime).InstallAndLaunch(fixture.Request(fixture.CompatibleArchivePath, fixture.ConflictingArchivePath)));

        Assert.Equal(LauncherFailureReason.ProfileConflict, failed.Failure.Reason);
        Assert.False(Directory.Exists(fixture.ManagedRoot));
        Assert.Equal(fixture.SourceFingerprint, fixture.SourceFingerprintNow());
    }

    [Fact]
    public void InstallAndLaunch_default_runtime_fails_closed_and_removes_managed_copy()
    {
        using LauncherFixture fixture = new();

        LauncherOutcome.Failed failed = Assert.IsType<LauncherOutcome.Failed>(new LauncherService().InstallAndLaunch(fixture.Request()));

        Assert.Equal(LauncherFailureReason.RuntimeDeploymentUnavailable, failed.Failure.Reason);
        Assert.False(Directory.Exists(fixture.ManagedRoot));
        Assert.Equal(fixture.SourceFingerprint, fixture.SourceFingerprintNow());
    }

    [Fact]
    public void DeployAndLaunch_requires_an_explicit_managed_aurie_driver_contract()
    {
        string? originalDriver = Environment.GetEnvironmentVariable("SOULMOD_AURIE_DRIVER_PATH");
        string? originalRoot = Environment.GetEnvironmentVariable("SOULMOD_AURIE_ROOT");
        string? originalRuntime = Environment.GetEnvironmentVariable("SOULMOD_RUNTIME_DLL_PATH");
        string? originalScenario = Environment.GetEnvironmentVariable("SOULMOD_SCENARIO_SCRIPT_PATH");
        try
        {
            Environment.SetEnvironmentVariable("SOULMOD_AURIE_DRIVER_PATH", null);
            Environment.SetEnvironmentVariable("SOULMOD_AURIE_ROOT", null);
            Environment.SetEnvironmentVariable("SOULMOD_RUNTIME_DLL_PATH", null);
            Environment.SetEnvironmentVariable("SOULMOD_SCENARIO_SCRIPT_PATH", null);

            InstallIntegrity integrity = new(new FileIntegrity("exe", "a"), new FileIntegrity("data", "b"), "manifest");
            ManagedExecutionCopy copy = new("C:\\managed", "C:\\managed\\DELTARUNE.exe", "C:\\managed\\data.win", integrity, integrity, integrity, "manifest", "run");

            LauncherDeploymentOutcome.Failed failed = Assert.IsType<LauncherDeploymentOutcome.Failed>(
                new ManagedLauncherRuntime().DeployAndLaunch(copy, []));

            Assert.Equal(LauncherFailureReason.RuntimeDeploymentUnavailable, failed.Failure.Reason);
            Assert.Contains("SOULMOD_AURIE_DRIVER_PATH", failed.Failure.Message, StringComparison.Ordinal);
        }
        finally
        {
            Environment.SetEnvironmentVariable("SOULMOD_AURIE_DRIVER_PATH", originalDriver);
            Environment.SetEnvironmentVariable("SOULMOD_AURIE_ROOT", originalRoot);
            Environment.SetEnvironmentVariable("SOULMOD_RUNTIME_DLL_PATH", originalRuntime);
            Environment.SetEnvironmentVariable("SOULMOD_SCENARIO_SCRIPT_PATH", originalScenario);
        }
    }

    [Fact]
    public void DeployAndLaunch_maps_a_generic_scenario_driver_failure()
    {
        if (!OperatingSystem.IsWindows())
            return;
        using TempDeploymentFixture fixture = new();
        fixture.ConfigureEnvironment();

        LauncherDeploymentOutcome.Failed failed = Assert.IsType<LauncherDeploymentOutcome.Failed>(
            new ManagedLauncherRuntime().DeployAndLaunch(fixture.Copy, []));

        Assert.Equal(LauncherFailureReason.RuntimeDeploymentFailed, failed.Failure.Reason);
        Assert.Contains("23", failed.Failure.Message, StringComparison.Ordinal);
    }

    [Fact]
    public void DeployAndLaunch_materializes_verified_packages_beside_the_runtime_module()
    {
        if (!OperatingSystem.IsWindows())
            return;
        using TempDeploymentFixture fixture = new();
        fixture.ConfigureEnvironment();

        _ = new ManagedLauncherRuntime().DeployAndLaunch(fixture.Copy, [fixture.PackageRoot]);

        string deployedPackage = Path.Combine(fixture.Copy.ManagedRootPath, "mods", "aurie", "mods", fixture.PackageRoot.CacheKey);
        Assert.True(File.Exists(Path.Combine(deployedPackage, "manifest.json")));
        Assert.True(File.Exists(Path.Combine(deployedPackage, ".soulmod-package-cache.json")));
        Assert.Equal(fixture.PackageRoot.ArchiveSha256, fixture.ReadDeployedArchiveSha256(deployedPackage));
    }
}

internal sealed class LauncherFixture : IDisposable
{
    private readonly string _root = Path.Combine(Path.GetTempPath(), "soulmod-launcher-" + Guid.NewGuid().ToString("N"));
    internal string SourceRoot { get; }
    internal string ManagedRoot { get; }
    internal string CompatibleArchivePath { get; }
    internal string ConflictingArchivePath { get; }
    internal string IncompatibleArchivePath { get; }
    internal string CorruptArchivePath { get; }
    internal string UnownedSentinelPath => Path.Combine(ManagedRoot, "user.txt");
    internal string SourceFingerprint { get; }
    internal FakeLauncherRuntime Runtime { get; }

    internal LauncherFixture()
    {
        SourceRoot = Path.Combine(_root, "source");
        ManagedRoot = Path.Combine(_root, "managed");
        Directory.CreateDirectory(SourceRoot);
        File.WriteAllText(Path.Combine(SourceRoot, "DELTARUNE.exe"), "exe");
        File.WriteAllText(Path.Combine(SourceRoot, "data.win"), "data");
        CompatibleArchivePath = Path.Combine(_root, "compatible.soulmod");
        ConflictingArchivePath = Path.Combine(_root, "conflict.soulmod");
        IncompatibleArchivePath = Path.Combine(_root, "incompatible.soulmod");
        CorruptArchivePath = Path.Combine(_root, "corrupt.soulmod");
        CreatePackage(CompatibleArchivePath);
        CreatePackage(ConflictingArchivePath);
        CreatePackage(IncompatibleArchivePath);
        File.WriteAllText(CorruptArchivePath, "not a zip");
        SourceFingerprint = SourceFingerprintNow();
        Runtime = new FakeLauncherRuntime();
    }

    internal LauncherRequest Request(params string[] archives) => new(SourceRoot, ManagedRoot,
        archives.Length == 0 ? [CompatibleArchivePath] : archives);

    internal void CreateInterruptedManagedCopy()
    {
        Directory.CreateDirectory(Path.Combine(_root, ".soulmod-staging-interrupted"));
    }

    internal void CreateUnownedManagedRoot()
    {
        Directory.CreateDirectory(ManagedRoot);
        File.WriteAllText(UnownedSentinelPath, "preserve");
    }

    internal string SourceFingerprintNow() => Hash(Path.Combine(SourceRoot, "DELTARUNE.exe")) + Hash(Path.Combine(SourceRoot, "data.win"));

    public void Dispose()
    {
        try { Directory.Delete(_root, recursive: true); }
        catch (IOException) { }
    }

    private void CreatePackage(string path)
    {
        string source = Path.Combine(_root, Path.GetFileNameWithoutExtension(path));
        Directory.CreateDirectory(source);
        string dataHash = Hash(Path.Combine(SourceRoot, "data.win")).ToLowerInvariant();
        File.WriteAllText(Path.Combine(source, "manifest.json"), $$"""{"formatVersion":1,"id":"launcher.fixture","name":"Launcher Fixture","version":"1.0.0","targetFile":"data.win","targets":[{"id":"fixture","targetFile":"data.win","targetDataSha256":"{{dataHash}}"}],"operationsFile":"operations.json"}""");
        File.WriteAllText(Path.Combine(source, "operations.json"), "[]");
        PackageBuilder.PackDirectory(source, path);
    }

    private static string Hash(string path) => Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(path)));
}

internal sealed class FakeLauncherRuntime : ILauncherRuntime
{
    internal string? DeployedRootPath { get; private set; }
    internal string? LaunchedExecutablePath { get; private set; }

    public LauncherPreparationOutcome Prepare(LauncherRequest request)
    {
        if (Directory.Exists(request.ManagedRootPath) && File.Exists(Path.Combine(request.ManagedRootPath, "user.txt")))
            return new LauncherPreparationOutcome.Failed(new LauncherFailure(LauncherFailureReason.ManagedRootUnowned, "unowned"));
        if (request.PackageArchives.Any(path => path.Contains("corrupt", StringComparison.Ordinal)))
            return new LauncherPreparationOutcome.Failed(new LauncherFailure(LauncherFailureReason.PackageInvalid, "corrupt"));
        if (request.PackageArchives.Any(path => path.Contains("incompatible", StringComparison.Ordinal)))
            return new LauncherPreparationOutcome.Failed(new LauncherFailure(LauncherFailureReason.IncompatibleTarget, "incompatible"));
        if (request.PackageArchives.Count > 1)
            return new LauncherPreparationOutcome.Failed(new LauncherFailure(LauncherFailureReason.ProfileConflict, "conflict"));

        foreach (string staging in Directory.EnumerateDirectories(Path.GetDirectoryName(request.ManagedRootPath)!, ".soulmod-staging-*"))
            Directory.Delete(staging, recursive: true);
        Directory.CreateDirectory(request.ManagedRootPath);
        File.Copy(Path.Combine(request.SourceInstallPath, request.ExecutableRelativePath), Path.Combine(request.ManagedRootPath, request.ExecutableRelativePath));
        File.Copy(Path.Combine(request.SourceInstallPath, request.DataWinRelativePath), Path.Combine(request.ManagedRootPath, request.DataWinRelativePath));
        File.WriteAllText(Path.Combine(request.ManagedRootPath, ".owned"), "SoulMod");
        InstallIntegrity integrity = new(new FileIntegrity("exe", "a"), new FileIntegrity("data", "b"), "c");
        ManagedExecutionCopy copy = new(request.ManagedRootPath, Path.Combine(request.ManagedRootPath, request.ExecutableRelativePath), Path.Combine(request.ManagedRootPath, request.DataWinRelativePath), integrity, integrity, integrity, "c", "run");
        return new LauncherPreparationOutcome.Prepared(copy, []);
    }

    public LauncherDeploymentOutcome DeployAndLaunch(ManagedExecutionCopy copy, IReadOnlyList<ResolvedPackageRoot> packages)
    {
        DeployedRootPath = copy.ManagedRootPath;
        LaunchedExecutablePath = copy.ExecutablePath;
        return new LauncherDeploymentOutcome.Launched();
    }

    public LauncherCleanupOutcome Remove(string managedRootPath, IReadOnlyList<string> cacheKeys)
    {
        if (Directory.Exists(managedRootPath)) Directory.Delete(managedRootPath, recursive: true);
        return new LauncherCleanupOutcome.Cleaned();
    }
}

internal sealed class TempDeploymentFixture : IDisposable
{
    private readonly string _root = Path.Combine(Path.GetTempPath(), "soulmod-launcher-deployment-" + Guid.NewGuid().ToString("N"));
    private readonly Dictionary<string, string?> _environment = new();

    internal ManagedExecutionCopy Copy { get; }
    internal ResolvedPackageRoot PackageRoot { get; }

    internal TempDeploymentFixture()
    {
        string managedRoot = Path.Combine(_root, "managed");
        string aurieRoot = Path.Combine(_root, "aurie");
        Directory.CreateDirectory(managedRoot);
        Directory.CreateDirectory(Path.Combine(aurieRoot, "Aurie", "x64", "Release"));
        Directory.CreateDirectory(Path.Combine(aurieRoot, "YYToolkit", "x64", "Release"));
        File.WriteAllText(Path.Combine(_root, "driver.ps1"), "exit 23");
        File.WriteAllText(Path.Combine(_root, "scenario.ps1"), "exit 0");
        File.WriteAllText(Path.Combine(_root, "SoulMod.Runtime.dll"), "runtime");
        File.WriteAllText(Path.Combine(aurieRoot, "Aurie", "x64", "Release", "AurieCore.dll"), "core");
        File.WriteAllText(Path.Combine(aurieRoot, "YYToolkit", "x64", "Release", "YYToolkit.dll"), "toolkit");
        string packageSource = Path.Combine(_root, "package");
        string packageArchive = Path.Combine(_root, "package.soulmod");
        Directory.CreateDirectory(packageSource);
        File.WriteAllText(Path.Combine(packageSource, "manifest.json"), "{\"formatVersion\":1,\"id\":\"launcher.fixture\",\"name\":\"Launcher Fixture\",\"version\":\"1.0.0\",\"targetFile\":\"data.win\",\"targets\":[{\"id\":\"fixture\",\"targetFile\":\"data.win\"}],\"operationsFile\":\"operations.json\"}");
        File.WriteAllText(Path.Combine(packageSource, "operations.json"), "[]");
        PackageBuilder.PackDirectory(packageSource, packageArchive);
        PackageRoot = Assert.IsType<PackageCacheOutcome.Resolved>(
            new PackageArchiveCache(Path.Combine(_root, "cache")).Resolve(packageArchive)).Root;
        InstallIntegrity integrity = new(new FileIntegrity("exe", "a"), new FileIntegrity("data", "b"), "manifest");
        Copy = new ManagedExecutionCopy(managedRoot, Path.Combine(managedRoot, "DELTARUNE.exe"), Path.Combine(managedRoot, "data.win"), integrity, integrity, integrity, "manifest", "run");
    }

    internal void ConfigureEnvironment()
    {
        Set("SOULMOD_AURIE_DRIVER_PATH", Path.Combine(_root, "driver.ps1"));
        Set("SOULMOD_AURIE_ROOT", Path.Combine(_root, "aurie"));
        Set("SOULMOD_RUNTIME_DLL_PATH", Path.Combine(_root, "SoulMod.Runtime.dll"));
        Set("SOULMOD_SCENARIO_SCRIPT_PATH", Path.Combine(_root, "scenario.ps1"));
    }

    internal string? ReadDeployedArchiveSha256(string deployedPackage)
    {
        using System.Text.Json.JsonDocument marker = System.Text.Json.JsonDocument.Parse(
            File.ReadAllText(Path.Combine(deployedPackage, ".soulmod-package-cache.json")));
        return marker.RootElement.GetProperty("archiveSha256").GetString();
    }

    public void Dispose()
    {
        foreach ((string name, string? value) in _environment)
            Environment.SetEnvironmentVariable(name, value);
        foreach (string file in Directory.EnumerateFiles(_root, "*", SearchOption.AllDirectories))
            File.SetAttributes(file, FileAttributes.Normal);
        Directory.Delete(_root, recursive: true);
    }

    private void Set(string name, string value)
    {
        _environment[name] = Environment.GetEnvironmentVariable(name);
        Environment.SetEnvironmentVariable(name, value);
    }
}
