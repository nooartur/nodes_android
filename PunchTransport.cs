using System.Collections.Concurrent;
using System.Net;
using System.Net.Sockets;
using System.Security.Cryptography;
using System.Text;

namespace nodes_android;

internal static class PunchTransport
{
    private const string Magic = "2P2-PUNCH/1";
    private static readonly ConcurrentDictionary<string, PunchTicket> Tickets = new(StringComparer.Ordinal);
    private static readonly ConcurrentDictionary<string, PendingDiscovery> Discoveries = new(StringComparer.Ordinal);
    private static readonly ConcurrentDictionary<string, PunchRoute> RoutesByPeer = new(StringComparer.OrdinalIgnoreCase);
    private static readonly ConcurrentDictionary<string, PunchRoute> RoutesById = new(StringComparer.Ordinal);
    private static UdpClient? udp;
    private static string localNodeId = string.Empty;
    private static Func<NodePacket, BootstrapEntry, CancellationToken, Task>? onPacket;
    private static Task? receiveTask;
    private static Task? maintenanceTask;
    private static int attemptSeconds = 30;
    private static int keepaliveSeconds = 15;
    private static bool forceRelay;
    public static bool ForceRelay => forceRelay;

    public static void Configure(NetworkRules rules)
    {
        attemptSeconds = (int)Math.Clamp(rules.PunchAttemptSeconds, 5, 120);
        keepaliveSeconds = (int)Math.Clamp(rules.PunchKeepaliveSeconds, 5, 60);
        forceRelay = rules.ForceRelay;
    }

    public static void Start(string nodeId, int port,
        Func<NodePacket, BootstrapEntry, CancellationToken, Task> packetHandler,
        CancellationToken cancellationToken)
    {
        if (udp is not null) return;
        Configure(NetworkRules.Load());
        localNodeId = nodeId;
        onPacket = packetHandler;
        udp = new UdpClient(new IPEndPoint(IPAddress.Any, port));
        receiveTask = ReceiveLoopAsync(udp, cancellationToken);
        maintenanceTask = MaintenanceLoopAsync(cancellationToken);
        NodeState.AppendEvent($"PUNCH_UDP_LISTEN port={port}");
    }

    public static async Task StopAsync()
    {
        var active = udp;
        udp = null;
        active?.Dispose();
        foreach (var pending in Discoveries.Values) pending.Completion.TrySetCanceled();
        Discoveries.Clear();
        Tickets.Clear();
        RoutesByPeer.Clear();
        RoutesById.Clear();
        foreach (var task in new[] { receiveTask, maintenanceTask })
            if (task is not null) try { await task.WaitAsync(TimeSpan.FromSeconds(1)); } catch { }
        receiveTask = null;
        maintenanceTask = null;
        localNodeId = string.Empty;
    }

    public static bool HasDirectRoute(string peerNodeId) =>
        RoutesByPeer.TryGetValue(peerNodeId, out var route) && route.Direct &&
        route.LastReceived > DateTimeOffset.UtcNow.AddSeconds(-Math.Max(keepaliveSeconds * 3, 15)).ToUnixTimeSeconds();

    public static async Task<PunchObservation?> DiscoverAsync(
        BootstrapEntry representative, CancellationToken cancellationToken)
    {
        var active = udp;
        if (active is null || !IPAddress.TryParse(representative.Ip, out var address)) return null;
        var nonce = RandomHex(16);
        var endpoint = new IPEndPoint(address, representative.Port);
        var completion = new TaskCompletionSource<PunchObservation>(TaskCreationOptions.RunContinuationsAsynchronously);
        Discoveries[nonce] = new PendingDiscovery(endpoint, completion);
        try
        {
            await SendFieldsAsync(endpoint, new Dictionary<string, string>
            {
                ["kind"] = "DISCOVER", ["node_id"] = localNodeId, ["nonce"] = nonce
            }, null, cancellationToken);
            return await completion.Task.WaitAsync(TimeSpan.FromSeconds(5), cancellationToken);
        }
        catch (TimeoutException) { return null; }
        finally { Discoveries.TryRemove(nonce, out _); }
    }

