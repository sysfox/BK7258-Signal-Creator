using System.Buffers.Binary;
using System.Text;

namespace SignalCreator.Protocol;

/// <summary>
/// Binary payload serialization aligned to BK-SIGP v1.0 wire layouts.
/// </summary>
public static class PayloadCodec
{
    public const int ChannelStateSize = 12;
    public const int DeviceStateSize = 28;
    public const int DeviceInfoSize = 40;
    public const int SetChannelRequestSize = 16;
    public const int SetOutputAllRequestSize = 2;
    public const int SetActiveUiRequestSize = 4;
    public const int PingRequestSize = 4;
    public const int PingResponseSize = 8;
    public const int SyncSnapshotRequestSize = 24;
    public const int DeviceErrorEventSize = 4;

    public static void WriteChannelState(Span<byte> dst, ChannelState ch)
    {
        if (dst.Length < ChannelStateSize)
        {
            throw new ArgumentException($"Destination span must be at least {ChannelStateSize} bytes.", nameof(dst));
        }

        BinaryPrimitives.WriteUInt32LittleEndian(dst[0..4], ch.FreqHz);
        BinaryPrimitives.WriteUInt16LittleEndian(dst[4..6], ch.PhaseDeg);
        dst[6] = (byte)ch.Wave;
        dst[7] = ch.GainPct;
        dst[8] = ch.Enabled ? (byte)1 : (byte)0;
        dst[9] = 0;
        dst[10] = 0;
        dst[11] = 0;
    }

    public static ChannelState ReadChannelState(ReadOnlySpan<byte> src)
    {
        if (src.Length < ChannelStateSize)
        {
            throw new ArgumentException($"Source span must be at least {ChannelStateSize} bytes.", nameof(src));
        }

        return new ChannelState(
            FreqHz: BinaryPrimitives.ReadUInt32LittleEndian(src[0..4]),
            PhaseDeg: BinaryPrimitives.ReadUInt16LittleEndian(src[4..6]),
            Wave: (WaveformType)src[6],
            GainPct: src[7],
            Enabled: src[8] != 0);
    }

    public static byte[] EncodeDeviceState(DeviceState state)
    {
        byte[] buf = new byte[DeviceStateSize];
        WriteChannelState(buf.AsSpan(0, ChannelStateSize), state.Ch1);
        WriteChannelState(buf.AsSpan(12, ChannelStateSize), state.Ch2);
        buf[24] = (byte)state.ActiveChannel;
        buf[25] = (byte)state.ActiveParam;
        buf[26] = state.FreqStepIdx;
        buf[27] = state.Flags;
        return buf;
    }

    public static DeviceState DecodeDeviceState(ReadOnlySpan<byte> src)
    {
        if (src.Length < DeviceStateSize)
        {
            throw new ArgumentException($"DeviceState requires {DeviceStateSize} bytes.", nameof(src));
        }

        return new DeviceState(
            Ch1: ReadChannelState(src.Slice(0, ChannelStateSize)),
            Ch2: ReadChannelState(src.Slice(12, ChannelStateSize)),
            ActiveChannel: (ChannelId)src[24],
            ActiveParam: (ActiveParam)src[25],
            FreqStepIdx: src[26],
            Flags: src[27]);
    }

    public static byte[] EncodeSetChannelRequest(SetChannelRequest req)
    {
        byte[] buf = new byte[SetChannelRequestSize];
        buf[0] = (byte)req.Channel;
        buf[1] = (byte)req.FieldMask;
        buf[2] = 0;
        buf[3] = 0;
        WriteChannelState(buf.AsSpan(4, ChannelStateSize), req.State);
        return buf;
    }

    public static SetChannelRequest DecodeSetChannelRequest(ReadOnlySpan<byte> src)
    {
        if (src.Length < SetChannelRequestSize)
        {
            throw new ArgumentException($"SetChannelRequest requires {SetChannelRequestSize} bytes.", nameof(src));
        }

        return new SetChannelRequest(
            Channel: (ChannelId)src[0],
            FieldMask: (ChannelFieldMask)src[1],
            State: ReadChannelState(src.Slice(4, ChannelStateSize)));
    }

    public static byte[] EncodeSetOutputAllRequest(SetOutputAllRequest req) =>
        [req.ChannelMask, req.EnableMask];

    public static SetOutputAllRequest DecodeSetOutputAllRequest(ReadOnlySpan<byte> src)
    {
        if (src.Length < SetOutputAllRequestSize)
        {
            throw new ArgumentException($"SetOutputAllRequest requires {SetOutputAllRequestSize} bytes.", nameof(src));
        }

        return new SetOutputAllRequest(src[0], src[1]);
    }

    public static byte[] EncodeSetActiveUiRequest(SetActiveUiRequest req) =>
        [(byte)req.ActiveChannel, (byte)req.ActiveParam, req.FreqStepIdx, (byte)req.FieldMask];

    public static SetActiveUiRequest DecodeSetActiveUiRequest(ReadOnlySpan<byte> src)
    {
        if (src.Length < SetActiveUiRequestSize)
        {
            throw new ArgumentException($"SetActiveUiRequest requires {SetActiveUiRequestSize} bytes.", nameof(src));
        }

        return new SetActiveUiRequest((ChannelId)src[0], (ActiveParam)src[1], src[2], (ActiveUiFieldMask)src[3]);
    }

