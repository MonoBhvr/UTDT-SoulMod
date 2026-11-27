using SoulMod.UmtWorker;
using Xunit;

namespace SoulMod.UmtWorker.Tests;

public sealed class WorkerProtocolTests
{
    [Fact]
    public void Main_WhenRequestProtocolIsUnsupported_ReturnsTypedFailure()
    {
        string requestPath = Path.Combine(Path.GetTempPath(), $"soulmod-umt-request-{Guid.NewGuid():N}.json");
        try
        {
            File.WriteAllText(requestPath, "{\"protocolVersion\":0,\"parserVersion\":\"invalid\"}");

            Assert.Equal(1, Program.Main(["--request", requestPath]));
        }
        finally
        {
            if (File.Exists(requestPath))
            {
                File.Delete(requestPath);
            }
        }
    }

    [Fact]
    public void Main_WhenRequestUsesPreviousProtocolVersion_ReturnsTypedFailure()
    {
        string requestPath = Path.Combine(Path.GetTempPath(), $"soulmod-umt-request-{Guid.NewGuid():N}.json");
        try
        {
            File.WriteAllText(requestPath,
                "{\"protocolVersion\":4,\"parserVersion\":\"undertalemodlib-0.8.4.1\"}");

            Assert.Equal(1, Program.Main(["--request", requestPath]));
        }
        finally
        {
            if (File.Exists(requestPath))
            {
                File.Delete(requestPath);
            }
        }
    }
}
