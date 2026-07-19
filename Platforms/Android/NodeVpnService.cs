using Android.App;
using Android.Content;
using Android.Content.PM;
using Android.Net;
using Android.OS;

namespace nodes_android;

[Service(Name = "nodes_android.NodeVpnService", Permission = "android.permission.BIND_VPN_SERVICE",
    Exported = true, ForegroundServiceType = ForegroundService.TypeSpecialUse)]
[IntentFilter([VpnService.ServiceInterface])]
[MetaData("android.app.PROPERTY_SPECIAL_USE_FGS_SUBTYPE", Value = "User-selected 2p2 relay tunnel")]
internal sealed class NodeVpnService : VpnService
{
    internal const string ActionStart = "nodes_android.action.START_VPN";
    internal const string ActionStop = "nodes_android.action.STOP_VPN";
    internal const string ExtraExitNode = "exit_node_id";
    private const string ChannelId = "node_vpn";
    private const int NotificationId = 2202;
    private ParcelFileDescriptor? tunnel;
    private bool stopping;
    private CancellationTokenSource? watchdog;
    private static readonly object StatusSync = new();
    private static SystemTunnelStatus status = new(SystemTunnelState.Stopped, string.Empty, "Phone VPN stopped");
    private static bool manualStopRequested;
    private static TaskCompletionSource<bool>? stopCompletion;

    internal static SystemTunnelStatus CurrentStatus
    {
        get { lock (StatusSync) return status; }
    }

    internal static void SetStatus(SystemTunnelState state, string exitNodeId, string message)
    {
        lock (StatusSync) status = new SystemTunnelStatus(state, exitNodeId, message);
        NodeState.AppendEvent($"PHONE_VPN {state} {message}");
    }

    internal static void RequestManualStop()
    {
        lock (StatusSync)
        {
            manualStopRequested = true;
            if (stopCompletion is null || stopCompletion.Task.IsCompleted)
                stopCompletion = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
            status = new SystemTunnelStatus(SystemTunnelState.Stopped, string.Empty, "Phone VPN stopped");
        }
        NodeState.AppendEvent("PHONE_VPN Stopped Phone VPN stopped");
    }

    internal static async Task WaitForManualStopAsync()
    {
        Task task;
        lock (StatusSync) task = stopCompletion?.Task ?? Task.CompletedTask;
        try { await task.WaitAsync(TimeSpan.FromSeconds(3)); }
        catch (TimeoutException) { }
    }

    private static bool TrySetBlocked(string exitNodeId)
    {
        lock (StatusSync)
        {
            if (manualStopRequested || status.State != SystemTunnelState.Running) return false;
            status = new SystemTunnelStatus(SystemTunnelState.Blocked, exitNodeId,
                "Relay lost; direct traffic remains blocked");
        }
        NodeState.AppendEvent("PHONE_VPN Blocked Relay lost; direct traffic remains blocked");
        return true;
    }

    public override StartCommandResult OnStartCommand(Intent? intent, StartCommandFlags flags, int startId)
    {
        if (intent?.Action == ActionStop)
        {
            RequestManualStop();
            _ = StopTunnelAsync();
            return StartCommandResult.NotSticky;
        }

        stopping = false;
        lock (StatusSync) manualStopRequested = false;
        var exitNodeId = intent?.GetStringExtra(ExtraExitNode) ?? string.Empty;
        CreateNotificationChannel();
        StartForeground(NotificationId, BuildNotification("Starting 2p2 phone tunnel"));
        _ = StartTunnelAsync(exitNodeId);
        return StartCommandResult.Sticky;
    }