    public static bool ValidateTicket(
        string ticket, string nodeId, string ip, int port)
    {
        if (!Tickets.TryRemove(ticket, out var stored)) return false;
        var now = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
        return stored.ExpiresAt >= now && stored.NodeId.Equals(nodeId, StringComparison.OrdinalIgnoreCase) &&
               stored.Endpoint.Port == port && stored.Endpoint.Address.ToString().Equals(ip, StringComparison.OrdinalIgnoreCase);
    }

    public static void PreparePunch(string punchId, string peerNodeId, string ip, int port)
    {
        if (udp is null || !IPAddress.TryParse(ip, out var address) || port is <= 0 or > 65535) return;
        var route = new PunchRoute(punchId, peerNodeId, new IPEndPoint(address, port));
        RoutesById[punchId] = route;
        RoutesByPeer[peerNodeId] = route;
        _ = ProbeLoopAsync(route);
        NodeState.AppendEvent($"PUNCH_PROBING id={punchId} peer={peerNodeId} endpoint={ip}:{port}");
    }

    public static async Task<bool> TrySendPacketAsync(
        string peerNodeId, NodePacket packet, bool forceWeak, CancellationToken cancellationToken)
    {
        if (!RoutesByPeer.TryGetValue(peerNodeId, out var route) || !route.Direct || udp is null) return false;
        var wire = NodeCryptoEnvelope.WrapOutbound(packet, forceWeak);
        var payload = NodePacketSerializer.SerializeBytes(wire);
        if (payload.Length > 1050) return false;
        try
        {
            await SendFieldsAsync(route.Endpoint, new Dictionary<string, string>
            {
                ["kind"] = "DATA", ["punch_id"] = route.PunchId,
                ["from"] = localNodeId, ["to"] = peerNodeId
            }, payload, cancellationToken);
            route.LastSent = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
            return true;
        }
        catch (Exception ex) when (ex is not OperationCanceledException)
        {
            NodeState.AppendEvent($"PUNCH_DATA_FAIL peer={peerNodeId} {ex.GetType().Name}");
            return false;
        }
    }

