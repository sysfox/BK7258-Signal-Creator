using SignalCreator.Core;
using SignalCreator.Protocol;

namespace SignalCreator.Core.Tests;

public sealed class DeviceSessionServiceTests
{
    [Fact]
    public async Task ConnectAsync_VirtualDevice_HandshakesInfoAndInitialState()
    {
        await using var transport = new VirtualBk7258Transport();
        await using var session = new DeviceSessionService();

        await session.ConnectAsync(transport);

        Assert.True(session.IsConnected);
        Assert.NotNull(session.DeviceInfo);
        Assert.Equal("BK7258-SIGGEN", session.DeviceInfo!.Model);
        Assert.Equal(25_000_000u, session.DeviceInfo.MclkHz);
        Assert.Equal(DeviceState.CreateDefaults(), session.CurrentState);
        Assert.True(session.TxFrameCount >= 3);
        Assert.True(session.RxFrameCount >= 3);
    }

    [Fact]
    public async Task SetChannelAsync_UpdatesOnlyMaskedFieldsAndClampsOutOfRange()
    {
        await using var transport = new VirtualBk7258Transport();
        await using var session = new DeviceSessionService();
        await session.ConnectAsync(transport);

        var updated = await session.SetChannelAsync(
            ChannelId.Ch1,
            ChannelFieldMask.Freq | ChannelFieldMask.Wave,
            new ChannelState(FreqHz: 20_000_000, PhaseDeg: 270, Wave: WaveformType.Square, GainPct: 99, Enabled: false));

        // Masked fields updated & clamped to 12.5 MHz
        Assert.Equal(12_500_000u, updated.Ch1.FreqHz);
        Assert.Equal(WaveformType.Square, updated.Ch1.Wave);
        // Unmasked fields preserved from defaults (gain=60, phase=0, enabled=true)
        Assert.Equal((byte)60, updated.Ch1.GainPct);
        Assert.Equal((ushort)0, updated.Ch1.PhaseDeg);
        Assert.True(updated.Ch1.Enabled);
        // CH2 untouched
        Assert.Equal(DeviceState.CreateDefaults().Ch2, updated.Ch2);
    }

    [Fact]
    public async Task SetOutputAllAsync_AndResetDefaultsAsync_UpdateBothChannels()
    {
        await using var transport = new VirtualBk7258Transport();
        await using var session = new DeviceSessionService();
        await session.ConnectAsync(transport);

        var muted = await session.SetOutputAllAsync(ch1Enabled: false, ch2Enabled: true);
        Assert.False(muted.Ch1.Enabled);
        Assert.True(muted.Ch2.Enabled);

        var reset = await session.ResetDefaultsAsync();
        Assert.Equal(DeviceState.CreateDefaults(), reset);
    }

    [Fact]
    public async Task VirtualDevice_SimulateHardwareInput_RaisesUnsolicitedStateChangedEvent()
    {
        await using var transport = new VirtualBk7258Transport();
        await using var session = new DeviceSessionService();
        await session.ConnectAsync(transport);

        var evtTcs = new TaskCompletionSource<DeviceState>(TaskCreationOptions.RunContinuationsAsynchronously);
        session.StateChanged += (_, state) =>
        {
            if (state.Ch2.FreqHz == 42_000)
            {
                evtTcs.TrySetResult(state);
            }
        };

        await transport.SimulateHardwareUpdateAsync(s => s with
        {
            Ch2 = s.Ch2 with { FreqHz = 42_000 },
            ActiveChannel = ChannelId.Ch2,
        });

        var pushed = await evtTcs.Task.WaitAsync(TimeSpan.FromSeconds(2));
        Assert.Equal(42_000u, pushed.Ch2.FreqHz);
        Assert.Equal(ChannelId.Ch2, session.CurrentState!.ActiveChannel);
    }

    [Fact]
    public async Task SendPing_WhenTransportNeverReplies_ThrowsTimeoutExceptionAfterRetries()
    {
        await using var silent = new SilentTransport();
        await using var session = new DeviceSessionService(requestTimeout: TimeSpan.FromMilliseconds(40), maxRetries: 1);

        await Assert.ThrowsAsync<TimeoutException>(() => session.ConnectAsync(silent));
        Assert.False(session.IsConnected);
    }

    private sealed class SilentTransport : ISerialTransport
    {
        public bool IsOpen { get; private set; }
        public string PortName => "SILENT";
        public int WriteCount { get; private set; }

        public event EventHandler<ReadOnlyMemory<byte>>? BytesReceived { add { } remove { } }
        public event EventHandler<string>? Disconnected { add { } remove { } }

        public Task OpenAsync(CancellationToken ct = default)
        {
            IsOpen = true;
            return Task.CompletedTask;
        }

        public Task WriteAsync(ReadOnlyMemory<byte> data, CancellationToken ct = default)
        {
            WriteCount++;
            return Task.CompletedTask;
        }

        public Task CloseAsync()
        {
            IsOpen = false;
            return Task.CompletedTask;
        }

        public ValueTask DisposeAsync() => ValueTask.CompletedTask;
    }
}