    private async Task StartTunnelAsync(string exitNodeId)
    {
        try
        {
            await HevTun2SocksBridge.StopAsync();
            tunnel?.Close();

            var builder = new Builder(this)
                .SetSession("2P2 Relay")
                .SetMtu(1500)
                .SetBlocking(false)
                .AddAddress("198.18.0.1", 32)
                .AddRoute("0.0.0.0", 0)
                .AddAddress("fc00::1", 128)
                .AddRoute("::", 0)
                .AddDnsServer("198.18.0.2")
                .AddDisallowedApplication(PackageName!);
            tunnel = builder.Establish() ?? throw new InvalidOperationException("Android refused VPN interface");

            var config = $"""
                tunnel:
                  mtu: 1500
                  ipv4: 198.18.0.1
                  ipv6: 'fc00::1'
                socks5:
                  port: {RelayTrafficService.SocksPort}
                  address: '127.0.0.1'
                  udp: 'udp'
                mapdns:
                  address: 198.18.0.2
                  port: 53
                  network: 240.0.0.0
                  netmask: 240.0.0.0
                  cache-size: 10000
                misc:
                  task-stack-size: 24576
                  tcp-buffer-size: 4096
                  max-session-count: 512
                  log-level: warn
                """;
            var started = await HevTun2SocksBridge.StartAsync(config, tunnel.Fd);
            if (!started.Success) throw new InvalidOperationException(started.Message);

            SetStatus(SystemTunnelState.Running, exitNodeId,
                "TCP, UDP and DNS traffic routed through relay");
            UpdateNotification("Traffic is routed through 2p2 relay");
            watchdog?.Cancel();
            watchdog = new CancellationTokenSource();
            _ = WatchTunnelAsync(exitNodeId, watchdog.Token);
        }
        catch (Exception ex)
        {
            await HevTun2SocksBridge.StopAsync();
            tunnel?.Close();
            tunnel = null;
            SetStatus(SystemTunnelState.Error, exitNodeId, ex.Message);
            StopForeground(StopForegroundFlags.Remove);
            StopSelf();
        }
    }

    public override void OnRevoke()
    {
        _ = StopTunnelAsync();
        base.OnRevoke();
    }

    public override void OnDestroy()
    {
        watchdog?.Cancel();
        watchdog?.Dispose();
        watchdog = null;
        if (HevTun2SocksBridge.IsRunning)
            HevTun2SocksBridge.StopAsync().GetAwaiter().GetResult();
        tunnel?.Close();
        tunnel = null;
        if (!stopping) SetStatus(SystemTunnelState.Stopped, string.Empty, "Phone VPN stopped");
        base.OnDestroy();
    }

    private async Task StopTunnelAsync()
    {
        if (stopping) return;
        stopping = true;
        watchdog?.Cancel();
        watchdog?.Dispose();
        watchdog = null;
        await HevTun2SocksBridge.StopAsync();
        tunnel?.Close();
        tunnel = null;
        SetStatus(SystemTunnelState.Stopped, string.Empty, "Phone VPN stopped");
        lock (StatusSync) stopCompletion?.TrySetResult(true);
        StopForeground(StopForegroundFlags.Remove);
        StopSelf();
    }

    private async Task WatchTunnelAsync(string exitNodeId, CancellationToken cancellationToken)
    {
        try
        {
            while (!cancellationToken.IsCancellationRequested)
            {
                await Task.Delay(TimeSpan.FromSeconds(2), cancellationToken);
                var healthy = HevTun2SocksBridge.IsRunning && RelayTrafficService.SocksRunning &&
                    RelayService.ActiveTunnel(exitNodeId, RelayDirection.UsePeerAsRelay) is not null;
                if (healthy) continue;
                if (!TrySetBlocked(exitNodeId)) return;
                UpdateNotification("Relay lost - direct traffic is blocked");
                return;
            }
        }
        catch (System.OperationCanceledException) { }
    }

    private void CreateNotificationChannel()
    {
        if (Build.VERSION.SdkInt < BuildVersionCodes.O) return;
        var manager = (NotificationManager)GetSystemService(NotificationService)!;
        manager.CreateNotificationChannel(new NotificationChannel(
            ChannelId, "2P2 phone tunnel", NotificationImportance.Low));
    }

    private Notification BuildNotification(string text)
    {
        var open = new Intent(this, typeof(MainActivity));
        var pending = PendingIntent.GetActivity(this, 0, open,
            PendingIntentFlags.Immutable | PendingIntentFlags.UpdateCurrent);
        return new Notification.Builder(this, ChannelId)
            .SetContentTitle("2P2 Node VPN")
            .SetContentText(text)
            .SetSmallIcon(Resource.Mipmap.noods_icon)
            .SetOngoing(true)
            .SetContentIntent(pending)
            .Build();
    }

    private void UpdateNotification(string text)
    {
        var manager = (NotificationManager)GetSystemService(NotificationService)!;
        manager.Notify(NotificationId, BuildNotification(text));
    }
}
