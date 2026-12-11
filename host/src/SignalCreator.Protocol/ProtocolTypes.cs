namespace SignalCreator.Protocol;

public static class ProtocolConstants
{
    public const byte Sof0 = 0xAA;
    public const byte Sof1 = 0x55;
    public const byte Version = 0x01;
    public const int HeaderSize = 9;
    public const int CrcSize = 2;
    public const int MaxPayloadLength = 256;

    public const uint MclkHz = 25_000_000;
    public const uint FreqMinHz = 1;
    public const uint FreqMaxHz = 12_500_000;
    public const ushort PhaseMaxDeg = 359;
    public const byte GainMaxPct = 100;
    public const byte MaxFreqStepIdx = 6;
}

public enum MessageType : byte
{
    Request = 0x01,
    Response = 0x02,
    Event = 0x03,
}

public enum CommandId : byte
{
    Ping = 0x01,
    GetInfo = 0x02,
    GetState = 0x10,
    SetChannel = 0x11,
    SetOutputAll = 0x12,
    SetActiveUi = 0x13,
    ResetDefaults = 0x14,
    SetSyncSnapshot = 0x20,
    EvtStateChanged = 0x80,
    EvtError = 0x81,
}

public enum ProtocolStatus : byte
{
    Ok = 0x00,
    ErrInvalidCmd = 0x01,
    ErrInvalidParam = 0x02,
    ErrBusy = 0x03,
    ErrHwFault = 0x04,
    ErrCrc = 0x05,
    ErrUnsupported = 0x06,
}

public enum ChannelId : byte
{
    Ch1 = 0,
    Ch2 = 1,
}

public enum WaveformType : byte
{
    Sine = 0,
    Triangle = 1,
    Square = 2,
}

public enum ActiveParam : byte
{
    Freq = 0,
    Gain = 1,
    Phase = 2,
    Wave = 3,
}

[Flags]
public enum ChannelFieldMask : byte
{
    None = 0,
    Wave = 1 << 0,
    Freq = 1 << 1,
    Phase = 1 << 2,
    Gain = 1 << 3,
    Enabled = 1 << 4,
    All = Wave | Freq | Phase | Gain | Enabled,
}

[Flags]
public enum ActiveUiFieldMask : byte
{
    None = 0,
    ActiveChannel = 1 << 0,
    ActiveParam = 1 << 1,
    FreqStepIdx = 1 << 2,
    All = ActiveChannel | ActiveParam | FreqStepIdx,
}

[Flags]
public enum DeviceCapabilities : uint
{
    None = 0,
    Ad9833 = 1u << 0,
    Mcp4725 = 1u << 1,
    St7789 = 1u << 2,
    Ec11 = 1u << 3,
    BleGatt = 1u << 4,
}

public readonly record struct ChannelState(
    uint FreqHz,
    ushort PhaseDeg,
    WaveformType Wave,
    byte GainPct,
    bool Enabled)
{
    public ChannelState Clamped()
    {
        uint freq = Math.Clamp(FreqHz, ProtocolConstants.FreqMinHz, ProtocolConstants.FreqMaxHz);
        ushort phase = Math.Clamp(PhaseDeg, (ushort)0, ProtocolConstants.PhaseMaxDeg);
        WaveformType wave = Enum.IsDefined(Wave) ? Wave : WaveformType.Sine;
        byte gain = Math.Min(GainPct, ProtocolConstants.GainMaxPct);
        return new ChannelState(freq, phase, wave, gain, Enabled);
    }
}

public sealed record DeviceState(
    ChannelState Ch1,
    ChannelState Ch2,
    ChannelId ActiveChannel,
    ActiveParam ActiveParam,
    byte FreqStepIdx,
    byte Flags)
{
    /// <summary>
    /// Creates default state matching ap/app/ui_app.c init_default_state().
    /// </summary>
    public static DeviceState CreateDefaults() => new(
        Ch1: new ChannelState(1_000, 0, WaveformType.Sine, 60, true),
        Ch2: new ChannelState(10_000, 0, WaveformType.Triangle, 60, true),
        ActiveChannel: ChannelId.Ch1,
        ActiveParam: ActiveParam.Freq,
        FreqStepIdx: 3,
        Flags: 0x01);
}

public sealed record DeviceInfo(
    byte ProtoMajor,
    byte ProtoMinor,
    byte FwMajor,
    byte FwMinor,
    byte FwPatch,
    byte ChannelCount,
    uint MclkHz,
    uint FreqMinHz,
    uint FreqMaxHz,
    DeviceCapabilities Capabilities,
    string Model);

public readonly record struct SetChannelRequest(
    ChannelId Channel,
    ChannelFieldMask FieldMask,
    ChannelState State);

public readonly record struct SetOutputAllRequest(
    byte ChannelMask,
    byte EnableMask);

public readonly record struct SetActiveUiRequest(
    ChannelId ActiveChannel,
    ActiveParam ActiveParam,
    byte FreqStepIdx,
    ActiveUiFieldMask FieldMask);

public readonly record struct PingResponse(
    uint UptimeMs,
    uint EchoHostTimestampMs);

public readonly record struct DeviceErrorEvent(
    ushort ErrorCode,
    byte Source,
    byte Severity);

public sealed record ProtocolFrame(
    MessageType Type,
    byte Sequence,
    CommandId Command,
    ProtocolStatus Status,
    ReadOnlyMemory<byte> Payload);
