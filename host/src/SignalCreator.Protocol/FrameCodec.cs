using System.Buffers.Binary;

namespace SignalCreator.Protocol;

/// <summary>
/// Encodes and incrementally decodes BK-SIGP binary frames from a byte stream.
/// </summary>
public static class FrameCodec
{
    public static byte[] Encode(
        MessageType type,
        byte seq,
        CommandId cmd,
        ProtocolStatus status,
        ReadOnlySpan<byte> payload)
    {
        if (payload.Length > ProtocolConstants.MaxPayloadLength)
        {
            throw new ArgumentOutOfRangeException(
                nameof(payload),
                payload.Length,
                $"Payload length must not exceed {ProtocolConstants.MaxPayloadLength} bytes.");
        }

        int totalLen = ProtocolConstants.HeaderSize + payload.Length + ProtocolConstants.CrcSize;
        byte[] buffer = new byte[totalLen];

        buffer[0] = ProtocolConstants.Sof0;
        buffer[1] = ProtocolConstants.Sof1;
        buffer[2] = ProtocolConstants.Version;
        buffer[3] = (byte)type;
        buffer[4] = seq;
        buffer[5] = (byte)cmd;
        buffer[6] = (byte)status;
        BinaryPrimitives.WriteUInt16LittleEndian(buffer.AsSpan(7, 2), (ushort)payload.Length);
        payload.CopyTo(buffer.AsSpan(ProtocolConstants.HeaderSize));

        int crcInputLen = (ProtocolConstants.HeaderSize - 2) + payload.Length;
        ushort crc = Crc16Ccitt.Compute(buffer.AsSpan(2, crcInputLen));
        BinaryPrimitives.WriteUInt16LittleEndian(buffer.AsSpan(totalLen - ProtocolConstants.CrcSize, 2), crc);

        return buffer;
    }
}

public sealed class FrameDecoder
{
    private readonly List<byte> _buffer = new(512);

    public long DroppedBytes { get; private set; }
    public int CrcErrorCount { get; private set; }

    public void Reset()
    {
        _buffer.Clear();
    }

    public IReadOnlyList<ProtocolFrame> Feed(ReadOnlySpan<byte> chunk)
    {
        if (!chunk.IsEmpty)
        {
            foreach (byte b in chunk)
            {
                _buffer.Add(b);
            }
        }

        var frames = new List<ProtocolFrame>();

        while (_buffer.Count >= ProtocolConstants.HeaderSize + ProtocolConstants.CrcSize)
        {
            if (_buffer[0] != ProtocolConstants.Sof0)
            {
                int sofIndex = _buffer.IndexOf(ProtocolConstants.Sof0);
                if (sofIndex < 0)
                {
                    DroppedBytes += _buffer.Count;
                    _buffer.Clear();
                    break;
                }

                DroppedBytes += sofIndex;
                _buffer.RemoveRange(0, sofIndex);
                if (_buffer.Count < 2)
                {
                    break;
                }
            }

            if (_buffer[1] != ProtocolConstants.Sof1)
            {
                DroppedBytes += 1;
                _buffer.RemoveAt(0);
                continue;
            }

            byte ver = _buffer[2];
            ushort payloadLen = (ushort)(_buffer[7] | (_buffer[8] << 8));

            if (ver != ProtocolConstants.Version || payloadLen > ProtocolConstants.MaxPayloadLength)
            {
                DroppedBytes += 1;
                _buffer.RemoveAt(0);
                continue;
            }

            int totalFrameLen = ProtocolConstants.HeaderSize + payloadLen + ProtocolConstants.CrcSize;
            if (_buffer.Count < totalFrameLen)
            {
                break;
            }

            byte[] candidate = _buffer.GetRange(0, totalFrameLen).ToArray();
            ushort expectedCrc = Crc16Ccitt.Compute(candidate.AsSpan(2, (ProtocolConstants.HeaderSize - 2) + payloadLen));
            ushort actualCrc = BinaryPrimitives.ReadUInt16LittleEndian(candidate.AsSpan(totalFrameLen - ProtocolConstants.CrcSize, 2));

            if (expectedCrc != actualCrc)
            {
                CrcErrorCount++;
                DroppedBytes += 1;
                _buffer.RemoveAt(0);
                continue;
            }

            byte[] payload = payloadLen > 0
                ? candidate.AsSpan(ProtocolConstants.HeaderSize, payloadLen).ToArray()
                : [];

            frames.Add(new ProtocolFrame(
                Type: (MessageType)candidate[3],
                Sequence: candidate[4],
                Command: (CommandId)candidate[5],
                Status: (ProtocolStatus)candidate[6],
                Payload: payload));

            _buffer.RemoveRange(0, totalFrameLen);
        }

        return frames;
    }
}
