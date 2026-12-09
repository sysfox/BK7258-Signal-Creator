using SignalCreator.Protocol;

namespace SignalCreator.Core;

public sealed record SweepConfig(
    ChannelId Channel,
    uint StartFreqHz,
    uint EndFreqHz,
    int Steps,
    int DwellMs,
    bool Logarithmic,
    bool PingPong,
    bool Loop = false);

public sealed record SweepProgress(
    bool IsRunning,
    ChannelId Channel,
    int CurrentStep,
    int TotalSteps,
    uint CurrentFreqHz);

public sealed class SweepEngine(DeviceSessionService session)
{
    private readonly DeviceSessionService _session = session;
    private CancellationTokenSource? _cts;

    public bool IsRunning { get; private set; }
    public event EventHandler<SweepProgress>? ProgressChanged;

    public static uint[] ComputeFrequencies(SweepConfig config)
    {
        int steps = Math.Max(2, config.Steps);
        uint start = Math.Clamp(config.StartFreqHz, ProtocolConstants.FreqMinHz, ProtocolConstants.FreqMaxHz);
        uint end = Math.Clamp(config.EndFreqHz, ProtocolConstants.FreqMinHz, ProtocolConstants.FreqMaxHz);

        uint[] list = new uint[steps];
        for (int i = 0; i < steps; i++)
        {
            double t = (double)i / (steps - 1);
            double value = config.Logarithmic
                ? start * Math.Pow((double)end / start, t)
                : start + (end - (double)start) * t;

            list[i] = (uint)Math.Clamp(Math.Round(value), ProtocolConstants.FreqMinHz, ProtocolConstants.FreqMaxHz);
        }

        return list;
    }

    public async Task RunAsync(SweepConfig config, CancellationToken externalCt = default)
    {
        Stop();
        using var linked = CancellationTokenSource.CreateLinkedTokenSource(externalCt);
        _cts = linked;
        CancellationToken ct = linked.Token;

        uint[] forward = ComputeFrequencies(config);
        uint[] sequence = config.PingPong && forward.Length > 2
            ? [.. forward, .. forward.Skip(1).Take(forward.Length - 2).Reverse()]
            : forward;

        int dwell = Math.Clamp(config.DwellMs, 5, 60_000);
        IsRunning = true;

        try
        {
            do
            {
                for (int i = 0; i < sequence.Length; i++)
                {
                    ct.ThrowIfCancellationRequested();
                    uint freq = sequence[i];
                    await _session.SetChannelAsync(
                        config.Channel,
                        ChannelFieldMask.Freq | ChannelFieldMask.Enabled,
                        new ChannelState(freq, 0, WaveformType.Sine, 0, true),
                        ct).ConfigureAwait(false);

                    ProgressChanged?.Invoke(this, new SweepProgress(true, config.Channel, i + 1, sequence.Length, freq));
                    await Task.Delay(dwell, ct).ConfigureAwait(false);
                }
            } while (config.Loop && !ct.IsCancellationRequested);
        }
        catch (OperationCanceledException)
        {
            // Stopped cleanly
        }
        finally
        {
            IsRunning = false;
            ProgressChanged?.Invoke(this, new SweepProgress(false, config.Channel, 0, sequence.Length, 0));
            if (ReferenceEquals(_cts, linked))
            {
                _cts = null;
            }
        }
    }

    public void Stop()
    {
        _cts?.Cancel();
    }
}
