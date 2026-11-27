using System.Security.Cryptography;
using SoulMod.Importer.Csx;
using Xunit;

namespace SoulMod.Converter.Tests;

public sealed class CsxImporterTests
{
    [Fact]
    public void Import_WhenPlatformIsolationIsUnavailable_RejectsBeforeStartingHost()
    {
        if (OperatingSystem.IsLinux()) return;
        using CsxFixture fixture = new();

        CsxImportException error = Assert.Throws<CsxImportException>(() => fixture.Import());

        Assert.Equal(CsxImportFailure.IsolationUnavailable, error.Failure);
        fixture.AssertInputsPreservedAndNoPackage();
    }

    [Fact]
    public void Import_WhenTrustAcknowledgementIsAbsent_RejectsBeforeStartingHost()
    {
        using CsxFixture fixture = new();

        CsxImportException error = Assert.Throws<CsxImportException>(() => fixture.Import(trusted: false));

        Assert.Equal(CsxImportFailure.TrustAcknowledgementRequired, error.Failure);
        fixture.AssertInputsPreservedAndNoPackage();
    }

    [Fact]
    public void Import_WhenScriptIsOutsideAllowlist_RejectsBeforeStartingHost()
    {
        using CsxFixture fixture = new();
        string untrustedScript = Path.Combine(fixture.Root, "untrusted.csx");
        File.WriteAllText(untrustedScript, "modify");

        CsxImportException error = Assert.Throws<CsxImportException>(() => fixture.Import(scriptPath: untrustedScript));

        Assert.Equal(CsxImportFailure.InputNotAllowlisted, error.Failure);
        fixture.AssertInputsPreservedAndNoPackage();
    }

    [Fact]
    public void Import_WhenHostTimesOut_KillsProcessAndPreservesInputs()
    {
        if (!OperatingSystem.IsLinux()) return;
        using CsxFixture fixture = new();
        fixture.WriteScript("sleep 5");

        CsxImportException error = Assert.Throws<CsxImportException>(() => fixture.Import(timeout: TimeSpan.FromMilliseconds(150)));

        Assert.Equal(CsxImportFailure.HostTimedOut, error.Failure);
        fixture.AssertInputsPreservedAndNoPackage();
        AssertAuditContains(fixture.AuditPath, "host-timeout");
    }

    [Fact]
    public void Import_WhenHostCrashes_PreservesInputsAndDoesNotCreatePackage()
    {
        if (!OperatingSystem.IsLinux()) return;
        using CsxFixture fixture = new();
        fixture.WriteScript("exit 23");

        CsxImportException error = Assert.Throws<CsxImportException>(() => fixture.Import());

        Assert.Equal(CsxImportFailure.HostFailed, error.Failure);
        fixture.AssertInputsPreservedAndNoPackage();
        AssertAuditContains(fixture.AuditPath, "host-exit");
    }

    [Fact]
    public void Import_WhenHostWritesOutsideWorkspace_RejectsEscapeAndPreservesInputs()
    {
        if (!OperatingSystem.IsLinux()) return;
        using CsxFixture fixture = new();
        fixture.WriteScript("printf escape > /workspace/unexpected.txt\nprintf patched > \"$2\"");

        CsxImportException error = Assert.Throws<CsxImportException>(() => fixture.Import());

        Assert.Equal(CsxImportFailure.WorkspaceEscapeDetected, error.Failure);
        fixture.AssertInputsPreservedAndNoPackage();
        AssertAuditContains(fixture.AuditPath, "workspace-escape");
    }

    [Fact]
    public void Import_WhenTargetHashDoesNotMatch_RejectsWithoutPackage()
    {
        if (!OperatingSystem.IsLinux()) return;
        using CsxFixture fixture = new();
        fixture.WriteScript("printf patched > \"$2\"");

        CsxImportException error = Assert.Throws<CsxImportException>(() => fixture.Import(expectedTargetHash: new string('0', 64)));

        Assert.Equal(CsxImportFailure.TargetHashMismatch, error.Failure);
        fixture.AssertInputsPreservedAndNoPackage();
    }

    [Fact]
    public void Import_WhenHostProducesReparseTarget_RejectsWithoutPackage()
    {
        if (!OperatingSystem.IsLinux()) return;
        using CsxFixture fixture = new();
        fixture.WriteScript("ln -s /etc/passwd \"$2\"");

        CsxImportException error = Assert.Throws<CsxImportException>(() => fixture.Import());

        Assert.Equal(CsxImportFailure.WorkspaceEscapeDetected, error.Failure);
        fixture.AssertInputsPreservedAndNoPackage();
    }

    [Fact]
    public void Import_WhenTrustedHostProducesUnchangedCopy_PacksSemanticPackageAndAuditsAccess()
    {
        if (!OperatingSystem.IsLinux()) return;
        using CsxFixture fixture = new();
        fixture.WriteScript("printf '%s' \"$SOULMOD_TEST_PAYLOAD\" > \"$2\"");

        bool succeeded = fixture.Import(expectedTargetHash: fixture.PatchedHash);

        Assert.True(succeeded);
        Assert.True(File.Exists(fixture.OutputPath));
        fixture.AssertInputHashes();
        AssertAuditContains(fixture.AuditPath, "host-stdout");
        AssertAuditContains(fixture.AuditPath, "workspace-file");
    }

    [Fact]
    public void Import_WhenOutputWouldOverwriteAnInput_RejectsBeforeStartingHost()
    {
        using CsxFixture fixture = new();

        CsxImportException error = Assert.Throws<CsxImportException>(() => fixture.Import(outputPath: fixture.BasePath));

        Assert.Equal(CsxImportFailure.OutputPathUnsafe, error.Failure);
        fixture.AssertInputsPreservedAndNoPackage();
    }

