namespace nodes_android;

internal enum RelayTunnelState
{
    Offline, RequestSent, RequestReceived, TunnelActive, TunnelRejected,
    TunnelCancelledByUs, TunnelCancelledByPeer, TunnelClosed, Error
}

internal enum RelayDirection { UsePeerAsRelay, AllowPeerToUseThisNode }

internal sealed record RelayTunnelInfo(
    string PeerNodeId,
    string RelayId,
    RelayDirection Direction,
    string ClientNodeId,
    string ExitNodeId,
    RelayTunnelState State,
    long ChangedAt,
    string Reason);

internal static class RelayService
{
    private static readonly object Sync = new();
    private static readonly Dictionary<string, RelayTunnelInfo> Tunnels = new(StringComparer.Ordinal);
    private static readonly HashSet<string> Permitted = new(StringComparer.OrdinalIgnoreCase);
    private static bool running;
    private static long counter;

    public static bool IsRunning { get { lock (Sync) return running; } }
    public static IReadOnlyList<RelayTunnelInfo> Snapshot()
    {
        lock (Sync) return Tunnels.Values.OrderByDescending(item => item.ChangedAt).ToList();
    }
    public static IReadOnlyList<string> PermittedClients()
    {
        lock (Sync) return Permitted.OrderBy(value => value, StringComparer.Ordinal).ToList();
    }

    public static void Start()
    {
        if (!LocalCredentialService.IsUnlocked) return;
        lock (Sync)
        {
            LoadPermissions();
            running = true;
        }
        NodeState.AppendEvent("GUI_RELAY started");
    }

    public static void Stop()
    {
        lock (Sync) running = false;
        _ = RelayTrafficService.StopSocksAsync();
        NodeState.AppendEvent("GUI_RELAY stopped");
    }

    public static async Task<NodeActionResult> RequestAsync(string peer, CancellationToken cancellationToken = default)
    {
        var local = NodeState.LoadOrCreate().NodeId;
        if (!ValidPeer(peer, local)) return new NodeActionResult(false, "invalid peer node_id");
        var direct = await AndroidNodeTransport.EnsureDirectRouteAsync(peer, cancellationToken);
        if (!direct.Success) return direct;
        string id;
        lock (Sync)
        {
            if (!running) return new NodeActionResult(false, "start Relay first");
            var live = Tunnels.Values.FirstOrDefault(item => item.PeerNodeId.Equals(peer, StringComparison.OrdinalIgnoreCase) &&
                item.Direction == RelayDirection.UsePeerAsRelay &&
                item.State is RelayTunnelState.RequestSent or RelayTunnelState.TunnelActive);
            if (live is not null)
                return new NodeActionResult(false, live.State == RelayTunnelState.TunnelActive
                    ? "relay corridor already active"
                    : "relay request already pending");
            id = MakeRelayId(local);
            Tunnels[id] = new RelayTunnelInfo(peer, id, RelayDirection.UsePeerAsRelay,
                local, peer, RelayTunnelState.RequestSent, Now(), string.Empty);
        }
        return await SendControlAsync(peer, "RELAY_REQUEST", id, cancellationToken: cancellationToken);
    }

    public static async Task<NodeActionResult> ApproveAsync(string peer, CancellationToken cancellationToken = default)
    {
        RelayTunnelInfo? tunnel;
        lock (Sync)
        {
            tunnel = Tunnels.Values.FirstOrDefault(item => item.PeerNodeId == peer &&
                item.Direction == RelayDirection.AllowPeerToUseThisNode && item.State == RelayTunnelState.RequestReceived);
            if (!running || tunnel is null) return new NodeActionResult(false, "incoming request not found");
            tunnel = tunnel with { State = RelayTunnelState.TunnelActive, ChangedAt = Now(), Reason = string.Empty };
            Tunnels[tunnel.RelayId] = tunnel;
            Permitted.Add(peer);
            SavePermissions();
        }
        return await SendControlAsync(peer, "RELAY_APPROVE", tunnel.RelayId, cancellationToken: cancellationToken);
    }

