using SignalCreator.Protocol;

namespace SignalCreator.Protocol.Tests;

public sealed class PayloadCodecTests
{
    [Fact]
    public void DeviceState_RoundTrip_MatchesExact28ByteLayout()
    {
        var state = new DeviceState(
            Ch1: new ChannelState(1_250_000, 90, WaveformType.Sine, 75, true),
            Ch2: new ChannelState(10_000, 180, WaveformType.Square, 40, false),
            ActiveChannel: ChannelId.Ch2,
            ActiveParam: ActiveParam.Phase,
            FreqStepIdx: 4,
            Flags: 0x01);

        byte[] bytes = PayloadCodec.EncodeDeviceState(state);

        Assert.Equal(28, bytes.Length);
        // CH1 freq_hz = 1_250_000 = 0x001312D0 -> D0 12 13 00
        Assert.Equal(0xD0, bytes[0]);
        Assert.Equal(0x12, bytes[1]);
        Assert.Equal(0x13, bytes[2]);
        Assert.Equal(0x00, bytes[3]);
        // CH1 phase_deg = 90 -> 5A 00
        Assert.Equal(0x5A, bytes[4]);
        Assert.Equal(0x00, bytes[5]);
        // CH1 wave=0, gain=75, enabled=1
        Assert.Equal((byte)0, bytes[6]);
        Assert.Equal((byte)75, bytes[7]);
        Assert.Equal((byte)1, bytes[8]);
        // Tail metadata
        Assert.Equal((byte)1, bytes[24]); // ActiveChannel = Ch2
        Assert.Equal((byte)2, bytes[25]); // ActiveParam = Phase
        Assert.Equal((byte)4, bytes[26]); // FreqStepIdx = 4
        Assert.Equal((byte)1, bytes[27]); // Flags

        var decoded = PayloadCodec.DecodeDeviceState(bytes);
        Assert.Equal(state, decoded);
    }

    [Fact]
    public void SetChannelRequest_EncodeAndDecode_Produces16ByteAlignedPayload()
    {
        var req = new SetChannelRequest(
            Channel: ChannelId.Ch1,
            FieldMask: ChannelFieldMask.Freq | ChannelFieldMask.Enabled,
            State: new ChannelState(500_000, 45, WaveformType.Triangle, 80, true));

        byte[] bytes = PayloadCodec.EncodeSetChannelRequest(req);

        Assert.Equal(16, bytes.Length);
        Assert.Equal((byte)0, bytes[0]);
        Assert.Equal((byte)(ChannelFieldMask.Freq | ChannelFieldMask.Enabled), bytes[1]);

        var decoded = PayloadCodec.DecodeSetChannelRequest(bytes);
        Assert.Equal(req, decoded);
    }

    [Fact]
    public void DeviceInfo_RoundTrip_DecodesModelAndLimits()
    {
        var info = new DeviceInfo(
            ProtoMajor: 1,
            ProtoMinor: 0,
            FwMajor: 1,
            FwMinor: 2,
            FwPatch: 3,
            ChannelCount: 2,
            MclkHz: 25_000_000,
            FreqMinHz: 1,
            FreqMaxHz: 12_500_000,
            Capabilities: DeviceCapabilities.Ad9833 | DeviceCapabilities.Mcp4725 | DeviceCapabilities.BleGatt,
            Model: "BK7258-SIGGEN");

        byte[] bytes = PayloadCodec.EncodeDeviceInfo(info);
        Assert.Equal(40, bytes.Length);

        var decoded = PayloadCodec.DecodeDeviceInfo(bytes);
        Assert.Equal(info, decoded);
    }

    [Fact]
    public void ChannelState_Clamp_EnforcesHardwareLimits()
    {
        var raw = new ChannelState(FreqHz: 99_000_000, PhaseDeg: 400, Wave: WaveformType.Square, GainPct: 150, Enabled: true);

        var clamped = raw.Clamped();

        Assert.Equal(12_500_000u, clamped.FreqHz);
        Assert.Equal((ushort)359, clamped.PhaseDeg);
        Assert.Equal((byte)100, clamped.GainPct);
        Assert.Equal(WaveformType.Square, clamped.Wave);
        Assert.True(clamped.Enabled);
    }

    [Fact]
    public void SetOutputAllAndActiveUiAndSyncSnapshot_RoundTrip_Succeeds()
    {
        var outReq = new SetOutputAllRequest(ChannelMask: 0x03, EnableMask: 0x01);
        byte[] outBytes = PayloadCodec.EncodeSetOutputAllRequest(outReq);
        Assert.Equal([0x03, 0x01], outBytes);
        Assert.Equal(outReq, PayloadCodec.DecodeSetOutputAllRequest(outBytes));

        var uiReq = new SetActiveUiRequest(ChannelId.Ch2, ActiveParam.Gain, 5, ActiveUiFieldMask.All);
        byte[] uiBytes = PayloadCodec.EncodeSetActiveUiRequest(uiReq);
        Assert.Equal([1, 1, 5, 7], uiBytes);
        Assert.Equal(uiReq, PayloadCodec.DecodeSetActiveUiRequest(uiBytes));

        var ch1 = new ChannelState(2_500, 30, WaveformType.Sine, 50, true);
        var ch2 = new ChannelState(75_000, 120, WaveformType.Triangle, 85, false);
        byte[] snapBytes = PayloadCodec.EncodeSyncSnapshotRequest(ch1, ch2);
        Assert.Equal(24, snapBytes.Length);
        var (d1, d2) = PayloadCodec.DecodeSyncSnapshotRequest(snapBytes);
        Assert.Equal(ch1, d1);
        Assert.Equal(ch2, d2);

        var pingRsp = new PingResponse(UptimeMs: 123_456, EchoHostTimestampMs: 789);
        byte[] pingBytes = PayloadCodec.EncodePingResponse(pingRsp);
        Assert.Equal(pingRsp, PayloadCodec.DecodePingResponse(pingBytes));
    }
}
