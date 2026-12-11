using System.Collections.Concurrent;
using System.Globalization;
using System.Runtime.InteropServices.WindowsRuntime;
using Windows.Devices.Bluetooth;
using Windows.Devices.Bluetooth.Advertisement;
using Windows.Devices.Bluetooth.GenericAttributeProfile;
using Windows.Devices.Enumeration;

namespace SignalCreator.Core;

public static class BkSigpGattProfile
{
    public const string DefaultDeviceName = "BK7258-SIGGEN";
    public static readonly Guid ServiceUuid = Guid.Parse("b7250001-5147-4352-8000-00805f9b34fb");
    public static readonly Guid RxCharacteristicUuid = Guid.Parse("b7250002-5147-4352-8000-00805f9b34fb");
    public static readonly Guid TxCharacteristicUuid = Guid.Parse("b7250003-5147-4352-8000-00805f9b34fb");
}

public sealed class WindowsBleTransport : IDeviceTransport
{
    private readonly ulong _bluetoothAddress;
    private readonly SemaphoreSlim _writeLock = new(1, 1);

    private BluetoothLEDevice? _device;
    private GattSession? _session;
    private GattDeviceService? _service;
    private GattCharacteristic? _rxChar;
    private GattCharacteristic? _txChar;
    private int _maxWriteChunk = 20;
    private int _disposed;
    private int _disconnectRaised;

    public WindowsBleTransport(string deviceId)
    {
        DeviceId = deviceId ?? throw new ArgumentNullException(nameof(deviceId));
        _bluetoothAddress = ParseBluetoothAddress(deviceId);
    }

    public bool IsOpen { get; private set; }
    public string DeviceId { get; }

    public event EventHandler<ReadOnlyMemory<byte>>? BytesReceived;
    public event EventHandler<string>? Disconnected;

    public async Task OpenAsync(CancellationToken ct = default)
    {
        ct.ThrowIfCancellationRequested();
        if (IsOpen)
        {
            return;
        }

        _disconnectRaised = 0;

        try
        {
            _device = await BluetoothLEDevice.FromBluetoothAddressAsync(_bluetoothAddress)
                .AsTask(ct).ConfigureAwait(false)
                ?? throw new InvalidOperationException($"BLE device '{DeviceId}' could not be opened.");

            _device.ConnectionStatusChanged += OnConnectionStatusChanged;

            _session = await GattSession.FromDeviceIdAsync(_device.BluetoothDeviceId)
                .AsTask(ct).ConfigureAwait(false);
            if (_session is not null)
            {
                _session.MaxPduSizeChanged += OnMaxPduSizeChanged;
                UpdateMtuChunkSize(_session.MaxPduSize);
            }

            GattDeviceServicesResult svcResult = await _device
                .GetGattServicesForUuidAsync(BkSigpGattProfile.ServiceUuid, BluetoothCacheMode.Uncached)
                .AsTask(ct).ConfigureAwait(false);

            if (svcResult.Status != GattCommunicationStatus.Success || svcResult.Services.Count == 0)
            {
                throw new InvalidOperationException(
                    $"BK-SIGP GATT service not found on '{DeviceId}' (status: {svcResult.Status}).");
            }

            _service = svcResult.Services[0];

            GattCharacteristicsResult charResult = await _service
                .GetCharacteristicsAsync(BluetoothCacheMode.Uncached)
                .AsTask(ct).ConfigureAwait(false);

            if (charResult.Status != GattCommunicationStatus.Success)
            {
                throw new InvalidOperationException(
                    $"Failed to enumerate GATT characteristics (status: {charResult.Status}).");
            }

            foreach (GattCharacteristic ch in charResult.Characteristics)
            {
                if (ch.Uuid == BkSigpGattProfile.RxCharacteristicUuid)
                {
                    _rxChar = ch;
                }
                else if (ch.Uuid == BkSigpGattProfile.TxCharacteristicUuid)
                {
                    _txChar = ch;
                }
            }

            if (_rxChar is null || _txChar is null)
            {
                throw new InvalidOperationException("BK-SIGP RX/TX characteristics are missing on the BLE device.");
            }

            _txChar.ValueChanged += OnTxValueChanged;
            GattCommunicationStatus cccdStatus = await _txChar
                .WriteClientCharacteristicConfigurationDescriptorAsync(
                    GattClientCharacteristicConfigurationDescriptorValue.Notify)
                .AsTask(ct).ConfigureAwait(false);

            if (cccdStatus != GattCommunicationStatus.Success)
            {
                throw new InvalidOperationException(
                    $"Failed to enable BLE TX notifications (status: {cccdStatus}).");
            }

            if (_session is not null)
            {
                UpdateMtuChunkSize(_session.MaxPduSize);
            }

            IsOpen = true;
        }
        catch
        {
            await CloseAsync().ConfigureAwait(false);
            throw;
        }
    }