    private static async Task ReceiveLoopAsync(UdpClient active, CancellationToken cancellationToken)
    {
        try
        {
            while (!cancellationToken.IsCancellationRequested)
            {
                var received = await active.ReceiveAsync(cancellationToken);
                if (!TryParse(received.Buffer, out var fields, out var body)) continue;
                var kind = Value(fields, "kind");
                try
                {
                    if (kind == "DISCOVER") await HandleDiscoverAsync(fields, received.RemoteEndPoint, cancellationToken);
                    else if (kind == "OBSERVED") HandleObserved(fields, received.RemoteEndPoint);
                    else if (kind is "PROBE" or "PROBE_ACK" or "KEEPALIVE")
                        await HandleRouteSignalAsync(kind, fields, received.RemoteEndPoint, cancellationToken);
                    else if (kind == "DATA") await HandleDataAsync(fields, body, received.RemoteEndPoint, cancellationToken);
                }
                catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested) { throw; }
                catch (Exception ex) { NodeState.AppendEvent($"PUNCH_DATAGRAM_REJECT {ex.GetType().Name}"); }
            }
        }
        catch (OperationCanceledException) { }
        catch (ObjectDisposedException) { }
        catch (Exception ex) { NodeState.AppendEvent($"PUNCH_UDP_STOP {ex.GetType().Name}: {ex.Message}"); }
    }

    private static async Task HandleDiscoverAsync(
        IReadOnlyDictionary<string, string> fields, IPEndPoint sender, CancellationToken cancellationToken)
    {
        var nodeId = Value(fields, "node_id").ToLowerInvariant();
        var nonce = Value(fields, "nonce");
        if (nodeId.Length != 32 || !nodeId.All(Uri.IsHexDigit) || nonce.Length is < 16 or > 160) return;
        var ticket = RandomHex(32);
        Tickets[ticket] = new PunchTicket(nodeId, sender, DateTimeOffset.UtcNow.AddSeconds(30).ToUnixTimeSeconds());
        await SendFieldsAsync(sender, new Dictionary<string, string>
        {
            ["kind"] = "OBSERVED", ["nonce"] = nonce, ["ticket"] = ticket,
            ["ip"] = sender.Address.ToString(), ["port"] = sender.Port.ToString()
        }, null, cancellationToken);
    }

    private static void HandleObserved(IReadOnlyDictionary<string, string> fields, IPEndPoint sender)
    {
        var nonce = Value(fields, "nonce");
        if (!Discoveries.TryGetValue(nonce, out var pending) ||
            pending.Representative.Port != sender.Port || !pending.Representative.Address.Equals(sender.Address) ||
            !IPAddress.TryParse(Value(fields, "ip"), out var ip) ||
            !int.TryParse(Value(fields, "port"), out var port) || port is <= 0 or > 65535) return;
        var ticket = Value(fields, "ticket");
        if (ticket.Length is < 16 or > 160) return;
        pending.Completion.TrySetResult(new PunchObservation(ip.ToString(), port, ticket));
    }

    private static async Task HandleRouteSignalAsync(
        string kind, IReadOnlyDictionary<string, string> fields, IPEndPoint sender,
        CancellationToken cancellationToken)
    {
        var punchId = Value(fields, "punch_id");
        var from = Value(fields, "from");
        var to = Value(fields, "to");
        if (!to.Equals(localNodeId, StringComparison.OrdinalIgnoreCase) ||
            !RoutesById.TryGetValue(punchId, out var route) ||
            !route.PeerNodeId.Equals(from, StringComparison.OrdinalIgnoreCase)) return;
        route.Endpoint = sender;
        route.LastReceived = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
        if (kind is "PROBE" or "PROBE_ACK") MarkDirect(route);
        if (kind == "PROBE")
            await SendFieldsAsync(sender, Signal("PROBE_ACK", route), null, cancellationToken);
    }

    private static async Task HandleDataAsync(
        IReadOnlyDictionary<string, string> fields, byte[] body, IPEndPoint sender,
        CancellationToken cancellationToken)
    {
        var punchId = Value(fields, "punch_id");
        var from = Value(fields, "from");
        var to = Value(fields, "to");
        if (!to.Equals(localNodeId, StringComparison.OrdinalIgnoreCase) || body.Length == 0 ||
            !RoutesById.TryGetValue(punchId, out var route) || !route.Direct ||
            !route.PeerNodeId.Equals(from, StringComparison.OrdinalIgnoreCase)) return;
        route.Endpoint = sender;
        route.LastReceived = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
        var wire = NodePacketSerializer.Deserialize(body);
        var unwrap = NodeCryptoEnvelope.UnwrapInboundResult(wire);
        if (unwrap.RecoveryRequired || onPacket is null) return;
        if (!unwrap.Packet.From.Equals(route.PeerNodeId, StringComparison.OrdinalIgnoreCase) ||
            !unwrap.Packet.To.Equals(localNodeId, StringComparison.OrdinalIgnoreCase)) return;
        await onPacket(unwrap.Packet, new BootstrapEntry(from, sender.Address.ToString(), sender.Port), cancellationToken);
    }

    private static async Task ProbeLoopAsync(PunchRoute route)
    {
        var deadline = DateTimeOffset.UtcNow.AddSeconds(attemptSeconds);
        while (udp is not null && !route.Direct && DateTimeOffset.UtcNow < deadline)
        {
            try { await SendFieldsAsync(route.Endpoint, Signal("PROBE", route), null, CancellationToken.None); }
            catch { }
            await Task.Delay(500);
        }
        if (!route.Direct)
        {
            RoutesById.TryRemove(route.PunchId, out _);
            RoutesByPeer.TryRemove(route.PeerNodeId, out _);
            NodeState.AppendEvent($"PUNCH_FAILED id={route.PunchId} peer={route.PeerNodeId}");
        }
    }

    private static async Task MaintenanceLoopAsync(CancellationToken cancellationToken)
    {
        while (!cancellationToken.IsCancellationRequested)
        {
            await Task.Delay(TimeSpan.FromSeconds(1), cancellationToken);
            var now = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
            foreach (var route in RoutesByPeer.Values.Distinct())
            {
                if (!route.Direct) continue;
                if (route.LastReceived + Math.Max(keepaliveSeconds * 3, 15) < now)
                {
                    RoutesByPeer.TryRemove(route.PeerNodeId, out _);
                    RoutesById.TryRemove(route.PunchId, out _);
                    NodeState.AppendEvent($"PUNCH_EXPIRED id={route.PunchId} peer={route.PeerNodeId}");
                }
                else if (route.LastSent + keepaliveSeconds <= now)
                {
                    try { await SendFieldsAsync(route.Endpoint, Signal("KEEPALIVE", route), null, cancellationToken); }
                    catch { }
                    route.LastSent = now;
                }
            }
            foreach (var ticket in Tickets.Where(item => item.Value.ExpiresAt < now).ToList()) Tickets.TryRemove(ticket.Key, out _);
        }
    }

    private static void MarkDirect(PunchRoute route)
    {
        if (!route.Direct)
        {
            route.Direct = true;
            NodeState.AppendEvent($"PUNCH_DIRECT id={route.PunchId} peer={route.PeerNodeId} endpoint={route.Endpoint}");
        }
    }

    private static Dictionary<string, string> Signal(string kind, PunchRoute route) => new()
    {
        ["kind"] = kind, ["punch_id"] = route.PunchId,
        ["from"] = localNodeId, ["to"] = route.PeerNodeId
    };

    private static async Task SendFieldsAsync(
        IPEndPoint endpoint, IReadOnlyDictionary<string, string> fields, byte[]? body,
        CancellationToken cancellationToken)
    {
        var active = udp ?? throw new InvalidOperationException("punch UDP is not running");
        var text = new StringBuilder(Magic).Append('\n');
        foreach (var field in fields) text.Append(field.Key).Append('=').Append(field.Value).Append('\n');
        text.Append("payload_size=").Append(body?.Length ?? 0).Append("\n\n");
        var header = Encoding.UTF8.GetBytes(text.ToString());
        var datagram = new byte[header.Length + (body?.Length ?? 0)];
        header.CopyTo(datagram, 0);
        body?.CopyTo(datagram, header.Length);
        await active.SendAsync(datagram, endpoint, cancellationToken);
    }

    private static bool TryParse(byte[] data, out Dictionary<string, string> fields, out byte[] body)
    {
        fields = new Dictionary<string, string>(StringComparer.Ordinal);
        body = Array.Empty<byte>();
        var split = -1;
        for (var i = 0; i + 1 < data.Length; i++)
            if (data[i] == (byte)'\n' && data[i + 1] == (byte)'\n') { split = i; break; }
        if (split < 0) return false;
        var header = Encoding.UTF8.GetString(data, 0, split).Split('\n');
        if (header.Length == 0 || header[0] != Magic) return false;
        foreach (var line in header.Skip(1))
        {
            var separator = line.IndexOf('=');
            if (separator > 0) fields.TryAdd(line[..separator], line[(separator + 1)..]);
        }
        if (!int.TryParse(Value(fields, "payload_size"), out var size) || size < 0 || size != data.Length - split - 2) return false;
        body = data.AsSpan(split + 2).ToArray();
        return true;
    }

    private static string Value(IReadOnlyDictionary<string, string> fields, string key) =>
        fields.TryGetValue(key, out var value) ? value : string.Empty;
    private static string RandomHex(int bytes) => Convert.ToHexString(RandomNumberGenerator.GetBytes(bytes)).ToLowerInvariant();

    private sealed record PunchTicket(string NodeId, IPEndPoint Endpoint, long ExpiresAt);
    private sealed record PendingDiscovery(IPEndPoint Representative, TaskCompletionSource<PunchObservation> Completion);
    private sealed class PunchRoute(string punchId, string peerNodeId, IPEndPoint endpoint)
    {
        public string PunchId { get; } = punchId;
        public string PeerNodeId { get; } = peerNodeId;
        public IPEndPoint Endpoint { get; set; } = endpoint;
        public bool Direct { get; set; }
        public long LastReceived { get; set; } = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
        public long LastSent { get; set; }
    }
}

internal sealed record PunchObservation(string Ip, int Port, string Ticket);
