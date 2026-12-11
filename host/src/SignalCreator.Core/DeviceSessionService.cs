using System.Collections.Concurrent;
using System.Diagnostics;
using SignalCreator.Protocol;

namespace SignalCreator.Core;

public sealed record PacketLogEntry(
    DateTimeOffset Timestamp,
    string Direction,
    CommandId Command,
    byte Sequence,
    ProtocolStatus Status,
    int PayloadLength,
    string HexFrame,
    string Summary);

public sealed class DeviceSessionService : IAsyncDisposable
{
    private readonly TimeSpan _requestTimeout;
    private readonly int _maxRetries;
    private readonly FrameDecoder _decoder = new();
    private readonly SemaphoreSlim _txLock = new(1, 1);
    private readonly ConcurrentDictionary<(byte Seq, CommandId Cmd), TaskCompletionSource<ProtocolFrame>> _pending = new();

    private IDeviceTransport? _transport;
    private byte _nextSeq = 1;
    private long _txFrames;
    private long _rxFrames;

    public DeviceSessionService(TimeSpan? requestTimeout = null, int maxRetries = 2)
    {
        _requestTimeout = requestTimeout ?? TimeSpan.FromMilliseconds(800);
        _maxRetries = Math.Max(0, maxRetries);
    }

    public bool IsConnected { get; private set; }
    public string? ActiveDeviceId => _transport?.DeviceId;
    public DeviceInfo? DeviceInfo { get; private set; }
    public DeviceState? CurrentState { get; private set; }
    public double LastRttMs { get; private set; }
    public long TxFrameCount => Interlocked.Read(ref _txFrames);
    public long RxFrameCount => Interlocked.Read(ref _rxFrames);
    public int CrcErrorCount => _decoder.CrcErrorCount;
    public long DroppedBytes => _decoder.DroppedBytes;

    public event EventHandler<DeviceState>? StateChanged;
    public event EventHandler<bool>? ConnectionChanged;
    public event EventHandler<PacketLogEntry>? PacketLogged;
    public event EventHandler<DeviceErrorEvent>? DeviceErrorReceived;

    public async Task ConnectAsync(IDeviceTransport transport, CancellationToken ct = default)
    {
        ArgumentNullException.ThrowIfNull(transport);
        await DisconnectAsync().ConfigureAwait(false);

        _decoder.Reset();
        _transport = transport;
        _transport.BytesReceived += OnBytesReceived;
        _transport.Disconnected += OnTransportDisconnected;

        try
        {
            await _transport.OpenAsync(ct).ConfigureAwait(false);

            await PingInternalAsync(ct).ConfigureAwait(false);
            var infoFrame = await SendRequestAsync(CommandId.GetInfo, [], ct).ConfigureAwait(false);
            DeviceInfo = PayloadCodec.DecodeDeviceInfo(infoFrame.Payload.Span);

            var stateFrame = await SendRequestAsync(CommandId.GetState, [], ct).ConfigureAwait(false);
            var state = PayloadCodec.DecodeDeviceState(stateFrame.Payload.Span);

            IsConnected = true;
            UpdateState(state);
            ConnectionChanged?.Invoke(this, true);
        }
        catch
        {
            await DisconnectAsync().ConfigureAwait(false);
            throw;
        }
    }

    public async Task DisconnectAsync()
    {
        var transport = _transport;
        _transport = null;

        bool wasConnected = IsConnected;
        IsConnected = false;
        DeviceInfo = null;

        foreach (var kvp in _pending)
        {
            if (_pending.TryRemove(kvp.Key, out var tcs))
            {
                tcs.TrySetCanceled();
            }
        }

        if (transport is not null)
        {
            transport.BytesReceived -= OnBytesReceived;
            transport.Disconnected -= OnTransportDisconnected;
            await transport.CloseAsync().ConfigureAwait(false);
            await transport.DisposeAsync().ConfigureAwait(false);
        }

        if (wasConnected)
        {
            ConnectionChanged?.Invoke(this, false);
        }
    }

    public async Task<PingResponse> PingAsync(CancellationToken ct = default)
    {
        EnsureConnected();
        return await PingInternalAsync(ct).ConfigureAwait(false);
    }

