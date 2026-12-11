namespace SignalCreator.Core;

public interface IDeviceTransport : IAsyncDisposable
{
    bool IsOpen { get; }
    string DeviceId { get; }

    event EventHandler<ReadOnlyMemory<byte>>? BytesReceived;
    event EventHandler<string>? Disconnected;

    Task OpenAsync(CancellationToken ct = default);
    Task WriteAsync(ReadOnlyMemory<byte> data, CancellationToken ct = default);
    Task CloseAsync();
}

public sealed record BluetoothDeviceDescriptor(
    string DeviceId,
    string DisplayName,
    bool IsVirtual,
    bool IsLikelyBk7258,
    string? Address = null,
    short? Rssi = null);

public interface IBluetoothDeviceEnumerator
{
    Task<IReadOnlyList<BluetoothDeviceDescriptor>> ScanDevicesAsync(CancellationToken ct = default);
}
