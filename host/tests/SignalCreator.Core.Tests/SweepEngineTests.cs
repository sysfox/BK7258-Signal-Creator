using SignalCreator.Core;
using SignalCreator.Protocol;

namespace SignalCreator.Core.Tests;

public sealed class SweepEngineTests
{
    [Fact]
    public void ComputeFrequencies_LinearAndLogarithmic_ProducesExactEndpoints()
    {
        var linear = SweepEngine.ComputeFrequencies(new SweepConfig(
            Channel: ChannelId.Ch1,
            StartFreqHz: 100,
            EndFreqHz: 500,
            Steps: 5,
            DwellMs: 20,
            Logarithmic: false,
            PingPong: false));

        Assert.Equal([100u, 200u, 300u, 400u, 500u], linear);

        var log = SweepEngine.ComputeFrequencies(new SweepConfig(
            Channel: ChannelId.Ch1,
            StartFreqHz: 100,
            EndFreqHz: 10_000,
            Steps: 3,
            DwellMs: 20,
            Logarithmic: true,
            PingPong: false));

        Assert.Equal([100u, 1_000u, 10_000u], log);
    }

    [Fact]
    public async Task RunOnceAsync_AppliesEveryStepToTargetChannel()
    {
        await using var transport = new VirtualBk7258Transport();
        await using var session = new DeviceSessionService();
        await session.ConnectAsync(transport);

        var engine = new SweepEngine(session);
        var observed = new List<uint>();
        engine.ProgressChanged += (_, p) =>
        {
            if (p.IsRunning)
            {
                observed.Add(p.CurrentFreqHz);
            }
        };

        await engine.RunAsync(
            new SweepConfig(ChannelId.Ch2, 1_000, 4_000, Steps: 4, DwellMs: 10, Logarithmic: false, PingPong: false, Loop: false),
            CancellationToken.None);

        Assert.Equal([1_000u, 2_000u, 3_000u, 4_000u], observed);
        Assert.Equal(4_000u, session.CurrentState!.Ch2.FreqHz);
        Assert.False(engine.IsRunning);
    }
}