    private async Task<PingResponse> PingInternalAsync(CancellationToken ct)
    {
        uint hostTs = unchecked((uint)Environment.TickCount64);
        var sw = Stopwatch.StartNew();
        var rsp = await SendRequestAsync(CommandId.Ping, PayloadCodec.EncodePingRequest(hostTs), ct).ConfigureAwait(false);
        sw.Stop();
        LastRttMs = sw.Elapsed.TotalMilliseconds;
        return PayloadCodec.DecodePingResponse(rsp.Payload.Span);
    }

    public async Task<DeviceState> GetStateAsync(CancellationToken ct = default)
    {
        EnsureConnected();
        var rsp = await SendRequestAsync(CommandId.GetState, [], ct).ConfigureAwait(false);
        var state = PayloadCodec.DecodeDeviceState(rsp.Payload.Span);
        UpdateState(state);
        return state;
    }

    public async Task<DeviceState> SetChannelAsync(
        ChannelId channel,
        ChannelFieldMask mask,
        ChannelState state,
        CancellationToken ct = default)
    {
        EnsureConnected();
        byte[] payload = PayloadCodec.EncodeSetChannelRequest(new SetChannelRequest(channel, mask, state));
        var rsp = await SendRequestAsync(CommandId.SetChannel, payload, ct).ConfigureAwait(false);
        var updated = PayloadCodec.DecodeDeviceState(rsp.Payload.Span);
        UpdateState(updated);
        return updated;
    }

    public async Task<DeviceState> SetOutputAllAsync(bool ch1Enabled, bool ch2Enabled, CancellationToken ct = default)
    {
        EnsureConnected();
        byte enMask = (byte)((ch1Enabled ? 0x01 : 0x00) | (ch2Enabled ? 0x02 : 0x00));
        byte[] payload = PayloadCodec.EncodeSetOutputAllRequest(new SetOutputAllRequest(0x03, enMask));
        var rsp = await SendRequestAsync(CommandId.SetOutputAll, payload, ct).ConfigureAwait(false);
        var updated = PayloadCodec.DecodeDeviceState(rsp.Payload.Span);
        UpdateState(updated);
        return updated;
    }

    public async Task<DeviceState> SetActiveUiAsync(
        ChannelId activeChannel,
        ActiveParam activeParam,
        byte freqStepIdx,
        ActiveUiFieldMask mask = ActiveUiFieldMask.All,
        CancellationToken ct = default)
    {
        EnsureConnected();
        byte[] payload = PayloadCodec.EncodeSetActiveUiRequest(
            new SetActiveUiRequest(activeChannel, activeParam, freqStepIdx, mask));
        var rsp = await SendRequestAsync(CommandId.SetActiveUi, payload, ct).ConfigureAwait(false);
        var updated = PayloadCodec.DecodeDeviceState(rsp.Payload.Span);
        UpdateState(updated);
        return updated;
    }

    public async Task<DeviceState> ResetDefaultsAsync(CancellationToken ct = default)
    {
        EnsureConnected();
        var rsp = await SendRequestAsync(CommandId.ResetDefaults, [], ct).ConfigureAwait(false);
        var updated = PayloadCodec.DecodeDeviceState(rsp.Payload.Span);
        UpdateState(updated);
        return updated;
    }

    public async Task<DeviceState> ApplySnapshotAsync(ChannelState ch1, ChannelState ch2, CancellationToken ct = default)
    {
        EnsureConnected();
        byte[] payload = PayloadCodec.EncodeSyncSnapshotRequest(ch1, ch2);
        var rsp = await SendRequestAsync(CommandId.SetSyncSnapshot, payload, ct).ConfigureAwait(false);
        var updated = PayloadCodec.DecodeDeviceState(rsp.Payload.Span);
        UpdateState(updated);
        return updated;
    }