    public async Task WriteAsync(ReadOnlyMemory<byte> data, CancellationToken ct = default)
    {
        if (!IsOpen || _rxChar is null)
        {
            throw new InvalidOperationException($"BLE device '{DeviceId}' is not connected.");
        }

        if (data.IsEmpty)
        {
            return;
        }

        GattWriteOption option = _rxChar.CharacteristicProperties.HasFlag(GattCharacteristicProperties.WriteWithoutResponse)
            ? GattWriteOption.WriteWithoutResponse
            : GattWriteOption.WriteWithResponse;

        await _writeLock.WaitAsync(ct).ConfigureAwait(false);
        try
        {
            int chunkMax = Volatile.Read(ref _maxWriteChunk);
            int offset = 0;
            while (offset < data.Length)
            {
                ct.ThrowIfCancellationRequested();
                if (!IsOpen || _rxChar is null)
                {
                    throw new InvalidOperationException($"BLE device '{DeviceId}' disconnected during write.");
                }

                int chunkLen = Math.Min(chunkMax, data.Length - offset);
                byte[] slice = data.Slice(offset, chunkLen).ToArray();

                GattCommunicationStatus status = await _rxChar
                    .WriteValueAsync(slice.AsBuffer(), option)
                    .AsTask(ct).ConfigureAwait(false);

                if (status != GattCommunicationStatus.Success)
                {
                    throw new IOException($"BLE GATT write failed with status {status}.");
                }

                offset += chunkLen;
            }
        }
        finally
        {
            _writeLock.Release();
        }
    }

    private void OnTxValueChanged(GattCharacteristic sender, GattValueChangedEventArgs args)
    {
        if (args.CharacteristicValue is null || args.CharacteristicValue.Length == 0)
        {
            return;
        }

        byte[] bytes = args.CharacteristicValue.ToArray();
        BytesReceived?.Invoke(this, bytes);
    }

    private void OnMaxPduSizeChanged(GattSession sender, object args)
    {
        UpdateMtuChunkSize(sender.MaxPduSize);
    }

    private void OnConnectionStatusChanged(BluetoothLEDevice sender, object args)
    {
        if (sender.ConnectionStatus == BluetoothConnectionStatus.Disconnected && IsOpen)
        {
            IsOpen = false;
            if (Interlocked.Exchange(ref _disconnectRaised, 1) == 0)
            {
                Disconnected?.Invoke(this, "BLE connection lost.");
            }
        }
    }

    private void UpdateMtuChunkSize(ushort maxPduSize)
    {
        int chunk = Math.Clamp(maxPduSize - 3, 20, 512);
        Volatile.Write(ref _maxWriteChunk, chunk);
    }

