using System.Text.Json;

namespace SoulMod.Importer.Csx;

internal sealed class CsxAuditLog : IDisposable
{
    private readonly StreamWriter _writer;

    internal CsxAuditLog(string path)
    {
        string fullPath = Path.GetFullPath(path);
        Directory.CreateDirectory(Path.GetDirectoryName(fullPath) ?? throw new InvalidDataException("Audit log requires a parent directory."));
        _writer = new StreamWriter(new FileStream(fullPath, FileMode.Create, FileAccess.Write, FileShare.Read));
    }

    internal void Write(string eventName, object detail)
    {
        _writer.WriteLine(JsonSerializer.Serialize(new { timestampUtc = DateTimeOffset.UtcNow, eventName, detail }));
        _writer.Flush();
    }

    public void Dispose() => _writer.Dispose();
}
