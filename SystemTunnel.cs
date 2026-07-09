namespace nodes_android;

internal enum SystemTunnelState
{
    Stopped,
    PermissionRequired,
    Starting,
    Prepared,
    Running,
    Blocked,
    Error
}

internal sealed record SystemTunnelStatus(SystemTunnelState State, string ExitNodeId, string Message);

internal interface ISystemTunnel
{
    SystemTunnelStatus Status { get; }
    Task<NodeActionResult> PrepareAsync();
    Task<NodeActionResult> StartAsync(string exitNodeId);
    Task StopAsync();
}

internal static class SystemTunnel
{
    public static ISystemTunnel Current { get; set; } = new UnsupportedSystemTunnel();

    private sealed class UnsupportedSystemTunnel : ISystemTunnel
    {
        public SystemTunnelStatus Status => new(SystemTunnelState.Stopped, string.Empty, "system tunnel unavailable");
        public Task<NodeActionResult> PrepareAsync() =>
            Task.FromResult(new NodeActionResult(false, "system tunnel unavailable"));
        public Task<NodeActionResult> StartAsync(string exitNodeId) => PrepareAsync();
        public Task StopAsync() => Task.CompletedTask;
    }
}
