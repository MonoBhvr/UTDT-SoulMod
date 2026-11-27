using System.Diagnostics;
using System.Security.Cryptography;
using System.Text.Json;
using SoulMod.GameMakerDiff;
using SoulMod.Package;

namespace SoulMod.Importer.Csx;

public static class CsxImporter
{
    public static bool Import(CsxImporterOptions options)
    {
        ValidateOptions(options);
        string baseHash = HashFile(options.BaseDataWinPath);
        string scriptHash = HashFile(options.ScriptPath);
        VerifyExpectedHash(baseHash, options.ExpectedBaseHash, CsxImportFailure.BaseHashMismatch, "Base data.win SHA-256 mismatch.");

        using var audit = new CsxAuditLog(options.AuditLogPath);
        audit.Write("input-accepted", new { baseHash, scriptHash, host = Path.GetFullPath(options.ScriptHostExecutablePath) });
        using var workspace = new CsxWorkspace(options.ScriptPath, options.BaseDataWinPath);
        try
        {
            RunHost(options, workspace, audit);
            RejectWorkspaceEscape(workspace, audit);
            VerifyInputHashes(options, baseHash, scriptHash);
            if (!File.Exists(workspace.TargetPath))
            {
                throw new CsxImportException(CsxImportFailure.HostFailed, "The CSX host completed without producing patched-data.win.");
            }

            if ((File.GetAttributes(workspace.TargetPath) & FileAttributes.ReparsePoint) != 0)
            {
                throw new CsxImportException(CsxImportFailure.WorkspaceEscapeDetected,
                    "The CSX host produced patched-data.win as a symbolic link or reparse point.");
            }

            string targetHash = HashFile(workspace.TargetPath);
            VerifyExpectedHash(targetHash, options.ExpectedTargetHash, CsxImportFailure.TargetHashMismatch, "Patched data.win SHA-256 mismatch.");
            audit.Write("target-verified", new { targetHash });
            PackSemanticPackage(options, workspace, audit);
            audit.Write("conversion-complete", new { output = Path.GetFullPath(options.OutputSoulModPath) });
            return true;
        }
        finally
        {
            audit.Write("workspace-cleanup", new { root = workspace.Root });
        }
    }

    private static void ValidateOptions(CsxImporterOptions options)
    {
        if (!options.TrustedExecutionAcknowledged)
        {
            throw new CsxImportException(CsxImportFailure.TrustAcknowledgementRequired,
                "CSX execution requires an explicit trusted-execution acknowledgement.");
        }

        ValidateAllowedExistingFile(options.ScriptPath, options.AllowedScriptPaths, "CSX script");
        ValidateAllowedExistingFile(options.BaseDataWinPath, options.AllowedBaseDataWinPaths, "Base data.win");
        ValidateAllowedExistingFile(options.ScriptHostExecutablePath, options.AllowedHostExecutablePaths, "CSX host executable");
        ValidateOutputPaths(options);
        if (options.Timeout <= TimeSpan.Zero || options.Timeout > TimeSpan.FromMinutes(5))
        {
            throw new CsxImportException(CsxImportFailure.InvalidInput, "CSX host timeout must be greater than zero and no more than five minutes.");
        }
    }

    private static void RunHost(CsxImporterOptions options, CsxWorkspace workspace, CsxAuditLog audit)
    {
        if (!OperatingSystem.IsLinux())
        {
            throw new CsxImportException(CsxImportFailure.IsolationUnavailable,
                "CSX conversion requires the Linux namespace sandbox; direct host execution is not permitted.");
        }

        ProcessStartInfo startInfo = CreateLinuxSandboxStartInfo(options, workspace);
        using Process process = Process.Start(startInfo)
            ?? throw new CsxImportException(CsxImportFailure.HostStartFailed, "Could not start the allowlisted CSX host.");
        Task<string> stdout = process.StandardOutput.ReadToEndAsync();
        Task<string> stderr = process.StandardError.ReadToEndAsync();
        if (!process.WaitForExit(options.Timeout))
        {
            process.Kill(entireProcessTree: true);
            process.WaitForExit();
            audit.Write("host-timeout", new { timeoutMilliseconds = options.Timeout.TotalMilliseconds });
            throw new CsxImportException(CsxImportFailure.HostTimedOut, "The CSX host exceeded its timeout and was terminated.");
        }

        string output = stdout.GetAwaiter().GetResult();
        string error = stderr.GetAwaiter().GetResult();
        audit.Write("host-stdout", new { output });
        audit.Write("host-stderr", new { output = error });
        if (process.ExitCode != 0)
        {
            audit.Write("host-exit", new { process.ExitCode });
            throw new CsxImportException(CsxImportFailure.HostFailed, $"The CSX host failed with exit code {process.ExitCode}.");
        }
    }

