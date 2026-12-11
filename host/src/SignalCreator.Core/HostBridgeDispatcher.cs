using System.Text.Json;
using SignalCreator.Protocol;

namespace SignalCreator.Core;

public sealed class HostBridgeDispatcher : IDisposable
{
    public static readonly JsonSerializerOptions JsonOptions = new()
    {
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
        PropertyNameCaseInsensitive = true,
    };

    private readonly DeviceSessionService _session;
    private readonly SweepEngine _sweep;
    private readonly PresetStore _presets;
    private readonly IBluetoothDeviceEnumerator _devices;
    private readonly Action<string> _emitEvent;
    private VirtualBk7258Transport? _activeVirtual;
    private Task? _sweepTask;

    public HostBridgeDispatcher(
        DeviceSessionService session,
        SweepEngine sweep,
        PresetStore presets,
        IBluetoothDeviceEnumerator devices,
        Action<string> emitEvent)
    {
        _session = session;
        _sweep = sweep;
        _presets = presets;
        _devices = devices;
        _emitEvent = emitEvent;

        _session.StateChanged += OnSessionStateChanged;
        _session.ConnectionChanged += OnSessionConnectionChanged;
        _session.PacketLogged += OnSessionPacketLogged;
        _session.DeviceErrorReceived += OnSessionErrorReceived;
        _sweep.ProgressChanged += OnSweepProgressChanged;
    }

    public async Task<string> HandleMessageAsync(string rawJson, CancellationToken ct = default)
    {
        string id = string.Empty;
        try
        {
            using var doc = JsonDocument.Parse(rawJson);
            var root = doc.RootElement;
            id = root.TryGetProperty("id", out var idEl) ? idEl.GetString() ?? string.Empty : string.Empty;
            string type = root.GetProperty("type").GetString() ?? string.Empty;
            root.TryGetProperty("payload", out var payload);

            object? data = type switch
            {
                "init" => await BuildSnapshotAsync(ct).ConfigureAwait(false),
                "scanDevices" => await _devices.ScanDevicesAsync(ct).ConfigureAwait(false),
                "connect" => await HandleConnectAsync(payload, ct).ConfigureAwait(false),
                "disconnect" => await HandleDisconnectAsync().ConfigureAwait(false),
                "ping" => await HandlePingAsync(ct).ConfigureAwait(false),
                "setChannel" => await HandleSetChannelAsync(payload, ct).ConfigureAwait(false),
                "setOutputAll" => await HandleSetOutputAllAsync(payload, ct).ConfigureAwait(false),
                "setActiveUi" => await HandleSetActiveUiAsync(payload, ct).ConfigureAwait(false),
                "applySnapshot" => await HandleApplySnapshotAsync(payload, ct).ConfigureAwait(false),
                "resetDefaults" => await _session.ResetDefaultsAsync(ct).ConfigureAwait(false),
                "startSweep" => HandleStartSweep(payload),
                "stopSweep" => HandleStopSweep(),
                "savePreset" => await HandleSavePresetAsync(payload, ct).ConfigureAwait(false),
                "deletePreset" => await HandleDeletePresetAsync(payload, ct).ConfigureAwait(false),
                "simulateKnob" => await HandleSimulateKnobAsync(payload).ConfigureAwait(false),
                _ => throw new InvalidOperationException($"Unknown bridge command '{type}'."),
            };

            return JsonSerializer.Serialize(new { id, ok = true, data }, JsonOptions);
        }
        catch (Exception ex)
        {
            return JsonSerializer.Serialize(new { id, ok = false, error = ex.Message }, JsonOptions);
        }
    }

    private async Task<object> BuildSnapshotAsync(CancellationToken ct)
    {
        var presets = await _presets.LoadAsync(ct).ConfigureAwait(false);
        var devices = await _devices.ScanDevicesAsync(ct).ConfigureAwait(false);
        return new
        {
            devices,
            isConnected = _session.IsConnected,
            activeDeviceId = _session.ActiveDeviceId,
            isVirtual = _activeVirtual is not null,
            deviceInfo = _session.DeviceInfo,
            state = _session.CurrentState,
            lastRttMs = _session.LastRttMs,
            stats = BuildStats(),
            presets,
            isSweepRunning = _sweep.IsRunning,
        };
    }

