using System.IO;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Interop;
using Microsoft.Web.WebView2.Core;
using SignalCreator.Core;

namespace SignalCreator.App;

public partial class MainWindow : Window
{
    private const int DwmwaUseImmersiveDarkMode = 20;
    private const string VirtualHostName = "app.local";

    private readonly DeviceSessionService _session = new();
    private readonly SweepEngine _sweep;
    private readonly PresetStore _presets = new();
    private readonly WindowsBleDeviceEnumerator _bleDevices = new();
    private readonly HostBridgeDispatcher _bridge;

    public MainWindow()
    {
        InitializeComponent();
        _sweep = new SweepEngine(_session);
        _bridge = new HostBridgeDispatcher(_session, _sweep, _presets, _bleDevices, PushEventToFrontend);

        SourceInitialized += (_, _) => EnableDarkTitleBar();
        Loaded += OnLoaded;
        Closing += OnClosing;
    }

    private async void OnLoaded(object sender, RoutedEventArgs e)
    {
        try
        {
            string userDataDir = Path.Combine(
                Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
                "BK7258SignalCreator",
                "WebView2");
            Directory.CreateDirectory(userDataDir);

            var env = await CoreWebView2Environment.CreateAsync(userDataFolder: userDataDir);
            await HostWebView.EnsureCoreWebView2Async(env);

            var core = HostWebView.CoreWebView2;
            core.Settings.AreDefaultContextMenusEnabled = true;
            core.Settings.IsZoomControlEnabled = false;
            core.Settings.IsStatusBarEnabled = false;

            string wwwroot = Path.Combine(AppContext.BaseDirectory, "wwwroot");
            core.SetVirtualHostNameToFolderMapping(
                VirtualHostName,
                wwwroot,
                CoreWebView2HostResourceAccessKind.Allow);

            core.WebMessageReceived += OnWebMessageReceived;
            HostWebView.Source = new Uri($"https://{VirtualHostName}/index.html");
        }
        catch (Exception ex)
        {
            MessageBox.Show(
                this,
                $"WebView2 initialization failed:\n{ex.Message}",
                "BK7258 Signal Creator",
                MessageBoxButton.OK,
                MessageBoxImage.Error);
        }
    }

    private async void OnWebMessageReceived(object? sender, CoreWebView2WebMessageReceivedEventArgs e)
    {
        string rawJson = e.WebMessageAsJson;
        string responseJson = await _bridge.HandleMessageAsync(rawJson);

        if (!Dispatcher.HasShutdownStarted)
        {
            Dispatcher.Invoke(() =>
            {
                HostWebView.CoreWebView2?.PostWebMessageAsJson(responseJson);
            });
        }
    }

    private void PushEventToFrontend(string eventJson)
    {
        if (Dispatcher.HasShutdownStarted)
        {
            return;
        }

        Dispatcher.BeginInvoke(() =>
        {
            HostWebView.CoreWebView2?.PostWebMessageAsJson(eventJson);
        });
    }

    private async void OnClosing(object? sender, System.ComponentModel.CancelEventArgs e)
    {
        _bridge.Dispose();
        await _session.DisposeAsync();
    }

    private void EnableDarkTitleBar()
    {
        if (!OperatingSystem.IsWindowsVersionAtLeast(10, 0, 17763))
        {
            return;
        }

        var hwnd = new WindowInteropHelper(this).Handle;
        if (hwnd == IntPtr.Zero)
        {
            return;
        }

        int useDark = 1;
        _ = DwmSetWindowAttribute(hwnd, DwmwaUseImmersiveDarkMode, ref useDark, sizeof(int));
    }

    [DllImport("dwmapi.dll")]
    private static extern int DwmSetWindowAttribute(IntPtr hwnd, int attr, ref int attrValue, int attrSize);
}