    private static void RejectWorkspaceEscape(CsxWorkspace workspace, CsxAuditLog audit)
    {
        if (workspace.HasEscapeOrUnexpectedFileChanges(out string detail))
        {
            audit.Write("workspace-escape", new { detail });
            throw new CsxImportException(CsxImportFailure.WorkspaceEscapeDetected,
                "The CSX host modified a protected workspace input or created an unexpected workspace file.");
        }

        foreach (string path in Directory.EnumerateFiles(workspace.Root, "*", SearchOption.AllDirectories))
        {
            audit.Write("workspace-file", new { path = Path.GetRelativePath(workspace.Root, path), hash = HashFile(path) });
        }
    }

    private static void VerifyInputHashes(CsxImporterOptions options, string baseHash, string scriptHash)
    {
        if (HashFile(options.BaseDataWinPath) != baseHash || HashFile(options.ScriptPath) != scriptHash)
        {
            throw new CsxImportException(CsxImportFailure.InputModified, "A CSX input changed during conversion.");
        }
    }

    private static void PackSemanticPackage(CsxImporterOptions options, CsxWorkspace workspace, CsxAuditLog audit)
    {
        string staging = Path.Combine(workspace.Root, "package");
        string temporaryPackage = Path.Combine(workspace.Root, "output.soulmod");
        Directory.CreateDirectory(staging);
        try
        {
            GameMakerDiffResult result = GameMakerDiffer.CompareDataFiles(workspace.BasePath, workspace.TargetPath, new GameMakerDiffOptions
            {
                ModId = options.ModId,
                ModName = options.ModName,
                ModVersion = options.ModVersion
            });
            foreach (GeneratedAsset asset in result.Assets)
            {
                string destination = ContainedAssetPath(staging, asset.Path);
                Directory.CreateDirectory(Path.GetDirectoryName(destination)!);
                File.WriteAllBytes(destination, asset.Content);
                if (HashFile(destination) != asset.Sha256)
                {
                    throw new CsxImportException(CsxImportFailure.PackageWriteFailed, $"Generated asset hash mismatch: {asset.Path}");
                }
            }

            File.WriteAllText(Path.Combine(staging, "manifest.json"), JsonSerializer.Serialize(result.Manifest, new JsonSerializerOptions { WriteIndented = true }));
            File.WriteAllText(Path.Combine(staging, "operations.json"), JsonSerializer.Serialize(result.Operations, new JsonSerializerOptions { WriteIndented = true }));
            PackageBuilder.PackDirectory(staging, temporaryPackage);
            File.Move(temporaryPackage, Path.GetFullPath(options.OutputSoulModPath), overwrite: true);
            audit.Write("package-written", new { operations = result.Operations.Count, assets = result.Assets.Count });
        }
        catch (CsxImportException)
        {
            throw;
        }
        catch (Exception exception)
        {
            throw new CsxImportException(CsxImportFailure.PackageWriteFailed, $"Could not write CSX package: {exception.Message}");
        }
    }

    private static void ValidateAllowedExistingFile(string path, IReadOnlyCollection<string> allowlist, string label)
    {
        string fullPath = Path.GetFullPath(path);
        if (!File.Exists(fullPath)) throw new CsxImportException(CsxImportFailure.InvalidInput, $"{label} does not exist.");
        if ((File.GetAttributes(fullPath) & FileAttributes.ReparsePoint) != 0)
        {
            throw new CsxImportException(CsxImportFailure.InvalidInput, $"{label} cannot be a symbolic link or reparse point.");
        }
        if (!allowlist.Select(Path.GetFullPath).Contains(fullPath, StringComparer.Ordinal))
        {
            throw new CsxImportException(CsxImportFailure.InputNotAllowlisted, $"{label} is not allowlisted.");
        }
    }