    public static bool Allow(string peer)
    {
        if (!ValidPeer(peer, NodeState.LoadOrCreate().NodeId)) return false;
        lock (Sync) { Permitted.Add(peer); SavePermissions(); }
        return true;
    }

    public static async Task<NodeActionResult> RejectAsync(string peer, CancellationToken cancellationToken = default)
    {
        return await ChangeIncomingAsync(peer, RelayTunnelState.TunnelRejected,
            "RELAY_REJECT", "rejected by owner", cancellationToken);
    }

    public static async Task<NodeActionResult> CancelAsync(string peer, CancellationToken cancellationToken = default)
    {
        RelayTunnelInfo? tunnel;
        lock (Sync)
        {
            tunnel = Tunnels.Values.FirstOrDefault(item => item.PeerNodeId == peer &&
                item.Direction == RelayDirection.UsePeerAsRelay && item.State == RelayTunnelState.RequestSent);
            if (!running || tunnel is null) return new NodeActionResult(false, "outgoing request not found");
            Tunnels[tunnel.RelayId] = tunnel with { State = RelayTunnelState.TunnelCancelledByUs, ChangedAt = Now() };
        }
        return await SendControlAsync(peer, "RELAY_CANCEL", tunnel.RelayId, cancellationToken: cancellationToken);
    }

    public static async Task<NodeActionResult> CloseAsync(string peer, CancellationToken cancellationToken = default)
    {
        RelayTunnelInfo? tunnel;
        lock (Sync)
        {
            tunnel = Tunnels.Values.FirstOrDefault(item => item.PeerNodeId == peer && item.State == RelayTunnelState.TunnelActive);
            if (!running || tunnel is null) return new NodeActionResult(false, "active corridor not found");
            Tunnels[tunnel.RelayId] = tunnel with { State = RelayTunnelState.TunnelClosed, ChangedAt = Now() };
        }
        return await SendControlAsync(peer, "RELAY_CLOSE", tunnel.RelayId, cancellationToken: cancellationToken);
    }

    public static async Task<NodeActionResult> RevokeAsync(string peer, CancellationToken cancellationToken = default)
    {
        List<RelayTunnelInfo> closed;
        lock (Sync)
        {
            var removed = Permitted.Remove(peer);
            closed = Tunnels.Values.Where(item => item.PeerNodeId == peer &&
                item.Direction == RelayDirection.AllowPeerToUseThisNode && item.State == RelayTunnelState.TunnelActive).ToList();
            foreach (var tunnel in closed)
                Tunnels[tunnel.RelayId] = tunnel with { State = RelayTunnelState.TunnelClosed,
                    ChangedAt = Now(), Reason = "permission revoked" };
            if (removed) SavePermissions();
            if (!removed && closed.Count == 0) return new NodeActionResult(false, "permission not found");
        }
        foreach (var tunnel in closed)
            await SendControlAsync(peer, "RELAY_CLOSE", tunnel.RelayId, "permission revoked", cancellationToken);
        return new NodeActionResult(true, "permission revoked");
    }

