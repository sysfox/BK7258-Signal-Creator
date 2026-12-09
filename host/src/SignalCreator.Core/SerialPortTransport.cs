using System.IO.Ports;
using Microsoft.Win32;

namespace SignalCreator.Core;

public sealed class SerialPortTransport : ISerialTransport
{
    private readonly SerialPort _port;
    private readonly SemaphoreSlim _writeLock = new(1, 1);
    private CancellationTokenSource? _readCts;
    private Task? _readTask;
    private int _disposed;

    public SerialPortTransport(string portName, int baudRate = 115200)
    {
        PortName = portName ?? throw new ArgumentNullException(nameof(portName));
        _port = new SerialPort(portName, baudRate, Parity.None, 8, StopBits.One)
        {
            DtrEnable = true,
            RtsEnable = true,
            ReadTimeout = 500,
            WriteTimeout = 500,
            Handshake = Handshake.None,
        };
    }

    public bool IsOpen => _port.IsOpen;
    public string PortName { get; }

    public event EventHandler<ReadOnlyMemory<byte>>? BytesReceived;
    public event EventHandler<string>? Disconnected;

    public Task OpenAsync(CancellationToken ct = default)
    {
        ct.ThrowIfCancellationRequested();
        if (_port.IsOpen)
        {
            return Task.CompletedTask;
        }

        _port.Open();
        _port.DiscardInBuffer();
        _port.DiscardOutBuffer();

        _readCts = new CancellationTokenSource();
        _readTask = Task.Run(() => ReadLoopAsync(_readCts.Token), CancellationToken.None);
        return Task.CompletedTask;
    }

    public async Task WriteAsync(ReadOnlyMemory<byte> data, CancellationToken ct = default)
    {
        if (!_port.IsOpen)
        {
            throw new InvalidOperationException($"Serial port '{PortName}' is not open.");
        }

        await _writeLock.WaitAsync(ct).ConfigureAwait(false);
        try
        {
            await _port.BaseStream.WriteAsync(data, ct).ConfigureAwait(false);
            await _port.BaseStream.FlushAsync(ct).ConfigureAwait(false);
        }
        finally
        {
            _writeLock.Release();
        }
    }

    private async Task ReadLoopAsync(CancellationToken ct)
    {
        byte[] buffer = new byte[1024];
        try
        {
            while (!ct.IsCancellationRequested && _port.IsOpen)
            {
                int count = await _port.BaseStream.ReadAsync(buffer, ct).ConfigureAwait(false);
                if (count > 0)
                {
                    byte[] copy = new byte[count];
                    Buffer.BlockCopy(buffer, 0, copy, 0, count);
                    BytesReceived?.Invoke(this, copy);
                }
            }
        }
        catch (OperationCanceledException) when (ct.IsCancellationRequested)
        {
            // Expected on close
        }
        catch (Exception ex)
        {
            Disconnected?.Invoke(this, ex.Message);
        }
    }

    public async Task CloseAsync()
    {
        if (_readCts is not null)
        {
            await _readCts.CancelAsync().ConfigureAwait(false);
            _readCts.Dispose();
            _readCts = null;
        }

        if (_port.IsOpen)
        {
            try
            {
                _port.Close();
            }
            catch
            {
                // Ignore close failures on unplugged USB CDC devices
            }
        }

        if (_readTask is not null)
        {
            try
            {
                await _readTask.ConfigureAwait(false);
            }
            catch
            {
                // Already handled in loop
            }
            _readTask = null;
        }
    }

    public async ValueTask DisposeAsync()
    {
        if (Interlocked.Exchange(ref _disposed, 1) != 0)
        {
            return;
        }

        await CloseAsync().ConfigureAwait(false);
        _port.Dispose();
        _writeLock.Dispose();
    }
}

public sealed class WindowsSerialPortEnumerator : IPortEnumerator
{
    public const string VirtualPortId = "VIRTUAL://BK7258-SIM";

    public IReadOnlyList<PortDescriptor> GetAvailablePorts()
    {
        var results = new List<PortDescriptor>
        {
            new(
                PortName: VirtualPortId,
                DisplayName: "BK7258 Virtual Signal Generator (Demo / Loopback)",
                IsVirtual: true,
                IsLikelyBk7258: true)
        };

        var friendlyMap = ReadWindowsPortHints();
        string[] names = SerialPort.GetPortNames()
            .Distinct(StringComparer.OrdinalIgnoreCase)
            .OrderBy(n => n, StringComparer.OrdinalIgnoreCase)
            .ToArray();

        foreach (string name in names)
        {
            friendlyMap.TryGetValue(name, out string? hint);
            bool likely = hint is not null &&
                (hint.Contains("USB", StringComparison.OrdinalIgnoreCase) ||
                 hint.Contains("CDC", StringComparison.OrdinalIgnoreCase) ||
                 hint.Contains("BK7258", StringComparison.OrdinalIgnoreCase) ||
                 hint.Contains("Beken", StringComparison.OrdinalIgnoreCase));

            string display = string.IsNullOrWhiteSpace(hint) ? name : $"{name} · {hint}";
            results.Add(new PortDescriptor(name, display, IsVirtual: false, IsLikelyBk7258: likely));
        }

        return results;
    }

    private static Dictionary<string, string> ReadWindowsPortHints()
    {
        var map = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        if (!OperatingSystem.IsWindows())
        {
            return map;
        }

        try
        {
            using var key = Registry.LocalMachine.OpenSubKey(@"HARDWARE\DEVICEMAP\SERIALCOMM");
            if (key is null)
            {
                return map;
            }

            foreach (string valueName in key.GetValueNames())
            {
                if (key.GetValue(valueName) is string comName && !string.IsNullOrWhiteSpace(comName))
                {
                    string hint = valueName.Contains("USBSER", StringComparison.OrdinalIgnoreCase)
                        ? "USB CDC Serial"
                        : valueName.Split('\\').LastOrDefault() ?? "Serial Port";
                    map[comName] = hint;
                }
            }
        }
        catch
        {
            // Non-fatal: fallback to plain COM names
        }

        return map;
    }
}
