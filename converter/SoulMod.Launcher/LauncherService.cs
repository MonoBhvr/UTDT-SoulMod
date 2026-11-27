using SoulMod.ExecutionCopy;

namespace SoulMod.Launcher;

public sealed class LauncherService(ILauncherRuntime runtime)
{
    public LauncherService() : this(new ManagedLauncherRuntime()) { }

    public LauncherOutcome InstallAndLaunch(LauncherRequest request)
    {
        LauncherPreparationOutcome preparation = runtime.Prepare(request);
        if (preparation is LauncherPreparationOutcome.Failed failed)
            return new LauncherOutcome.Failed(failed.Failure);

        var prepared = (LauncherPreparationOutcome.Prepared)preparation;
        LauncherDeploymentOutcome deployment = runtime.DeployAndLaunch(prepared.Copy, prepared.Packages);
        if (deployment is LauncherDeploymentOutcome.Launched)
        return new LauncherOutcome.Launched(prepared.Copy, new LauncherSession(prepared.Copy.ManagedRootPath, prepared.Packages.Select(package => package.CacheKey).ToArray()));

        LauncherFailure failure = ((LauncherDeploymentOutcome.Failed)deployment).Failure;
            LauncherCleanupOutcome cleanup = runtime.Remove(prepared.Copy.ManagedRootPath, prepared.Packages.Select(package => package.CacheKey).ToArray());
        return cleanup switch
        {
            LauncherCleanupOutcome.Cleaned => new LauncherOutcome.Failed(failure),
            LauncherCleanupOutcome.Failed cleanupFailure => new LauncherOutcome.Failed(cleanupFailure.Failure),
            _ => throw new InvalidOperationException("unreachable LauncherCleanupOutcome"),
        };
    }

    public LauncherRemoveOutcome Remove(LauncherSession session) => runtime.Remove(session.ManagedRootPath, session.CacheKeys) switch
    {
        LauncherCleanupOutcome.Cleaned => new LauncherRemoveOutcome.Removed(),
        LauncherCleanupOutcome.Failed failed => new LauncherRemoveOutcome.Failed(failed.Failure),
        _ => throw new InvalidOperationException("unreachable LauncherCleanupOutcome"),
    };
}
