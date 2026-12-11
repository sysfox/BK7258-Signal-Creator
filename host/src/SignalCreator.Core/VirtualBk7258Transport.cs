using System.Diagnostics;
using SignalCreator.Protocol;

namespace SignalCreator.Core;

/// <summary>
/// Faithful in-process BK7258 simulator communicating strictly via BK-SIGP binary frames.
/// Allows full protocol and UI testing before flashing the microcontroller.
/// </summary>
public sealed class VirtualBk7258Transport : IDeviceTransport
{
    private readonly FrameDecoder _decoder = new();
    private readonly Stopwatch _uptime = Stopwatch.StartNew();
    private readonly SemaphoreSlim _stateLock = new(1, 1);
    private DeviceState _state = DeviceState.CreateDefaults();
    private byte _eventSeq = 1;

    public bool IsOpen { get; private set; }
    public string DeviceId => WindowsBleDeviceEnumerator.VirtualDeviceId;

    public event EventHandler<ReadOnlyMemory<byte>>? BytesReceived;
    public event EventHandler<string>? Disconnected { add { } remove { } }

    public Task OpenAsync(CancellationToken ct = default)
    {
        ct.ThrowIfCancellationRequested();
        IsOpen = true;
        return Task.CompletedTask;
    }

    public async Task WriteAsync(ReadOnlyMemory<byte> data, CancellationToken ct = default)
    {
        if (!IsOpen)
        {
            throw new InvalidOperationException("Virtual transport is not open.");
        }

        IReadOnlyList<ProtocolFrame> frames;
        await _stateLock.WaitAsync(ct).ConfigureAwait(false);
        try
        {
            frames = _decoder.Feed(data.Span);
        }
        finally
        {
            _stateLock.Release();
        }

        foreach (ProtocolFrame req in frames)
        {
            byte[] rspBytes = await HandleRequestAsync(req, ct).ConfigureAwait(false);
            // Deliver asynchronously like a real BLE GATT notification transfer
            _ = Task.Run(() => BytesReceived?.Invoke(this, rspBytes), CancellationToken.None);
        }
    }

    /// <summary>
    /// Simulates a user turning the EC11 encoder or pressing physical keys on the board,
    /// pushing an unsolicited EVT_STATE_CHANGED frame to the host.
    /// </summary>
    public async Task SimulateHardwareUpdateAsync(Func<DeviceState, DeviceState> mutator)
    {
        if (!IsOpen)
        {
            return;
        }

        byte[] evtBytes;
        await _stateLock.WaitAsync().ConfigureAwait(false);
        try
        {
            var next = mutator(_state);
            _state = next with
            {
                Ch1 = next.Ch1.Clamped(),
                Ch2 = next.Ch2.Clamped(),
                FreqStepIdx = Math.Min(next.FreqStepIdx, ProtocolConstants.MaxFreqStepIdx),
            };
            evtBytes = FrameCodec.Encode(
                MessageType.Event,
                unchecked(_eventSeq++),
                CommandId.EvtStateChanged,
                ProtocolStatus.Ok,
                PayloadCodec.EncodeDeviceState(_state));
        }
        finally
        {
            _stateLock.Release();
        }

        BytesReceived?.Invoke(this, evtBytes);
    }

