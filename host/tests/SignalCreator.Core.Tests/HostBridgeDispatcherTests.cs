using System.Text.Json;
using SignalCreator.Core;

namespace SignalCreator.Core.Tests;

public sealed class HostBridgeDispatcherTests
{
    [Fact]
    public async Task DispatchAsync_InitAndConnectVirtualAndSetChannel_UpdatesStateAndEmitsEvents()
    {
        var tempPresets = Path.Combine(Path.GetTempPath(), "bk-bridge-" + Guid.NewGuid().ToString("N") + ".json");
        try
        {
            await using var session = new DeviceSessionService();
            var sweep = new SweepEngine(session);
            var presets = new PresetStore(tempPresets);
            var emitted = new List<string>();
            var dispatcher = new HostBridgeDispatcher(
                session,
                sweep,
                presets,
                new StubPortEnumerator(),
                json => emitted.Add(json));

            string initRsp = await dispatcher.HandleMessageAsync("""{"id":"1","type":"init"}""");
            using (var doc = JsonDocument.Parse(initRsp))
            {
                Assert.True(doc.RootElement.GetProperty("ok").GetBoolean());
                Assert.Equal(2, doc.RootElement.GetProperty("data").GetProperty("ports").GetArrayLength());
            }

            string connPayload = JsonSerializer.Serialize(new { id = "2", type = "connect", payload = new { portName = WindowsSerialPortEnumerator.VirtualPortId } });
            string connRsp = await dispatcher.HandleMessageAsync(connPayload);
            using (var doc = JsonDocument.Parse(connRsp))
            {
                Assert.True(doc.RootElement.GetProperty("ok").GetBoolean());
                Assert.True(doc.RootElement.GetProperty("data").GetProperty("isConnected").GetBoolean());
                Assert.Equal("BK7258-SIGGEN", doc.RootElement.GetProperty("data").GetProperty("deviceInfo").GetProperty("model").GetString());
            }

            string setRsp = await dispatcher.HandleMessageAsync(
                """{"id":"3","type":"setChannel","payload":{"channel":0,"mask":2,"state":{"freqHz":250000,"phaseDeg":0,"wave":0,"gainPct":60,"enabled":true}}}""");
            using (var doc = JsonDocument.Parse(setRsp))
            {
                Assert.True(doc.RootElement.GetProperty("ok").GetBoolean());
                var ch1 = doc.RootElement.GetProperty("data").GetProperty("ch1");
                Assert.Equal(250_000u, ch1.GetProperty("freqHz").GetUInt32());
                Assert.Equal(0, ch1.GetProperty("wave").GetInt32());
                Assert.Equal(0, doc.RootElement.GetProperty("data").GetProperty("activeChannel").GetInt32());
            }

            Assert.Contains(emitted, m => m.Contains("\"event\":\"stateChanged\""));
            Assert.Contains(emitted, m => m.Contains("\"event\":\"packetLogged\"") && m.Contains("\"command\":\"SetChannel\""));
        }
        finally
        {
            if (File.Exists(tempPresets))
            {
                File.Delete(tempPresets);
            }
        }
    }

    private sealed class StubPortEnumerator : IPortEnumerator
    {
        public IReadOnlyList<PortDescriptor> GetAvailablePorts() =>
        [
            new(WindowsSerialPortEnumerator.VirtualPortId, "Virtual SIM", true, true),
            new("COM5", "COM5 · USB CDC Serial", false, true),
        ];
    }
}
