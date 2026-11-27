using System.Diagnostics;
using SoulMod.ExecutionCopy;
using SoulMod.Package;
using ManagedExecutionCopy = SoulMod.ExecutionCopy.ExecutionCopy;

namespace SoulMod.Launcher;

public sealed class ManagedLauncherRuntime : ILauncherRuntime
{
    private readonly ExecutionCopyManager _copies = new();
    private readonly string _cacheRoot = Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "SoulMod", "package-cache");

    public LauncherPreparationOutcome Prepare(LauncherRequest request)
    {
        if (Directory.Exists(request.ManagedRootPath))
        {
            CleanupOutcome recovery = _copies.CleanPartial(request.ManagedRootPath);
            if (recovery is CleanupOutcome.Failed recoveryFailure)
                return Failed(MapCopyFailure(recoveryFailure.Failure));
        }

        List<ResolvedPackageRoot> packages = [];
        PackageArchiveCache cache = new(_cacheRoot);
        foreach (string archive in request.PackageArchives)
        {
            PackageCacheOutcome cacheResult = cache.Resolve(archive);
            if (cacheResult is PackageCacheOutcome.Failed cacheFailure)
                return Failed(new LauncherFailure(LauncherFailureReason.PackageInvalid, cacheFailure.Failure.Message));
            packages.Add(((PackageCacheOutcome.Resolved)cacheResult).Root);
        }

        foreach (ResolvedPackageRoot package in packages)
        {
            CompatibilityCheckResult compatibility = CompatibilityResolver.Check(package.Document.Manifest, request.SourceInstallPath);
            if (compatibility.Status is not (CompatibilityStatus.Exact or CompatibilityStatus.Compatible))
                return Failed(new LauncherFailure(LauncherFailureReason.IncompatibleTarget, compatibility.Message));
        }

        if (HasConflict(packages))
            return Failed(new LauncherFailure(LauncherFailureReason.ProfileConflict, "Selected packages contain conflicting writes."));

        ResolveOutcome resolved = _copies.ResolveInstall(request.SourceInstallPath, request.ExecutableRelativePath, request.DataWinRelativePath);
        if (resolved is ResolveOutcome.Failed resolveFailure)
            return Failed(MapCopyFailure(resolveFailure.Failure));

        PrepareOutcome copied = _copies.PrepareCopy(((ResolveOutcome.Resolved)resolved).Install, request.ManagedRootPath);
        return copied switch
        {
            PrepareOutcome.Prepared prepared => new LauncherPreparationOutcome.Prepared(prepared.Copy, packages),
            PrepareOutcome.Failed copyFailure => Failed(MapCopyFailure(copyFailure.Failure)),
            _ => throw new InvalidOperationException("unreachable PrepareOutcome"),
        };
    }

    public LauncherDeploymentOutcome DeployAndLaunch(ManagedExecutionCopy copy, IReadOnlyList<ResolvedPackageRoot> packages)
    {
        string? driverPath = Environment.GetEnvironmentVariable("SOULMOD_AURIE_DRIVER_PATH");
        string? aurieRoot = Environment.GetEnvironmentVariable("SOULMOD_AURIE_ROOT");
        string? runtimeDllPath = Environment.GetEnvironmentVariable("SOULMOD_RUNTIME_DLL_PATH");
        string? scenarioScriptPath = Environment.GetEnvironmentVariable("SOULMOD_SCENARIO_SCRIPT_PATH");
        if (string.IsNullOrWhiteSpace(driverPath) || string.IsNullOrWhiteSpace(aurieRoot) ||
            string.IsNullOrWhiteSpace(runtimeDllPath) || string.IsNullOrWhiteSpace(scenarioScriptPath))
        {
            return DeploymentUnavailable(
                "Set SOULMOD_AURIE_DRIVER_PATH, SOULMOD_AURIE_ROOT, SOULMOD_RUNTIME_DLL_PATH, and SOULMOD_SCENARIO_SCRIPT_PATH to use managed-copy Aurie deployment.");
        }

        if (!File.Exists(driverPath) || !Directory.Exists(aurieRoot) || !File.Exists(runtimeDllPath) || !File.Exists(scenarioScriptPath))
            return DeploymentUnavailable("The configured Aurie driver, Aurie root, runtime DLL, or scenario script does not exist.");

        string moduleDirectory = Path.Combine(copy.ManagedRootPath, "mods", "aurie");
        string nativeModuleDirectory = Path.Combine(copy.ManagedRootPath, "mods", "native");
        string modulePath = Path.Combine(moduleDirectory, "SoulMod.Runtime.dll");
        string aurieCoreSource = Path.Combine(aurieRoot, "Aurie", "x64", "Release", "AurieCore.dll");
        string yyToolkitSource = Path.Combine(aurieRoot, "YYToolkit", "x64", "Release", "YYToolkit.dll");
        string evidenceDirectory = Path.Combine(copy.ManagedRootPath, "SoulMod", "scenario-evidence");
        if (!File.Exists(aurieCoreSource) || !File.Exists(yyToolkitSource))
            return DeploymentUnavailable("The configured Aurie root does not contain the required AurieCore.dll and YYToolkit.dll deployment files.");

        try
        {
            Directory.CreateDirectory(moduleDirectory);
            Directory.CreateDirectory(nativeModuleDirectory);
            Directory.CreateDirectory(evidenceDirectory);
            File.Copy(runtimeDllPath, modulePath, overwrite: true);
            File.Copy(aurieCoreSource, Path.Combine(nativeModuleDirectory, "AurieCore.dll"), overwrite: true);
            File.Copy(yyToolkitSource, Path.Combine(moduleDirectory, "YYToolkit.dll"), overwrite: true);
            string packageDirectory = Path.Combine(moduleDirectory, "mods");
            Directory.CreateDirectory(packageDirectory);
            foreach (ResolvedPackageRoot package in packages)
                CopyPackage(package.Path, Path.Combine(packageDirectory, package.CacheKey));

            string screenshotPath = Path.Combine(evidenceDirectory, "launch-checkpoint.png");
            string receiptPath = Path.Combine(evidenceDirectory, "launch-scenario.json");
            using Process process = Process.Start(new ProcessStartInfo
            {
                FileName = "powershell.exe",
                UseShellExecute = false,
                CreateNoWindow = true,
                WorkingDirectory = copy.ManagedRootPath,
                ArgumentList =
                {
                    "-NoProfile",
                    "-NonInteractive",
                    "-ExecutionPolicy",
                    "Bypass",
                    "-File",
                    driverPath,
                    "-ExecutablePath",
                    copy.ExecutablePath,
                    "-ExecutionRoot",
                    copy.ManagedRootPath,
                    "-ModulePath",
                    modulePath,
                    "-ScreenshotPath",
                    screenshotPath,
                    "-ScenarioEvidencePath",
                    receiptPath,
                    "-Scenario",
                    "EN",
                    "-AutomationScriptPath",
                    scenarioScriptPath,
                    "-AurieRoot",
                    aurieRoot,
                },
            }) ?? throw new InvalidOperationException("Could not start Windows PowerShell.");

            process.WaitForExit();
            return process.ExitCode == 0
                ? new LauncherDeploymentOutcome.Launched()
                : new LauncherDeploymentOutcome.Failed(new LauncherFailure(
                    LauncherFailureReason.RuntimeDeploymentFailed,
                    $"Managed-copy Aurie driver exited with code {process.ExitCode}."));
        }
        catch (Exception exception) when (exception is InvalidOperationException or System.ComponentModel.Win32Exception or IOException or UnauthorizedAccessException)
        {
            return new LauncherDeploymentOutcome.Failed(new LauncherFailure(
                LauncherFailureReason.LaunchFailed,
                $"Could not start the managed-copy Aurie driver: {exception.Message}"));
        }
    }

    public LauncherCleanupOutcome Remove(string managedRootPath, IReadOnlyList<string> cacheKeys)
    {
        CleanupOutcome cleanup = _copies.CleanPartial(managedRootPath);
        return cleanup switch
        {
            CleanupOutcome.Cleaned => new LauncherCleanupOutcome.Cleaned(),
            CleanupOutcome.Failed failed => new LauncherCleanupOutcome.Failed(MapCopyFailure(failed.Failure)),
            _ => throw new InvalidOperationException("unreachable CleanupOutcome"),
        };
    }

    private static bool HasConflict(IEnumerable<ResolvedPackageRoot> packages)
    {
        HashSet<string> writes = new(StringComparer.Ordinal);
        return packages.SelectMany(package => package.Document.Operations)
            .SelectMany(operation => operation.Writes)
            .Any(write => !writes.Add(write));
    }

    private static void CopyPackage(string sourceRoot, string destinationRoot)
    {
        Directory.CreateDirectory(destinationRoot);
        foreach (string directory in Directory.EnumerateDirectories(sourceRoot, "*", SearchOption.AllDirectories))
        {
            if ((File.GetAttributes(directory) & FileAttributes.ReparsePoint) != 0)
                throw new IOException($"Package cache contains a reparse point: {directory}");
            Directory.CreateDirectory(Path.Combine(destinationRoot, Path.GetRelativePath(sourceRoot, directory)));
        }
        foreach (string file in Directory.EnumerateFiles(sourceRoot, "*", SearchOption.AllDirectories))
        {
            if ((File.GetAttributes(file) & FileAttributes.ReparsePoint) != 0)
                throw new IOException($"Package cache contains a reparse point: {file}");
            File.Copy(file, Path.Combine(destinationRoot, Path.GetRelativePath(sourceRoot, file)));
        }
    }

    private static LauncherPreparationOutcome.Failed Failed(LauncherFailure failure) => new(failure);

    private static LauncherDeploymentOutcome.Failed DeploymentUnavailable(string message) => new(
        new LauncherFailure(LauncherFailureReason.RuntimeDeploymentUnavailable, message));

    private static LauncherFailure MapCopyFailure(ExecutionCopyFailure failure) => new(
        failure.Reason == ExecutionCopyFailureReason.StalePartialUnowned
            ? LauncherFailureReason.ManagedRootUnowned
            : LauncherFailureReason.CopyFailed,
        failure.Message);
}
