using SoulMod.ExecutionCopy;
using SoulMod.Package;
using ManagedExecutionCopy = SoulMod.ExecutionCopy.ExecutionCopy;

namespace SoulMod.Launcher;

public sealed record LauncherRequest(
    string SourceInstallPath,
    string ManagedRootPath,
    IReadOnlyList<string> PackageArchives,
    string ExecutableRelativePath = "DELTARUNE.exe",
    string DataWinRelativePath = "data.win");

public enum LauncherFailureReason
{
    PackageInvalid,
    IncompatibleTarget,
    ProfileConflict,
    ManagedRootUnowned,
    CopyFailed,
    RuntimeDeploymentUnavailable,
    RuntimeDeploymentFailed,
    LaunchFailed,
    CleanupFailed,
}

public sealed record LauncherFailure(LauncherFailureReason Reason, string Message);

public sealed record LauncherSession(string ManagedRootPath, IReadOnlyList<string> CacheKeys);

public abstract record LauncherOutcome
{
    private LauncherOutcome() { }
    public sealed record Launched(ManagedExecutionCopy Copy, LauncherSession Session) : LauncherOutcome;
    public sealed record Failed(LauncherFailure Failure) : LauncherOutcome;
}

public abstract record LauncherRemoveOutcome
{
    private LauncherRemoveOutcome() { }
    public sealed record Removed : LauncherRemoveOutcome;
    public sealed record Failed(LauncherFailure Failure) : LauncherRemoveOutcome;
}

public interface ILauncherRuntime
{
    LauncherPreparationOutcome Prepare(LauncherRequest request);
    LauncherDeploymentOutcome DeployAndLaunch(ManagedExecutionCopy copy, IReadOnlyList<ResolvedPackageRoot> packages);
    LauncherCleanupOutcome Remove(string managedRootPath, IReadOnlyList<string> cacheKeys);
}

public abstract record LauncherPreparationOutcome
{
    private LauncherPreparationOutcome() { }
    public sealed record Prepared(ManagedExecutionCopy Copy, IReadOnlyList<ResolvedPackageRoot> Packages) : LauncherPreparationOutcome;
    public sealed record Failed(LauncherFailure Failure) : LauncherPreparationOutcome;
}

public abstract record LauncherDeploymentOutcome
{
    private LauncherDeploymentOutcome() { }
    public sealed record Launched : LauncherDeploymentOutcome;
    public sealed record Failed(LauncherFailure Failure) : LauncherDeploymentOutcome;
}

public abstract record LauncherCleanupOutcome
{
    private LauncherCleanupOutcome() { }
    public sealed record Cleaned : LauncherCleanupOutcome;
    public sealed record Failed(LauncherFailure Failure) : LauncherCleanupOutcome;
}
