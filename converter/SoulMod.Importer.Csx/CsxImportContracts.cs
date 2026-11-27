namespace SoulMod.Importer.Csx;

public sealed class CsxImporterOptions
{
    public required string ScriptHostExecutablePath { get; init; }
    public required string ScriptPath { get; init; }
    public required string BaseDataWinPath { get; init; }
    public required string OutputSoulModPath { get; init; }
    public required string AuditLogPath { get; init; }
    public required bool TrustedExecutionAcknowledged { get; init; }
    public required IReadOnlyCollection<string> AllowedScriptPaths { get; init; }
    public required IReadOnlyCollection<string> AllowedBaseDataWinPaths { get; init; }
    public required IReadOnlyCollection<string> AllowedHostExecutablePaths { get; init; }
    public required TimeSpan Timeout { get; init; }
    public string ModId { get; init; } = "generated.mod";
    public string ModName { get; init; } = "Generated Mod";
    public string ModVersion { get; init; } = "0.1.0";
    public string? ExpectedBaseHash { get; init; }
    public string? ExpectedTargetHash { get; init; }
    public IReadOnlyDictionary<string, string> EnvironmentVariables { get; init; } = new Dictionary<string, string>();
}

public enum CsxImportFailure
{
    TrustAcknowledgementRequired,
    InputNotAllowlisted,
    InvalidInput,
    HostStartFailed,
    IsolationUnavailable,
    HostTimedOut,
    HostFailed,
    WorkspaceEscapeDetected,
    OutputPathUnsafe,
    OutputAlreadyExists,
    BaseHashMismatch,
    TargetHashMismatch,
    InputModified,
    PackageWriteFailed
}

public sealed class CsxImportException : Exception
{
    public CsxImportFailure Failure { get; }

    internal CsxImportException(CsxImportFailure failure, string message) : base(message)
    {
        Failure = failure;
    }
}