    private async Task<object> HandleConnectAsync(JsonElement payload, CancellationToken ct)
    {
        string deviceId = payload.GetProperty("deviceId").GetString()
            ?? throw new ArgumentException("deviceId is required.");

        _sweep.Stop();
        _activeVirtual = null;

        IDeviceTransport transport;
        if (string.Equals(deviceId, WindowsBleDeviceEnumerator.VirtualDeviceId, StringComparison.OrdinalIgnoreCase))
        {
            _activeVirtual = new VirtualBk7258Transport();
            transport = _activeVirtual;
        }
        else
        {
            transport = new WindowsBleTransport(deviceId);
        }

        await _session.ConnectAsync(transport, ct).ConfigureAwait(false);
        return new
        {
            isConnected = _session.IsConnected,
            activeDeviceId = _session.ActiveDeviceId,
            isVirtual = _activeVirtual is not null,
            deviceInfo = _session.DeviceInfo,
            state = _session.CurrentState,
            lastRttMs = _session.LastRttMs,
            stats = BuildStats(),
        };
    }

    private async Task<object> HandleDisconnectAsync()
    {
        _sweep.Stop();
        _activeVirtual = null;
        await _session.DisconnectAsync().ConfigureAwait(false);
        return new { isConnected = false };
    }

    private async Task<object> HandlePingAsync(CancellationToken ct)
    {
        var rsp = await _session.PingAsync(ct).ConfigureAwait(false);
        return new
        {
            uptimeMs = rsp.UptimeMs,
            lastRttMs = _session.LastRttMs,
            stats = BuildStats(),
        };
    }

    private async Task<DeviceState> HandleSetChannelAsync(JsonElement payload, CancellationToken ct)
    {
        var ch = (ChannelId)payload.GetProperty("channel").GetByte();
        var mask = (ChannelFieldMask)payload.GetProperty("mask").GetByte();
        var stateEl = payload.GetProperty("state");
        var state = DeserializeChannel(stateEl);
        return await _session.SetChannelAsync(ch, mask, state, ct).ConfigureAwait(false);
    }

    private async Task<DeviceState> HandleSetOutputAllAsync(JsonElement payload, CancellationToken ct)
    {
        bool ch1 = payload.GetProperty("ch1Enabled").GetBoolean();
        bool ch2 = payload.GetProperty("ch2Enabled").GetBoolean();
        return await _session.SetOutputAllAsync(ch1, ch2, ct).ConfigureAwait(false);
    }

    private async Task<DeviceState> HandleSetActiveUiAsync(JsonElement payload, CancellationToken ct)
    {
        var activeCh = (ChannelId)payload.GetProperty("activeChannel").GetByte();
        var activeParam = (ActiveParam)payload.GetProperty("activeParam").GetByte();
        byte stepIdx = payload.GetProperty("freqStepIdx").GetByte();
        return await _session.SetActiveUiAsync(activeCh, activeParam, stepIdx, ActiveUiFieldMask.All, ct)
            .ConfigureAwait(false);
    }

    private async Task<DeviceState> HandleApplySnapshotAsync(JsonElement payload, CancellationToken ct)
    {
        var ch1 = DeserializeChannel(payload.GetProperty("ch1"));
        var ch2 = DeserializeChannel(payload.GetProperty("ch2"));
        return await _session.ApplySnapshotAsync(ch1, ch2, ct).ConfigureAwait(false);
    }

    private object HandleStartSweep(JsonElement payload)
    {
        var config = new SweepConfig(
            Channel: (ChannelId)payload.GetProperty("channel").GetByte(),
            StartFreqHz: payload.GetProperty("startFreqHz").GetUInt32(),
            EndFreqHz: payload.GetProperty("endFreqHz").GetUInt32(),
            Steps: payload.GetProperty("steps").GetInt32(),
            DwellMs: payload.GetProperty("dwellMs").GetInt32(),
            Logarithmic: payload.GetProperty("logarithmic").GetBoolean(),
            PingPong: payload.GetProperty("pingPong").GetBoolean(),
            Loop: payload.GetProperty("loop").GetBoolean());

        _sweepTask = Task.Run(() => _sweep.RunAsync(config, CancellationToken.None));
        return new { started = true };
    }

    private object HandleStopSweep()
    {
        _sweep.Stop();
        return new { stopped = true };
    }

    private async Task<IReadOnlyList<SignalPreset>> HandleSavePresetAsync(JsonElement payload, CancellationToken ct)
    {
        string id = payload.TryGetProperty("id", out var idEl) && !string.IsNullOrWhiteSpace(idEl.GetString())
            ? idEl.GetString()!
            : "preset-" + Guid.NewGuid().ToString("N")[..8];
        string name = payload.GetProperty("name").GetString() ?? "Custom Preset";
        string desc = payload.TryGetProperty("description", out var descEl) ? descEl.GetString() ?? string.Empty : string.Empty;
        var ch1 = DeserializeChannel(payload.GetProperty("ch1"));
        var ch2 = DeserializeChannel(payload.GetProperty("ch2"));

        return await _presets.SaveAsync(new SignalPreset(id, name, desc, ch1, ch2, DateTimeOffset.UtcNow), ct)
            .ConfigureAwait(false);
    }