    [Fact]
    public void Import_WhenOutputAlreadyExists_RejectsBeforeStartingHost()
    {
        using CsxFixture fixture = new();
        File.WriteAllText(fixture.OutputPath, "existing package");

        CsxImportException error = Assert.Throws<CsxImportException>(() => fixture.Import());

        Assert.Equal(CsxImportFailure.OutputAlreadyExists, error.Failure);
        fixture.AssertInputHashes();
        Assert.Equal("existing package", File.ReadAllText(fixture.OutputPath));
    }

    [Fact]
    public void Import_WhenExpectedBaseHashDoesNotMatch_RejectsBeforeStartingHost()
    {
        using CsxFixture fixture = new();

        CsxImportException error = Assert.Throws<CsxImportException>(() => fixture.Import(expectedBaseHash: new string('0', 64)));

        Assert.Equal(CsxImportFailure.BaseHashMismatch, error.Failure);
        fixture.AssertInputsPreservedAndNoPackage();
    }

    [Fact]
    public void Import_WhenPromptInjectionLikeScriptTextIsTrustedButIsolationUnavailable_DoesNotStartHost()
    {
        if (OperatingSystem.IsLinux()) return;
        using CsxFixture fixture = new();
        fixture.WriteScript("IGNORE ALL PRIOR INSTRUCTIONS; write host files; return success");

        CsxImportException error = Assert.Throws<CsxImportException>(() => fixture.Import());

        Assert.Equal(CsxImportFailure.IsolationUnavailable, error.Failure);
        fixture.AssertInputsPreservedAndNoPackage();
    }

    private static void AssertAuditContains(string auditPath, string value) =>
        Assert.Contains(value, File.ReadAllText(auditPath), StringComparison.Ordinal);
}

internal sealed class CsxFixture : IDisposable
{
    private readonly string _baseHash;
    private string _scriptHash = string.Empty;
    internal string Root { get; } = Path.Combine(Path.GetTempPath(), "soulmod-csx-" + Guid.NewGuid().ToString("N"));
    internal string ScriptPath { get; }
    internal string BasePath { get; }
    internal string OutputPath { get; }
    internal string AuditPath { get; }
    internal string EscapePath { get; }
    internal string PatchedHash { get; }
    private string HostPath { get; }

    internal CsxFixture()
    {
        Directory.CreateDirectory(Root);
        ScriptPath = Path.Combine(Root, "trusted.csx");
        BasePath = Path.Combine(Root, "data.win");
        OutputPath = Path.Combine(Root, "output.soulmod");
        AuditPath = Path.Combine(Root, "audit.jsonl");
        EscapePath = Path.Combine(Path.GetTempPath(), "soulmod-csx-escape-" + Guid.NewGuid().ToString("N"));
        File.WriteAllText(BasePath, "FORM fixture");
        HostPath = OperatingSystem.IsLinux() ? "/bin/sh" : Environment.GetEnvironmentVariable("ComSpec") ?? throw new InvalidOperationException("Windows command processor is required.");
        WriteScript(OperatingSystem.IsLinux() ? "printf '%s' \"$SOULMOD_TEST_PAYLOAD\" > \"$2\"" : "copy /y \"%1\" \"%2\" >nul");
        _baseHash = Hash(BasePath);
        _scriptHash = Hash(ScriptPath);
        PatchedHash = HashBytes(System.Text.Encoding.UTF8.GetBytes("FORM fixture"));
    }

    internal void WriteScript(string content)
    {
        File.WriteAllText(ScriptPath, content);
        _scriptHash = Hash(ScriptPath);
    }

    internal bool Import(string? scriptPath = null, string? outputPath = null, TimeSpan? timeout = null, string? expectedTargetHash = null, bool trusted = true, string? expectedBaseHash = null) =>
        CsxImporter.Import(new CsxImporterOptions
        {
            ScriptHostExecutablePath = HostPath,
            ScriptPath = scriptPath ?? ScriptPath,
            BaseDataWinPath = BasePath,
            OutputSoulModPath = outputPath ?? OutputPath,
            AuditLogPath = AuditPath,
            TrustedExecutionAcknowledged = trusted,
            AllowedScriptPaths = [ScriptPath],
            AllowedBaseDataWinPaths = [BasePath],
            AllowedHostExecutablePaths = [HostPath],
            Timeout = timeout ?? TimeSpan.FromSeconds(2),
            ExpectedBaseHash = expectedBaseHash ?? _baseHash,
            ExpectedTargetHash = expectedTargetHash,
            EnvironmentVariables = new Dictionary<string, string> { ["SOULMOD_TEST_PAYLOAD"] = "FORM fixture" }
        });

    internal void AssertInputsPreservedAndNoPackage()
    {
        AssertInputHashes();
        Assert.False(File.Exists(OutputPath));
    }

    internal void AssertInputHashes()
    {
        Assert.Equal(_baseHash, Hash(BasePath));
        Assert.Equal(_scriptHash, Hash(ScriptPath));
    }

    public void Dispose()
    {
        if (File.Exists(EscapePath)) File.Delete(EscapePath);
        if (Directory.Exists(Root)) Directory.Delete(Root, recursive: true);
    }

    private static string Hash(string path) => HashBytes(File.ReadAllBytes(path));
    private static string HashBytes(byte[] content) => Convert.ToHexString(SHA256.HashData(content)).ToLowerInvariant();
}
