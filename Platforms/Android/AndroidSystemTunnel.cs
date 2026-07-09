using Android.Content;
using Android.Net;
using Android.OS;
using AndroidX.Core.Content;

namespace nodes_android;

internal sealed class AndroidSystemTunnel : ISystemTunnel
{
    public SystemTunnelStatus Status => NodeVpnService.CurrentStatus;

    public async Task<NodeActionResult> PrepareAsync()
    {
        var activity = MainActivity.Current;
        if (activity is null) return new NodeActionResult(false, "Android activity unavailable");

        var permission = VpnService.Prepare(activity);
        if (permission is not null)
        {
            NodeVpnService.SetStatus(SystemTunnelState.PermissionRequired, string.Empty,
                "waiting for Android VPN permission");
            if (!await activity.RequestVpnPermissionAsync(permission))
            {
                NodeVpnService.SetStatus(SystemTunnelState.Stopped, string.Empty, "VPN permission denied");
                return new NodeActionResult(false, "VPN permission denied");
            }
        }

        NodeVpnService.SetStatus(SystemTunnelState.Prepared, string.Empty, "Android VPN permission granted");
        return new NodeActionResult(true, "Android VPN prepared");
    }

    public async Task<NodeActionResult> StartAsync(string exitNodeId)
    {
        if (Status.State == SystemTunnelState.Running)
            return new NodeActionResult(false, "Phone VPN already running");
        if (Status.State == SystemTunnelState.Blocked)
        {
            await StopAsync();
            await Task.Delay(150);
        }
        if (RelayService.ActiveTunnel(exitNodeId, RelayDirection.UsePeerAsRelay) is null)
            return new NodeActionResult(false, "approved relay corridor required");

        var prepared = await PrepareAsync();
        if (!prepared.Success) return prepared;

        var socks = RelayTrafficService.SocksRunning
            ? new NodeActionResult(true, "SOCKS already running")
            : await RelayTrafficService.StartSocksAsync(exitNodeId);
        if (!socks.Success) return socks;

        NodeVpnService.SetStatus(SystemTunnelState.Starting, exitNodeId, "starting Android VPN service");
        var activity = MainActivity.Current!;
        var intent = new Intent(activity, typeof(NodeVpnService));
        intent.SetAction(NodeVpnService.ActionStart);
        intent.PutExtra(NodeVpnService.ExtraExitNode, exitNodeId);
        if (Build.VERSION.SdkInt >= BuildVersionCodes.O)
            ContextCompat.StartForegroundService(activity, intent);
        else
            activity.StartService(intent);

        for (var attempt = 0; attempt < 100; attempt++)
        {
            var current = Status;
            if (current.State == SystemTunnelState.Running)
                return new NodeActionResult(true, current.Message);
            if (current.State == SystemTunnelState.Error)
                return new NodeActionResult(false, current.Message);
            await Task.Delay(25);
        }
        return new NodeActionResult(false, "Android VPN service start timeout");
    }

    public async Task StopAsync()
    {
        NodeVpnService.RequestManualStop();
        var activity = MainActivity.Current;
        if (activity is null) return;
        var intent = new Intent(activity, typeof(NodeVpnService));
        intent.SetAction(NodeVpnService.ActionStop);
        activity.StartService(intent);
        await NodeVpnService.WaitForManualStopAsync();
    }
}
