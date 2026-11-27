using SoulMod.UmtWorker;
using Xunit;

namespace SoulMod.UmtWorker.Tests;

public sealed class TextureCorrelationTests
{
    [Fact]
    public void HasChanged_WhenOnlyTexturePageGraphChanges_ReturnsTrue()
    {
        const string textureHash = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
        const string baseTexturePageGraphHash = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
        const string patchedTexturePageGraphHash = "cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc";

        Assert.True(TextureCorrelation.HasChanged(
            textureHash, textureHash, baseTexturePageGraphHash, patchedTexturePageGraphHash));
    }

    [Fact]
    public void HasChanged_WhenTextureAndTexturePageGraphsMatch_ReturnsFalse()
    {
        const string textureHash = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
        const string texturePageGraphHash = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";

        Assert.False(TextureCorrelation.HasChanged(
            textureHash, textureHash, texturePageGraphHash, texturePageGraphHash));
    }
}