    private async Task<byte[]> HandleRequestAsync(ProtocolFrame req, CancellationToken ct)
    {
        await _stateLock.WaitAsync(ct).ConfigureAwait(false);
        try
        {
            switch (req.Command)
            {
                case CommandId.Ping:
                {
                    uint echo = PayloadCodec.DecodePingRequest(req.Payload.Span);
                    var rsp = new PingResponse((uint)_uptime.ElapsedMilliseconds, echo);
                    return EncodeRsp(req.Sequence, req.Command, ProtocolStatus.Ok, PayloadCodec.EncodePingResponse(rsp));
                }

                case CommandId.GetInfo:
                {
                    var info = new DeviceInfo(
                        ProtoMajor: 1,
                        ProtoMinor: 0,
                        FwMajor: 1,
                        FwMinor: 0,
                        FwPatch: 0,
                        ChannelCount: 2,
                        MclkHz: ProtocolConstants.MclkHz,
                        FreqMinHz: ProtocolConstants.FreqMinHz,
                        FreqMaxHz: ProtocolConstants.FreqMaxHz,
                        Capabilities: DeviceCapabilities.Ad9833
                                      | DeviceCapabilities.Mcp4725
                                      | DeviceCapabilities.St7789
                                      | DeviceCapabilities.Ec11
                                      | DeviceCapabilities.BleGatt,
                        Model: "BK7258-SIGGEN");
                    return EncodeRsp(req.Sequence, req.Command, ProtocolStatus.Ok, PayloadCodec.EncodeDeviceInfo(info));
                }

                case CommandId.GetState:
                    return EncodeStateRsp(req.Sequence, req.Command);

                case CommandId.SetChannel:
                {
                    if (req.Payload.Length < PayloadCodec.SetChannelRequestSize)
                    {
                        return EncodeRsp(req.Sequence, req.Command, ProtocolStatus.ErrInvalidParam, []);
                    }

                    var cmd = PayloadCodec.DecodeSetChannelRequest(req.Payload.Span);
                    if (cmd.Channel is not (ChannelId.Ch1 or ChannelId.Ch2))
                    {
                        return EncodeRsp(req.Sequence, req.Command, ProtocolStatus.ErrInvalidParam, []);
                    }

                    ChannelState current = cmd.Channel == ChannelId.Ch1 ? _state.Ch1 : _state.Ch2;
                    ChannelState merged = new(
                        FreqHz: cmd.FieldMask.HasFlag(ChannelFieldMask.Freq) ? cmd.State.FreqHz : current.FreqHz,
                        PhaseDeg: cmd.FieldMask.HasFlag(ChannelFieldMask.Phase) ? cmd.State.PhaseDeg : current.PhaseDeg,
                        Wave: cmd.FieldMask.HasFlag(ChannelFieldMask.Wave) ? cmd.State.Wave : current.Wave,
                        GainPct: cmd.FieldMask.HasFlag(ChannelFieldMask.Gain) ? cmd.State.GainPct : current.GainPct,
                        Enabled: cmd.FieldMask.HasFlag(ChannelFieldMask.Enabled) ? cmd.State.Enabled : current.Enabled);
                    merged = merged.Clamped();

                    _state = cmd.Channel == ChannelId.Ch1
                        ? _state with { Ch1 = merged, ActiveChannel = ChannelId.Ch1 }
                        : _state with { Ch2 = merged, ActiveChannel = ChannelId.Ch2 };

                    return EncodeStateRsp(req.Sequence, req.Command);
                }

                case CommandId.SetOutputAll:
                {
                    if (req.Payload.Length < PayloadCodec.SetOutputAllRequestSize)
                    {
                        return EncodeRsp(req.Sequence, req.Command, ProtocolStatus.ErrInvalidParam, []);
                    }

                    var cmd = PayloadCodec.DecodeSetOutputAllRequest(req.Payload.Span);
                    ChannelState ch1 = (cmd.ChannelMask & 0x01) != 0
                        ? _state.Ch1 with { Enabled = (cmd.EnableMask & 0x01) != 0 }
                        : _state.Ch1;
                    ChannelState ch2 = (cmd.ChannelMask & 0x02) != 0
                        ? _state.Ch2 with { Enabled = (cmd.EnableMask & 0x02) != 0 }
                        : _state.Ch2;
                    _state = _state with { Ch1 = ch1, Ch2 = ch2 };
                    return EncodeStateRsp(req.Sequence, req.Command);
                }

                case CommandId.SetActiveUi:
                {
                    if (req.Payload.Length < PayloadCodec.SetActiveUiRequestSize)
                    {
                        return EncodeRsp(req.Sequence, req.Command, ProtocolStatus.ErrInvalidParam, []);
                    }

                    var cmd = PayloadCodec.DecodeSetActiveUiRequest(req.Payload.Span);
                    _state = _state with
                    {
                        ActiveChannel = cmd.FieldMask.HasFlag(ActiveUiFieldMask.ActiveChannel)
                            ? cmd.ActiveChannel
                            : _state.ActiveChannel,
                        ActiveParam = cmd.FieldMask.HasFlag(ActiveUiFieldMask.ActiveParam)
                            ? cmd.ActiveParam
                            : _state.ActiveParam,
                        FreqStepIdx = cmd.FieldMask.HasFlag(ActiveUiFieldMask.FreqStepIdx)
                            ? Math.Min(cmd.FreqStepIdx, ProtocolConstants.MaxFreqStepIdx)
                            : _state.FreqStepIdx,
                    };
                    return EncodeStateRsp(req.Sequence, req.Command);
                }

                case CommandId.ResetDefaults:
                    _state = DeviceState.CreateDefaults();
                    return EncodeStateRsp(req.Sequence, req.Command);

                case CommandId.SetSyncSnapshot:
                {
                    if (req.Payload.Length < PayloadCodec.SyncSnapshotRequestSize)
                    {
                        return EncodeRsp(req.Sequence, req.Command, ProtocolStatus.ErrInvalidParam, []);
                    }

                    var (ch1, ch2) = PayloadCodec.DecodeSyncSnapshotRequest(req.Payload.Span);
                    _state = _state with { Ch1 = ch1.Clamped(), Ch2 = ch2.Clamped() };
                    return EncodeStateRsp(req.Sequence, req.Command);
                }

                default:
                    return EncodeRsp(req.Sequence, req.Command, ProtocolStatus.ErrInvalidCmd, []);
            }
        }
        finally
        {
            _stateLock.Release();
        }
    }

    private byte[] EncodeStateRsp(byte seq, CommandId cmd) =>
        EncodeRsp(seq, cmd, ProtocolStatus.Ok, PayloadCodec.EncodeDeviceState(_state));

    private static byte[] EncodeRsp(byte seq, CommandId cmd, ProtocolStatus status, ReadOnlySpan<byte> payload) =>
        FrameCodec.Encode(MessageType.Response, seq, cmd, status, payload);

    public Task CloseAsync()
    {
        IsOpen = false;
        return Task.CompletedTask;
    }

    public ValueTask DisposeAsync()
    {
        IsOpen = false;
        _stateLock.Dispose();
        return ValueTask.CompletedTask;
    }
}