    public async Task CloseAsync()
    {
        IsOpen = false;

        if (_txChar is not null)
        {
            _txChar.ValueChanged -= OnTxValueChanged;
            try
            {
                await _txChar.WriteClientCharacteristicConfigurationDescriptorAsync(
                    GattClientCharacteristicConfigurationDescriptorValue.None)
                    .AsTask().ConfigureAwait(false);
            }
            catch
            {
                // Best-effort cleanup if device already disconnected
            }
            _txChar = null;
        }

        _rxChar = null;

        if (_service is not null)
        {
            _service.Dispose();
            _service = null;
        }

        if (_session is not null)
        {
            _session.MaxPduSizeChanged -= OnMaxPduSizeChanged;
            _session.Dispose();
            _session = null;
        }

        if (_device is not null)
        {
            _device.ConnectionStatusChanged -= OnConnectionStatusChanged;
            _device.Dispose();
            _device = null;
        }
    }

    public async ValueTask DisposeAsync()
    {
        if (Interlocked.Exchange(ref _disposed, 1) != 0)
        {
            return;
        }

        await CloseAsync().ConfigureAwait(false);
        _writeLock.Dispose();
    }

    public static string FormatDeviceId(ulong bluetoothAddress) =>
        $"BLE://{bluetoothAddress:X12}";

    public static string FormatMacAddress(ulong bluetoothAddress)
    {
        string hex = bluetoothAddress.ToString("X12", CultureInfo.InvariantCulture);
        return $"{hex[0..2]}:{hex[2..4]}:{hex[4..6]}:{hex[6..8]}:{hex[8..10]}:{hex[10..12]}";
    }

    public static ulong ParseBluetoothAddress(string deviceId)
    {
        const string prefix = "BLE://";
        if (!deviceId.StartsWith(prefix, StringComparison.OrdinalIgnoreCase))
        {
            throw new ArgumentException($"Invalid BLE device id '{deviceId}'.", nameof(deviceId));
        }

        string raw = deviceId[prefix.Length..].Replace(":", string.Empty, StringComparison.Ordinal);
        if (!ulong.TryParse(raw, NumberStyles.HexNumber, CultureInfo.InvariantCulture, out ulong addr))
        {
            throw new ArgumentException($"Invalid BLE address in '{deviceId}'.", nameof(deviceId));
        }

        return addr;
    }
}

public sealed class WindowsBleDeviceEnumerator : IBluetoothDeviceEnumerator
{
    public const string VirtualDeviceId = "VIRTUAL://BK7258-SIM";

    private readonly TimeSpan _scanDuration;

    public WindowsBleDeviceEnumerator(TimeSpan? scanDuration = null)
    {
        _scanDuration = scanDuration ?? TimeSpan.FromMilliseconds(1800);
    }

    public async Task<IReadOnlyList<BluetoothDeviceDescriptor>> ScanDevicesAsync(CancellationToken ct = default)
    {
        var results = new List<BluetoothDeviceDescriptor>
        {
            new(
                DeviceId: VirtualDeviceId,
                DisplayName: "BK7258 Virtual Signal Generator (Demo / Loopback)",
                IsVirtual: true,
                IsLikelyBk7258: true)
        };

        if (!OperatingSystem.IsWindows())
        {
            return results;
        }

        var discovered = new ConcurrentDictionary<ulong, DiscoveredBleDevice>();

        // 1. Query already-paired or cached BLE devices exposing BK-SIGP service or matching name
        await CollectKnownDevicesAsync(discovered, ct).ConfigureAwait(false);

        // 2. Run a short active BLE advertisement scan for nearby devices
        await ScanAdvertisementsAsync(discovered, ct).ConfigureAwait(false);

        foreach (var entry in discovered.Values
            .OrderByDescending(d => d.IsLikelyBk7258)
            .ThenByDescending(d => d.Rssi ?? short.MinValue)
            .ThenBy(d => d.Name, StringComparer.OrdinalIgnoreCase))
        {
            string mac = WindowsBleTransport.FormatMacAddress(entry.Address);
            string label = string.IsNullOrWhiteSpace(entry.Name) ? "BLE Device" : entry.Name;
            string rssiText = entry.Rssi.HasValue ? $" · {entry.Rssi.Value} dBm" : string.Empty;
            string display = $"{label} ({mac}{rssiText})";

            results.Add(new BluetoothDeviceDescriptor(
                DeviceId: WindowsBleTransport.FormatDeviceId(entry.Address),
                DisplayName: display,
                IsVirtual: false,
                IsLikelyBk7258: entry.IsLikelyBk7258,
                Address: mac,
                Rssi: entry.Rssi));
        }

        return results;
    }

