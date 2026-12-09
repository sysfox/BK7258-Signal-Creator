namespace SignalCreator.Core;

public interface ISerialTransport : IAsyncDisposable
{
    bool IsOpen { get; }
    string PortName { get; }

    event EventHandler<ReadOnlyMemory<byte>>? BytesReceived;
    event EventHandler<string>? Disconnected;

    Task OpenAsync(CancellationToken ct = default);
    Task WriteAsync(ReadOnlyMemory<byte> data, CancellationToken ct = default);
    Task CloseAsync();
}

public sealed record PortDescriptor(
    string PortName,
    string DisplayName,
    bool IsVirtual,
    bool IsLikelyBk7258);

public interface IPortEnumerator
{
    IReadOnlyList<PortDescriptor> GetAvailablePorts();
}