    private async Task<IReadOnlyList<SignalPreset>> HandleDeletePresetAsync(JsonElement payload, CancellationToken ct)
    {
        string id = payload.GetProperty("id").GetString() ?? throw new ArgumentException("id is required.");
        return await _presets.DeleteAsync(id, ct).ConfigureAwait(false);
    }

    private async Task<object> HandleSimulateKnobAsync(JsonElement payload)
    {
        if (_activeVirtual is null)
        {
            throw new InvalidOperationException("Hardware simulation is only available in Virtual SIM mode.");
        }

        int delta = payload.TryGetProperty("deltaSteps", out var dEl) ? dEl.GetInt32() : 1;
        uint[] steps = [1, 10, 100, 1_000, 10_000, 100_000, 1_000_000];

        await _activeVirtual.SimulateHardwareUpdateAsync(state =>
        {
            uint step = steps[Math.Clamp(state.FreqStepIdx, 0, steps.Length - 1)];
            ChannelState target = state.ActiveChannel == ChannelId.Ch1 ? state.Ch1 : state.Ch2;
            long nextFreq = Math.Clamp((long)target.FreqHz + delta * (long)step, ProtocolConstants.FreqMinHz, ProtocolConstants.FreqMaxHz);
            ChannelState updated = target with { FreqHz = (uint)nextFreq };
            return state.ActiveChannel == ChannelId.Ch1
                ? state with { Ch1 = updated }
                : state with { Ch2 = updated };
        }).ConfigureAwait(false);

        return new { simulated = true };
    }

    private static ChannelState DeserializeChannel(JsonElement el) => new(
        FreqHz: el.GetProperty("freqHz").GetUInt32(),
        PhaseDeg: el.GetProperty("phaseDeg").GetUInt16(),
        Wave: (WaveformType)el.GetProperty("wave").GetByte(),
        GainPct: el.GetProperty("gainPct").GetByte(),
        Enabled: el.GetProperty("enabled").GetBoolean());

    private object BuildStats() => new
    {
        txFrames = _session.TxFrameCount,
        rxFrames = _session.RxFrameCount,
        crcErrors = _session.CrcErrorCount,
        droppedBytes = _session.DroppedBytes,
    };

    private void OnSessionStateChanged(object? sender, DeviceState state) =>
        Emit("stateChanged", new { state, stats = BuildStats() });

    private void OnSessionConnectionChanged(object? sender, bool isConnected)
    {
        if (!isConnected)
        {
            _activeVirtual = null;
        }
        Emit("connectionChanged", new
        {
            isConnected,
            activeDeviceId = _session.ActiveDeviceId,
            isVirtual = _activeVirtual is not null,
            deviceInfo = _session.DeviceInfo,
            lastRttMs = _session.LastRttMs,
            stats = BuildStats(),
        });
    }

    private void OnSessionPacketLogged(object? sender, PacketLogEntry entry) =>
        Emit("packetLogged", new
        {
            timestamp = entry.Timestamp,
            direction = entry.Direction,
            command = entry.Command.ToString(),
            sequence = entry.Sequence,
            status = entry.Status.ToString(),
            payloadLength = entry.PayloadLength,
            hexFrame = entry.HexFrame,
            summary = entry.Summary,
        });

    private void OnSessionErrorReceived(object? sender, DeviceErrorEvent err) =>
        Emit("deviceError", err);

    private void OnSweepProgressChanged(object? sender, SweepProgress progress) =>
        Emit("sweepProgress", progress);

    private void Emit(string evtName, object payload)
    {
        string json = JsonSerializer.Serialize(new { @event = evtName, payload }, JsonOptions);
        _emitEvent(json);
    }

    public void Dispose()
    {
        _session.StateChanged -= OnSessionStateChanged;
        _session.ConnectionChanged -= OnSessionConnectionChanged;
        _session.PacketLogged -= OnSessionPacketLogged;
        _session.DeviceErrorReceived -= OnSessionErrorReceived;
        _sweep.ProgressChanged -= OnSweepProgressChanged;
        _sweep.Stop();
        _ = _sweepTask;
    }
}
