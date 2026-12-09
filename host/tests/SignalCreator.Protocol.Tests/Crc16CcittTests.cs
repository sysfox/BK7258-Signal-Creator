using System.Text;
using SignalCreator.Protocol;

namespace SignalCreator.Protocol.Tests;

public sealed class Crc16CcittTests
{
    [Fact]
    public void Compute_StandardTestVector_Matches0x29B1()
    {
        // Standard CRC-16/CCITT-FALSE check value for ASCII "123456789" is 0x29B1
        var bytes = Encoding.ASCII.GetBytes("123456789");

        var crc = Crc16Ccitt.Compute(bytes);

        Assert.Equal((ushort)0x29B1, crc);
    }

    [Fact]
    public void Compute_EmptySpan_ReturnsInitialSeed0xFFFF()
    {
        var crc = Crc16Ccitt.Compute(ReadOnlySpan<byte>.Empty);

        Assert.Equal((ushort)0xFFFF, crc);
    }
}