    public static async Task HandlePacketAsync(NodePacket packet, CancellationToken cancellationToken)
    {
        if (packet.Category != "RELAY" || string.IsNullOrWhiteSpace(packet.From)) return;
        if (await RelayTrafficService.HandlePacketAsync(packet, cancellationToken)) return;
        string id = string.IsNullOrWhiteSpace(packet.RelayId) ? packet.ReplyTo : packet.RelayId;
        if (string.IsNullOrWhiteSpace(id)) return;
        bool autoApprove = false;
        lock (Sync)
        {
            if (!running) return;
            var existing = Tunnels.TryGetValue(id, out var value) ? value : null;
            var info = existing ?? new RelayTunnelInfo(packet.From, id, RelayDirection.AllowPeerToUseThisNode,
                packet.ClientNodeId, packet.ExitNodeId, RelayTunnelState.Offline, Now(), string.Empty);
            info = info with { PeerNodeId = packet.From, ChangedAt = Now() };
            switch (packet.Type)
            {
                case "RELAY_REQUEST":
                    autoApprove = Permitted.Contains(packet.From);
                    info = info with
                    {
                        Direction = RelayDirection.AllowPeerToUseThisNode,
                        ClientNodeId = string.IsNullOrWhiteSpace(packet.ClientNodeId) ? packet.From : packet.ClientNodeId,
                        ExitNodeId = string.IsNullOrWhiteSpace(packet.ExitNodeId) ? NodeState.LoadOrCreate().NodeId : packet.ExitNodeId,
                        State = autoApprove ? RelayTunnelState.TunnelActive : RelayTunnelState.RequestReceived,
                        Reason = autoApprove ? "got permission" : string.Empty
                    };
                    break;
                case "RELAY_APPROVE": info = info with { Direction = RelayDirection.UsePeerAsRelay,
                    State = RelayTunnelState.TunnelActive, Reason = string.Empty }; break;
                case "RELAY_REJECT": info = info with { State = RelayTunnelState.TunnelRejected, Reason = packet.Payload }; break;
                case "RELAY_CANCEL": info = info with { State = RelayTunnelState.TunnelCancelledByPeer }; break;
                case "RELAY_CLOSE": info = info with { State = RelayTunnelState.TunnelClosed, Reason = packet.Reason }; break;
                default: return;
            }
            Tunnels[id] = info;
        }
        NodeState.AppendEvent($"RELAY_{packet.Type} from={packet.From} relay_id={id}");
        if (autoApprove) await SendControlAsync(packet.From, "RELAY_APPROVE", id, cancellationToken: cancellationToken);
    }

    private static async Task<NodeActionResult> ChangeIncomingAsync(string peer, RelayTunnelState state,
        string type, string reason, CancellationToken cancellationToken)
    {
        RelayTunnelInfo? tunnel;
        lock (Sync)
        {
            tunnel = Tunnels.Values.FirstOrDefault(item => item.PeerNodeId == peer &&
                item.Direction == RelayDirection.AllowPeerToUseThisNode && item.State == RelayTunnelState.RequestReceived);
            if (!running || tunnel is null) return new NodeActionResult(false, "incoming request not found");
            Tunnels[tunnel.RelayId] = tunnel with { State = state, ChangedAt = Now(), Reason = reason };
        }
        return await SendControlAsync(peer, type, tunnel.RelayId, reason, cancellationToken);
    }

    private static Task<NodeActionResult> SendControlAsync(string peer, string type, string relayId,
        string reason = "", CancellationToken cancellationToken = default) =>
        AndroidNodeTransport.SendRelayControlAsync(peer, type, relayId, reason, cancellationToken);

    private static bool ValidPeer(string peer, string local) => peer.Length == 32 &&
        peer.All(Uri.IsHexDigit) && !peer.Equals(local, StringComparison.OrdinalIgnoreCase);
    private static long Now() => DateTimeOffset.UtcNow.ToUnixTimeSeconds();
    private static string MakeRelayId(string local) => $"{local}_{Now()}_{Interlocked.Increment(ref counter)}";
    private static string PermissionPath => Path.Combine(FileSystem.AppDataDirectory, "relay_permissions.dat");
    private static void LoadPermissions()
    {
        Permitted.Clear();
        if (File.Exists(PermissionPath))
            foreach (var line in File.ReadAllLines(PermissionPath).Where(line => !string.IsNullOrWhiteSpace(line)))
                Permitted.Add(line.Trim());
    }
    private static void SavePermissions() => File.WriteAllLines(PermissionPath,
        Permitted.OrderBy(value => value, StringComparer.Ordinal));

    internal static RelayTunnelInfo? ActiveTunnel(string peer, RelayDirection direction)
    {
        lock (Sync) return Tunnels.Values.FirstOrDefault(item => item.PeerNodeId == peer &&
            item.Direction == direction && item.State == RelayTunnelState.TunnelActive);
    }

    internal static bool CanAcceptOpen(string relayId, string clientNodeId)
    {
        lock (Sync) return running && Permitted.Contains(clientNodeId) &&
            Tunnels.TryGetValue(relayId, out var tunnel) &&
            tunnel.Direction == RelayDirection.AllowPeerToUseThisNode &&
            tunnel.State == RelayTunnelState.TunnelActive;
    }
}
