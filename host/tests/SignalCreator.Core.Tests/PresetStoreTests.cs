using SignalCreator.Core;
using SignalCreator.Protocol;

namespace SignalCreator.Core.Tests;

public sealed class PresetStoreTests : IDisposable
{
    private readonly string _tempDir = Path.Combine(Path.GetTempPath(), "bk7258-presets-" + Guid.NewGuid().ToString("N"));

    [Fact]
    public async Task LoadAsync_WhenFileMissing_SeedsFactoryPresetsAndSavesToDisk()
    {
        var path = Path.Combine(_tempDir, "presets.json");
        var store = new PresetStore(path);

        var presets = await store.LoadAsync();

        Assert.True(presets.Count >= 3);
        Assert.True(File.Exists(path));
    }

    [Fact]
    public async Task SaveAndDeleteAsync_PersistsAcrossStoreInstances()
    {
        var path = Path.Combine(_tempDir, "presets.json");
        var store1 = new PresetStore(path);
        await store1.LoadAsync();

        var custom = new SignalPreset(
            Id: "custom-quad-100k",
            Name: "100 kHz Quadrature",
            Description: "90 degree offset dual sine",
            Ch1: new ChannelState(100_000, 0, WaveformType.Sine, 80, true),
            Ch2: new ChannelState(100_000, 90, WaveformType.Sine, 80, true),
            CreatedAtUtc: DateTimeOffset.UtcNow);

        await store1.SaveAsync(custom);

        var store2 = new PresetStore(path);
        var loaded = await store2.LoadAsync();
        var found = Assert.Single(loaded, p => p.Id == "custom-quad-100k");
        Assert.Equal(custom.Ch2.PhaseDeg, found.Ch2.PhaseDeg);

        await store2.DeleteAsync("custom-quad-100k");

        var store3 = new PresetStore(path);
        var afterDelete = await store3.LoadAsync();
        Assert.DoesNotContain(afterDelete, p => p.Id == "custom-quad-100k");
    }

    public void Dispose()
    {
        if (Directory.Exists(_tempDir))
        {
            Directory.Delete(_tempDir, recursive: true);
        }
    }
}
