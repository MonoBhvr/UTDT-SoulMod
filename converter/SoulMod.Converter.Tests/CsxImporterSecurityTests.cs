using System.Reflection;
using SoulMod.Importer.Csx;
using Xunit;

namespace SoulMod.Converter.Tests;

public sealed class CsxImporterSecurityTests
{
    [Fact]
    public void Importer_DoesNotRetainDirectHostStartBuilder()
    {
        MethodInfo? builder = typeof(CsxImporter).GetMethod(
            "CreateHostStartInfo",
            BindingFlags.NonPublic | BindingFlags.Static);

        Assert.Null(builder);
    }
}
