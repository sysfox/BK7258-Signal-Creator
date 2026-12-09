using System.Text;
using SignalCreator.Protocol;

namespace SignalCreator.Protocol.Tests;

public sealed class FrameCodecTests
{
    [Fact]
    public void Encode_PingRequest_ProducesExactWireBytes()
    {
        // Payload: host_ts_ms = 0x11223344 (LE: 44 33 22 11)
        byte[] payload = [0x44, 0x33, 0x22, 0x11];

        byte[] frame = FrameCodec.Encode(
            MessageType.Request,
            seq: 0x07,
            CommandId.Ping,
            ProtocolStatus.Ok,
            payload);

        // Header(9) + Payload(4) + CRC(2) = 15 bytes
        Assert.Equal(15, frame.Length);
        Assert.Equal(0xAA, frame[0]);
        Assert.Equal(0x55, frame[1]);
        Assert.Equal(0x01, frame[2]); // VER
        Assert.Equal(0x01, frame[3]); // TYPE = Request
        Assert.Equal(0x07, frame[4]); // SEQ
        Assert.Equal(0x01, frame[5]); // CMD = Ping
        Assert.Equal(0x00, frame[6]); // STATUS = Ok
        Assert.Equal(0x04, frame[7]); // LEN LSB
        Assert.Equal(0x00, frame[8]); // LEN MSB
        Assert.Equal(payload, frame[9..13]);

        // Verify CRC covers bytes [2..13) in little-endian
        ushort expectedCrc = Crc16Ccitt.Compute(frame.AsSpan(2, 11));
        ushort wireCrc = (ushort)(frame[13] | (frame[14] << 8));
        Assert.Equal(expectedCrc, wireCrc);
    }

    [Fact]
    public void Encode_PayloadExceedingMaxLength_ThrowsArgumentOutOfRangeException()
    {
        byte[] oversized = new byte[257];

        Assert.Throws<ArgumentOutOfRangeException>(() =>
            FrameCodec.Encode(MessageType.Request, 1, CommandId.Ping, ProtocolStatus.Ok, oversized));
    }

    [Fact]
    public void Decoder_ChunkedAndCoalescedFrames_DecodesBothInOrder()
    {
        byte[] f1 = FrameCodec.Encode(MessageType.Response, 1, CommandId.Ping, ProtocolStatus.Ok, [1, 2, 3, 4]);
        byte[] f2 = FrameCodec.Encode(MessageType.Event, 2, CommandId.EvtError, ProtocolStatus.Ok, [0x10, 0x00, 0x01, 0x02]);
        byte[] combined = [.. f1, .. f2];

        var decoder = new FrameDecoder();
        var decoded = new List<ProtocolFrame>();

        // Feed byte-by-byte to stress fragmentation handling
        for (int i = 0; i < combined.Length; i++)
        {
            decoded.AddRange(decoder.Feed(combined.AsSpan(i, 1)));
        }

        Assert.Equal(2, decoded.Count);
        Assert.Equal(CommandId.Ping, decoded[0].Command);
        Assert.Equal(MessageType.Response, decoded[0].Type);
        Assert.Equal((byte)1, decoded[0].Sequence);
        Assert.Equal(new byte[] { 1, 2, 3, 4 }, decoded[0].Payload.ToArray());

        Assert.Equal(CommandId.EvtError, decoded[1].Command);
        Assert.Equal(MessageType.Event, decoded[1].Type);
        Assert.Equal((byte)2, decoded[1].Sequence);
        Assert.Equal(0, decoder.CrcErrorCount);
    }

    [Fact]
    public void Decoder_LeadingDebugNoiseAndCorruptedCrc_ResyncsToNextValidFrame()
    {
        byte[] noise = Encoding.ASCII.GetBytes("BK_LOGI: boot ok\r\n");
        byte[] badFrame = FrameCodec.Encode(MessageType.Request, 9, CommandId.GetInfo, ProtocolStatus.Ok, []);
        badFrame[^1] ^= 0xFF; // corrupt CRC

        // Embed a false 0xAA 0x55 with invalid version 0x99 right before the real frame
        byte[] falseHeader = [0xAA, 0x55, 0x99, 0x00];
        byte[] goodFrame = FrameCodec.Encode(MessageType.Response, 10, CommandId.GetState, ProtocolStatus.Ok, [0x01, 0x02]);

        byte[] stream = [.. noise, .. badFrame, .. falseHeader, .. goodFrame];

        var decoder = new FrameDecoder();
        var decoded = decoder.Feed(stream);

        Assert.Single(decoded);
        Assert.Equal(CommandId.GetState, decoded[0].Command);
        Assert.Equal((byte)10, decoded[0].Sequence);
        Assert.Equal(new byte[] { 0x01, 0x02 }, decoded[0].Payload.ToArray());
        Assert.Equal(1, decoder.CrcErrorCount);
        Assert.True(decoder.DroppedBytes >= noise.Length);
    }
}