    public static byte[] EncodeSyncSnapshotRequest(ChannelState ch1, ChannelState ch2)
    {
        byte[] buf = new byte[SyncSnapshotRequestSize];
        WriteChannelState(buf.AsSpan(0, ChannelStateSize), ch1);
        WriteChannelState(buf.AsSpan(12, ChannelStateSize), ch2);
        return buf;
    }

    public static (ChannelState Ch1, ChannelState Ch2) DecodeSyncSnapshotRequest(ReadOnlySpan<byte> src)
    {
        if (src.Length < SyncSnapshotRequestSize)
        {
            throw new ArgumentException($"SyncSnapshotRequest requires {SyncSnapshotRequestSize} bytes.", nameof(src));
        }

        return (ReadChannelState(src[0..12]), ReadChannelState(src[12..24]));
    }

    public static byte[] EncodePingRequest(uint hostTimestampMs)
    {
        byte[] buf = new byte[PingRequestSize];
        BinaryPrimitives.WriteUInt32LittleEndian(buf, hostTimestampMs);
        return buf;
    }

    public static uint DecodePingRequest(ReadOnlySpan<byte> src) =>
        src.Length >= PingRequestSize ? BinaryPrimitives.ReadUInt32LittleEndian(src[0..4]) : 0;

    public static byte[] EncodePingResponse(PingResponse rsp)
    {
        byte[] buf = new byte[PingResponseSize];
        BinaryPrimitives.WriteUInt32LittleEndian(buf.AsSpan(0, 4), rsp.UptimeMs);
        BinaryPrimitives.WriteUInt32LittleEndian(buf.AsSpan(4, 4), rsp.EchoHostTimestampMs);
        return buf;
    }

    public static PingResponse DecodePingResponse(ReadOnlySpan<byte> src)
    {
        if (src.Length < PingResponseSize)
        {
            throw new ArgumentException($"PingResponse requires {PingResponseSize} bytes.", nameof(src));
        }

        return new PingResponse(
            UptimeMs: BinaryPrimitives.ReadUInt32LittleEndian(src[0..4]),
            EchoHostTimestampMs: BinaryPrimitives.ReadUInt32LittleEndian(src[4..8]));
    }

    public static byte[] EncodeDeviceInfo(DeviceInfo info)
    {
        byte[] buf = new byte[DeviceInfoSize];
        buf[0] = info.ProtoMajor;
        buf[1] = info.ProtoMinor;
        buf[2] = info.FwMajor;
        buf[3] = info.FwMinor;
        buf[4] = info.FwPatch;
        buf[5] = info.ChannelCount;
        BinaryPrimitives.WriteUInt32LittleEndian(buf.AsSpan(8, 4), info.MclkHz);
        BinaryPrimitives.WriteUInt32LittleEndian(buf.AsSpan(12, 4), info.FreqMinHz);
        BinaryPrimitives.WriteUInt32LittleEndian(buf.AsSpan(16, 4), info.FreqMaxHz);
        BinaryPrimitives.WriteUInt32LittleEndian(buf.AsSpan(20, 4), (uint)info.Capabilities);

        byte[] modelBytes = Encoding.UTF8.GetBytes(info.Model ?? string.Empty);
        int copyLen = Math.Min(modelBytes.Length, 16);
        modelBytes.AsSpan(0, copyLen).CopyTo(buf.AsSpan(24, 16));
        return buf;
    }

    public static DeviceInfo DecodeDeviceInfo(ReadOnlySpan<byte> src)
    {
        if (src.Length < DeviceInfoSize)
        {
            throw new ArgumentException($"DeviceInfo requires {DeviceInfoSize} bytes.", nameof(src));
        }

        string model = Encoding.UTF8.GetString(src.Slice(24, 16)).TrimEnd('\0');
        return new DeviceInfo(
            ProtoMajor: src[0],
            ProtoMinor: src[1],
            FwMajor: src[2],
            FwMinor: src[3],
            FwPatch: src[4],
            ChannelCount: src[5],
            MclkHz: BinaryPrimitives.ReadUInt32LittleEndian(src[8..12]),
            FreqMinHz: BinaryPrimitives.ReadUInt32LittleEndian(src[12..16]),
            FreqMaxHz: BinaryPrimitives.ReadUInt32LittleEndian(src[16..20]),
            Capabilities: (DeviceCapabilities)BinaryPrimitives.ReadUInt32LittleEndian(src[20..24]),
            Model: model);
    }

    public static DeviceErrorEvent DecodeDeviceErrorEvent(ReadOnlySpan<byte> src)
    {
        if (src.Length < DeviceErrorEventSize)
        {
            throw new ArgumentException($"DeviceErrorEvent requires {DeviceErrorEventSize} bytes.", nameof(src));
        }

        return new DeviceErrorEvent(
            ErrorCode: BinaryPrimitives.ReadUInt16LittleEndian(src[0..2]),
            Source: src[2],
            Severity: src[3]);
    }
}