    private static void ValidateOutputPaths(CsxImporterOptions options)
    {
        string output = Path.GetFullPath(options.OutputSoulModPath);
        string audit = Path.GetFullPath(options.AuditLogPath);
        StringComparison comparison = OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal;
        if (string.Equals(output, audit, comparison) ||
            new[] { options.ScriptPath, options.BaseDataWinPath, options.ScriptHostExecutablePath }
                .Select(Path.GetFullPath)
                .Any(input => string.Equals(output, input, comparison) || string.Equals(audit, input, comparison)))
        {
            throw new CsxImportException(CsxImportFailure.OutputPathUnsafe,
                "CSX output and audit paths must be distinct from every input path and from each other.");
        }

        if (File.Exists(output))
        {
            throw new CsxImportException(CsxImportFailure.OutputAlreadyExists,
                "CSX output path already exists; refusing to overwrite an existing package.");
        }
    }

    private static void VerifyExpectedHash(string actual, string? expected, CsxImportFailure failure, string message)
    {
        if (expected is not null && !actual.Equals(expected, StringComparison.OrdinalIgnoreCase))
        {
            throw new CsxImportException(failure, message);
        }
    }

    private static string ContainedAssetPath(string root, string relativePath)
    {
        if (string.IsNullOrWhiteSpace(relativePath) || Path.IsPathRooted(relativePath)) throw new InvalidDataException("Invalid generated asset path.");
        string destination = Path.GetFullPath(Path.Combine(root, relativePath.Replace('/', Path.DirectorySeparatorChar)));
        if (!destination.StartsWith(Path.GetFullPath(root) + Path.DirectorySeparatorChar, StringComparison.Ordinal) ||
            relativePath.Split('/').Any(part => part is "" or "." or "..")) throw new InvalidDataException("Generated asset path escapes package.");
        return destination;
    }

    private static string HashFile(string path)
    {
        using FileStream stream = File.OpenRead(path);
        return Convert.ToHexString(SHA256.HashData(stream)).ToLowerInvariant();
    }

    private static ProcessStartInfo CreateLinuxSandboxStartInfo(CsxImporterOptions options, CsxWorkspace workspace)
    {
        var startInfo = CreateBaseStartInfo("/usr/bin/unshare", workspace.Root);
        startInfo.ArgumentList.Add("-Urnm");
        startInfo.ArgumentList.Add("/bin/sh");
        startInfo.ArgumentList.Add("-eu");
        startInfo.ArgumentList.Add("-c");
        startInfo.ArgumentList.Add(LinuxSandboxScript);
        startInfo.ArgumentList.Add("--");
        startInfo.ArgumentList.Add(workspace.Root);
        startInfo.ArgumentList.Add(workspace.SandboxRootPath);
        startInfo.ArgumentList.Add(Path.GetFullPath(options.ScriptHostExecutablePath));
        AddHostEnvironment(startInfo, options);
        return startInfo;
    }

    private static ProcessStartInfo CreateBaseStartInfo(string fileName, string workingDirectory) => new()
    {
        FileName = fileName,
        WorkingDirectory = workingDirectory,
        UseShellExecute = false,
        RedirectStandardOutput = true,
        RedirectStandardError = true,
        CreateNoWindow = true
    };

    private static void AddHostEnvironment(ProcessStartInfo startInfo, CsxImporterOptions options)
    {
        startInfo.Environment.Clear();
        if (OperatingSystem.IsLinux()) startInfo.Environment["PATH"] = "/usr/bin:/bin";
        if (OperatingSystem.IsWindows()) startInfo.Environment["SystemRoot"] = Environment.SystemDirectory;
        foreach ((string name, string value) in options.EnvironmentVariables)
        {
            startInfo.Environment[name] = value;
        }
    }

    private const string LinuxSandboxScript = """
        workspace="$1"
        rootfs="$2"
        host="$3"
        mount --make-rprivate /
        mount --rbind / "$rootfs"
        mount -o remount,bind,ro "$rootfs"
        mkdir -p "$rootfs/workspace"
        mount --bind "$workspace" "$rootfs/workspace"
        mount -o remount,bind,rw "$rootfs/workspace"
        chroot "$rootfs" "$host" /workspace/trusted.csx /workspace/data.win /workspace/patched-data.win
        """;
}