    private async Task<ProtocolFrame> SendRequestAsync(CommandId cmd, byte[] payload, CancellationToken ct)
    {
        var transport = _transport ?? throw new InvalidOperationException("No transport attached.");

        for (int attempt = 0; attempt <= _maxRetries; attempt++)
        {
            await _txLock.WaitAsync(ct).ConfigureAwait(false);
            byte seq;
            byte[] wire;
            var tcs = new TaskCompletionSource<ProtocolFrame>(TaskCreationOptions.RunContinuationsAsynchronously);

            try
            {
                seq = unchecked(_nextSeq++);
                wire = FrameCodec.Encode(MessageType.Request, seq, cmd, ProtocolStatus.Ok, payload);
                _pending[(seq, cmd)] = tcs;

                await transport.WriteAsync(wire, ct).ConfigureAwait(false);
                Interlocked.Increment(ref _txFrames);
                LogPacket("TX", cmd, seq, ProtocolStatus.Ok, payload.Length, wire, $"{cmd} ({payload.Length}B)");
            }
            catch
            {
                _txLock.Release();
                throw;
            }
            _txLock.Release();

            try
            {
                ProtocolFrame rsp = await tcs.Task.WaitAsync(_requestTimeout, ct).ConfigureAwait(false);
                if (rsp.Status == ProtocolStatus.ErrCrc && attempt < _maxRetries)
                {
                    continue;
                }

                if (rsp.Status != ProtocolStatus.Ok)
                {
                    throw new ProtocolCommandException(cmd, rsp.Status);
                }

                return rsp;
            }
            catch (TimeoutException) when (attempt < _maxRetries)
            {
                _pending.TryRemove((seq, cmd), out _);
            }
            catch
            {
                _pending.TryRemove((seq, cmd), out _);
                throw;
            }
        }

        throw new TimeoutException($"Command {cmd} timed out after {_maxRetries + 1} attempts.");
    }

    private void OnBytesReceived(object? sender, ReadOnlyMemory<byte> chunk)
    {
        IReadOnlyList<ProtocolFrame> frames;
        lock (_decoder)
        {
            frames = _decoder.Feed(chunk.Span);
        }

        foreach (ProtocolFrame frame in frames)
        {
            Interlocked.Increment(ref _rxFrames);
            byte[] raw = FrameCodec.Encode(frame.Type, frame.Sequence, frame.Command, frame.Status, frame.Payload.Span);
            string dir = frame.Type == MessageType.Event ? "EVT" : "RX";
            LogPacket(dir, frame.Command, frame.Sequence, frame.Status, frame.Payload.Length, raw,
                $"{frame.Command} [{frame.Status}] ({frame.Payload.Length}B)");

            if (frame.Type == MessageType.Response)
            {
                if (_pending.TryRemove((frame.Sequence, frame.Command), out var tcs))
                {
                    tcs.TrySetResult(frame);
                }
            }
            else if (frame.Type == MessageType.Event)
            {
                HandleEvent(frame);
            }
        }
    }

    private void HandleEvent(ProtocolFrame frame)
    {
        if (frame.Command == CommandId.EvtStateChanged && frame.Payload.Length >= PayloadCodec.DeviceStateSize)
        {
            var state = PayloadCodec.DecodeDeviceState(frame.Payload.Span);
            UpdateState(state);
        }
        else if (frame.Command == CommandId.EvtError && frame.Payload.Length >= PayloadCodec.DeviceErrorEventSize)
        {
            var err = PayloadCodec.DecodeDeviceErrorEvent(frame.Payload.Span);
            DeviceErrorReceived?.Invoke(this, err);
        }
    }

    private void OnTransportDisconnected(object? sender, string reason)
    {
        _ = DisconnectAsync();
    }

    private void UpdateState(DeviceState state)
    {
        CurrentState = state;
        StateChanged?.Invoke(this, state);
    }

    private void EnsureConnected()
    {
        if (!IsConnected || _transport is null)
        {
            throw new InvalidOperationException("Device is not connected.");
        }
    }

    private void LogPacket(
        string direction,
        CommandId cmd,
        byte seq,
        ProtocolStatus status,
        int payloadLength,
        byte[] frameBytes,
        string summary)
    {
        string hex = Convert.ToHexString(frameBytes);
        PacketLogged?.Invoke(this, new PacketLogEntry(
            DateTimeOffset.Now,
            direction,
            cmd,
            seq,
            status,
            payloadLength,
            hex,
            summary));
    }

    public async ValueTask DisposeAsync()
    {
        await DisconnectAsync().ConfigureAwait(false);
        _txLock.Dispose();
    }
}

public sealed class ProtocolCommandException(CommandId command, ProtocolStatus status)
    : Exception($"Device returned {status} for {command}.")
{
    public CommandId Command { get; } = command;
    public ProtocolStatus Status { get; } = status;
}