    private static async Task CollectKnownDevicesAsync(
        ConcurrentDictionary<ulong, DiscoveredBleDevice> discovered,
        CancellationToken ct)
    {
        try
        {
            string selector = GattDeviceService.GetDeviceSelectorFromUuid(BkSigpGattProfile.ServiceUuid);
            DeviceInformationCollection matches = await DeviceInformation.FindAllAsync(selector)
                .AsTask(ct).ConfigureAwait(false);

            foreach (DeviceInformation info in matches)
            {
                using BluetoothLEDevice? ble = await BluetoothLEDevice.FromIdAsync(info.Id)
                    .AsTask(ct).ConfigureAwait(false);
                if (ble is null)
                {
                    continue;
                }

                string name = !string.IsNullOrWhiteSpace(ble.Name) ? ble.Name : info.Name;
                discovered.AddOrUpdate(
                    ble.BluetoothAddress,
                    addr => new DiscoveredBleDevice(addr, name, IsLikelyBk7258: true, Rssi: null),
                    (_, existing) => existing with
                    {
                        Name = string.IsNullOrWhiteSpace(existing.Name) ? name : existing.Name,
                        IsLikelyBk7258 = true,
                    });
            }
        }
        catch
        {
            // Non-fatal: Bluetooth radio may be off or unavailable in test environment
        }
    }

    private async Task ScanAdvertisementsAsync(
        ConcurrentDictionary<ulong, DiscoveredBleDevice> discovered,
        CancellationToken ct)
    {
        BluetoothLEAdvertisementWatcher? watcher = null;
        try
        {
            watcher = new BluetoothLEAdvertisementWatcher
            {
                ScanningMode = BluetoothLEScanningMode.Active,
            };

            watcher.Received += (_, args) =>
            {
                string localName = args.Advertisement?.LocalName ?? string.Empty;
                bool hasSvcUuid = args.Advertisement?.ServiceUuids.Contains(BkSigpGattProfile.ServiceUuid) == true;
                bool nameMatches = localName.Contains("BK7258", StringComparison.OrdinalIgnoreCase) ||
                                   localName.Contains("SIGGEN", StringComparison.OrdinalIgnoreCase);
                bool isLikely = hasSvcUuid || nameMatches;

                if (!isLikely && string.IsNullOrWhiteSpace(localName))
                {
                    return;
                }

                discovered.AddOrUpdate(
                    args.BluetoothAddress,
                    addr => new DiscoveredBleDevice(addr, localName, isLikely, args.RawSignalStrengthInDBm),
                    (_, existing) => existing with
                    {
                        Name = string.IsNullOrWhiteSpace(localName) ? existing.Name : localName,
                        IsLikelyBk7258 = existing.IsLikelyBk7258 || isLikely,
                        Rssi = args.RawSignalStrengthInDBm,
                    });
            };

            watcher.Start();
            await Task.Delay(_scanDuration, ct).ConfigureAwait(false);
        }
        catch (OperationCanceledException) when (ct.IsCancellationRequested)
        {
            throw;
        }
        catch
        {
            // Non-fatal if Bluetooth adapter is disabled or missing
        }
        finally
        {
            if (watcher is not null)
            {
                try
                {
                    watcher.Stop();
                }
                catch
                {
                    // Ignore stop errors
                }
            }
        }
    }

    private sealed record DiscoveredBleDevice(
        ulong Address,
        string Name,
        bool IsLikelyBk7258,
        short? Rssi);
}
