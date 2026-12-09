using System.Text.Json;
using System.Text.Json.Serialization;
using SignalCreator.Protocol;

namespace SignalCreator.Core;

public sealed record SignalPreset(
    string Id,
    string Name,
    string Description,
    ChannelState Ch1,
    ChannelState Ch2,
    DateTimeOffset CreatedAtUtc);

public sealed class PresetStore
{
    private static readonly JsonSerializerOptions JsonOptions = new()
    {
        WriteIndented = true,
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
        Converters = { new JsonStringEnumConverter() },
    };

    private readonly string _filePath;
    private readonly SemaphoreSlim _ioLock = new(1, 1);

    public PresetStore(string? filePath = null)
    {
        _filePath = filePath ?? Path.Combine(
            Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData),
            "BK7258SignalCreator",
            "presets.json");
    }

    public async Task<IReadOnlyList<SignalPreset>> LoadAsync(CancellationToken ct = default)
    {
        await _ioLock.WaitAsync(ct).ConfigureAwait(false);
        try
        {
            if (!File.Exists(_filePath))
            {
                var seeded = CreateFactoryPresets();
                await WriteFileAsync(seeded, ct).ConfigureAwait(false);
                return seeded;
            }

            await using var fs = File.OpenRead(_filePath);
            var list = await JsonSerializer.DeserializeAsync<List<SignalPreset>>(fs, JsonOptions, ct).ConfigureAwait(false);
            return list ?? [];
        }
        finally
        {
            _ioLock.Release();
        }
    }

    public async Task<IReadOnlyList<SignalPreset>> SaveAsync(SignalPreset preset, CancellationToken ct = default)
    {
        await _ioLock.WaitAsync(ct).ConfigureAwait(false);
        try
        {
            var list = await ReadOrSeedUnsafeAsync(ct).ConfigureAwait(false);
            int idx = list.FindIndex(p => string.Equals(p.Id, preset.Id, StringComparison.OrdinalIgnoreCase));
            if (idx >= 0)
            {
                list[idx] = preset;
            }
            else
            {
                list.Add(preset);
            }

            await WriteFileAsync(list, ct).ConfigureAwait(false);
            return list;
        }
        finally
        {
            _ioLock.Release();
        }
    }

    public async Task<IReadOnlyList<SignalPreset>> DeleteAsync(string id, CancellationToken ct = default)
    {
        await _ioLock.WaitAsync(ct).ConfigureAwait(false);
        try
        {
            var list = await ReadOrSeedUnsafeAsync(ct).ConfigureAwait(false);
            list.RemoveAll(p => string.Equals(p.Id, id, StringComparison.OrdinalIgnoreCase));
            await WriteFileAsync(list, ct).ConfigureAwait(false);
            return list;
        }
        finally
        {
            _ioLock.Release();
        }
    }

    private async Task<List<SignalPreset>> ReadOrSeedUnsafeAsync(CancellationToken ct)
    {
        if (!File.Exists(_filePath))
        {
            return CreateFactoryPresets();
        }

        await using var fs = File.OpenRead(_filePath);
        return await JsonSerializer.DeserializeAsync<List<SignalPreset>>(fs, JsonOptions, ct).ConfigureAwait(false)
               ?? CreateFactoryPresets();
    }

    private async Task WriteFileAsync(List<SignalPreset> list, CancellationToken ct)
    {
        string? dir = Path.GetDirectoryName(_filePath);
        if (!string.IsNullOrEmpty(dir))
        {
            Directory.CreateDirectory(dir);
        }

        await using var fs = File.Create(_filePath);
        await JsonSerializer.SerializeAsync(fs, list, JsonOptions, ct).ConfigureAwait(false);
    }

    private static List<SignalPreset> CreateFactoryPresets() =>
    [
        new(
            Id: "factory-audio-1khz",
            Name: "1 kHz 音频基准",
            Description: "CH1 1 kHz 正弦 + CH2 10 kHz 三角（出厂默认）",
            Ch1: new ChannelState(1_000, 0, WaveformType.Sine, 60, true),
            Ch2: new ChannelState(10_000, 0, WaveformType.Triangle, 60, true),
            CreatedAtUtc: DateTimeOffset.UtcNow),
        new(
            Id: "factory-quad-100khz",
            Name: "100 kHz 正交 IQ",
            Description: "双路 100 kHz 正弦波 90° 相位差（用于调制/鉴相测试）",
            Ch1: new ChannelState(100_000, 0, WaveformType.Sine, 75, true),
            Ch2: new ChannelState(100_000, 90, WaveformType.Sine, 75, true),
            CreatedAtUtc: DateTimeOffset.UtcNow),
        new(
            Id: "factory-clock-1mhz",
            Name: "1 MHz 方波时钟 + 50 kHz 载波",
            Description: "CH1 数字时钟激励 + CH2 50 kHz 正弦参考",
            Ch1: new ChannelState(1_000_000, 0, WaveformType.Square, 80, true),
            Ch2: new ChannelState(50_000, 0, WaveformType.Sine, 50, true),
            CreatedAtUtc: DateTimeOffset.UtcNow),
    ];
}
