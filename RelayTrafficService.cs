using System.Collections.Concurrent;
using System.Net;
using System.Net.Sockets;

namespace nodes_android;

internal sealed class RelayTrafficSession : IDisposable
{
    public required string SessionId { get; init; }
    public required string RelayId { get; init; }
    public required string ClientNodeId { get; init; }
    public required string ExitNodeId { get; init; }
    public required string Host { get; init; }
    public required int Port { get; init; }
    public required TcpClient Client { get; init; }
    public bool ExitSide { get; init; }
    public bool OpenConfirmed { get; set; }
    public long BytesIn;
    public long BytesOut;
    public SemaphoreSlim WriteGate { get; } = new(1, 1);
    public void Dispose() { Client.Dispose(); WriteGate.Dispose(); }
}

internal sealed class RelayUdpSession : IDisposable
{
    public required string SessionId { get; init; }
    public required string RelayId { get; init; }
    public required string ClientNodeId { get; init; }
    public required string ExitNodeId { get; init; }
    public required UdpClient Udp { get; init; }
    public TcpClient? Control { get; init; }
    public IPEndPoint? LocalClient { get; set; }
    public bool ExitSide { get; init; }
    public long BytesIn;
    public long BytesOut;
    public void Dispose() { Udp.Dispose(); Control?.Dispose(); }
}

internal static class RelayTrafficService
{
    private static readonly ConcurrentDictionary<string, RelayTrafficSession> Sessions = new(StringComparer.Ordinal);
    private static readonly ConcurrentDictionary<string, RelayUdpSession> UdpSessions = new(StringComparer.Ordinal);
    private static readonly object ListenerSync = new();
    private static TcpListener? socksListener;
    private static CancellationTokenSource? socksLifetime;
    private static string socksExit = string.Empty;
    private static int socksPort;

    public static bool SocksRunning { get { lock (ListenerSync) return socksListener is not null; } }
    public static string SocksExit { get { lock (ListenerSync) return socksExit; } }
    public static int SocksPort { get { lock (ListenerSync) return socksPort; } }
    public static (int Sessions, long BytesIn, long BytesOut) Stats() =>
        (Sessions.Count + UdpSessions.Count,
            Sessions.Values.Sum(item => Interlocked.Read(ref item.BytesIn)) + UdpSessions.Values.Sum(item => Interlocked.Read(ref item.BytesIn)),
            Sessions.Values.Sum(item => Interlocked.Read(ref item.BytesOut)) + UdpSessions.Values.Sum(item => Interlocked.Read(ref item.BytesOut)));

    public static Task<NodeActionResult> StartSocksAsync(string exitNodeId, int port = 1080)
    {
        if (!LocalCredentialService.IsUnlocked)
            return Task.FromResult(new NodeActionResult(false, "node is locked"));
        if (RelayService.ActiveTunnel(exitNodeId, RelayDirection.UsePeerAsRelay) is null)
            return Task.FromResult(new NodeActionResult(false, "approved relay corridor required"));
        lock (ListenerSync)
        {
            if (socksListener is not null) return Task.FromResult(new NodeActionResult(false, "SOCKS already running"));
            try
            {
                socksListener = new TcpListener(IPAddress.Loopback, port);
                socksListener.Start(8);
                socksLifetime = new CancellationTokenSource();
                socksExit = exitNodeId;
                socksPort = port;
                _ = AcceptSocksLoopAsync(socksListener, socksLifetime.Token);
                NodeState.AppendEvent($"GUI_RELAY_SOCKS start exit={exitNodeId} port={port}");
                return Task.FromResult(new NodeActionResult(true, $"SOCKS 127.0.0.1:{port}"));
            }
            catch (Exception ex)
            {
                socksListener = null;
                return Task.FromResult(new NodeActionResult(false, ex.Message));
            }
        }
    }

    public static async Task StopSocksAsync()
    {
        TcpListener? listener;
        lock (ListenerSync)
        {
            listener = socksListener;
            socksListener = null;
            socksLifetime?.Cancel();
            socksLifetime?.Dispose();
            socksLifetime = null;
            socksExit = string.Empty;
            socksPort = 0;
        }
        listener?.Stop();
        foreach (var id in Sessions.Keys.ToList()) await CloseSessionAsync(id, notify: true);
        foreach (var item in UdpSessions.ToArray())
            if (UdpSessions.TryRemove(item.Key, out var udp)) udp.Dispose();
        NodeState.AppendEvent("GUI_RELAY_SOCKS stopped");
    }

    public static async Task<bool> HandlePacketAsync(NodePacket packet, CancellationToken cancellationToken)
    {
        if (packet.Type is not ("RELAY_OPEN" or "RELAY_OPEN_OK" or "RELAY_OPEN_FAIL" or "RELAY_DATA" or "RELAY_UDP_DATA") &&
            !(packet.Type == "RELAY_CLOSE" && packet.SessionId.Length > 0)) return false;
        if (packet.Ttl != 1 || packet.HopCount != 0) return true;
        switch (packet.Type)
        {
            case "RELAY_OPEN": await HandleOpenAsync(packet, cancellationToken); break;
            case "RELAY_OPEN_OK": await HandleOpenOkAsync(packet, cancellationToken); break;
            case "RELAY_OPEN_FAIL": await CloseSessionAsync(packet.SessionId, false); break;
            case "RELAY_DATA": await HandleDataAsync(packet, cancellationToken); break;
            case "RELAY_UDP_DATA": await HandleUdpDataAsync(packet, cancellationToken); break;
            case "RELAY_CLOSE": await CloseSessionAsync(packet.SessionId, false); break;
        }
        return true;
    }

    private static async Task AcceptSocksLoopAsync(TcpListener listener, CancellationToken cancellationToken)
    {
        while (!cancellationToken.IsCancellationRequested)
        {
            try
            {
                var client = await listener.AcceptTcpClientAsync(cancellationToken);
                _ = HandleSocksClientAsync(client, cancellationToken);
            }
            catch (OperationCanceledException) { return; }
            catch (ObjectDisposedException) { return; }
        }
    }

    private static async Task HandleSocksClientAsync(TcpClient client, CancellationToken cancellationToken)
    {
        try
        {
            var stream = client.GetStream();
            var greeting = new byte[2];
            await stream.ReadExactlyAsync(greeting, cancellationToken);
            if (greeting[0] != 5 || greeting[1] == 0) throw new InvalidDataException("SOCKS5 greeting");
            var methods = new byte[greeting[1]];
            await stream.ReadExactlyAsync(methods, cancellationToken);
            await stream.WriteAsync(new byte[] { 5, 0 }, cancellationToken);
            var request = new byte[4];
            await stream.ReadExactlyAsync(request, cancellationToken);
            if (request[0] != 5 || request[1] is not (1 or 3)) throw new InvalidDataException("SOCKS5 command unsupported");
            string host = request[3] switch
            {
                1 => new IPAddress(await ReadAsync(stream, 4, cancellationToken)).ToString(),
                3 => System.Text.Encoding.UTF8.GetString(await ReadAsync(stream,
                    (await ReadAsync(stream, 1, cancellationToken))[0], cancellationToken)),
                4 => new IPAddress(await ReadAsync(stream, 16, cancellationToken)).ToString(),
                _ => throw new InvalidDataException("SOCKS5 address type")
            };
            var portBytes = await ReadAsync(stream, 2, cancellationToken);
            var port = portBytes[0] * 256 + portBytes[1];
            if (request[1] == 3)
            {
                await HandleSocksUdpAssociateAsync(client, stream, cancellationToken);
                return;
            }
            string exit;
            lock (ListenerSync) exit = socksExit;
            var tunnel = RelayService.ActiveTunnel(exit, RelayDirection.UsePeerAsRelay) ??
                         throw new InvalidOperationException("relay corridor closed");
            var localNode = NodeState.LoadOrCreate().NodeId;
            var session = new RelayTrafficSession
            {
                SessionId = $"{localNode}_{DateTimeOffset.UtcNow.ToUnixTimeMilliseconds()}_{Random.Shared.Next(1000, 9999)}",
                RelayId = tunnel.RelayId, ClientNodeId = localNode, ExitNodeId = exit,
                Host = host, Port = port, Client = client, ExitSide = false
            };
            Sessions[session.SessionId] = session;
            var sent = await AndroidNodeTransport.SendRelayTrafficAsync(session, "RELAY_OPEN", null, string.Empty, cancellationToken);
            if (!sent.Success) throw new IOException(sent.Message);
        }
        catch
        {
            try { await client.GetStream().WriteAsync(new byte[] { 5, 1, 0, 1, 0, 0, 0, 0, 0, 0 }, cancellationToken); } catch { }
            client.Dispose();
        }
    }

    private static async Task HandleSocksUdpAssociateAsync(
        TcpClient control, NetworkStream stream, CancellationToken cancellationToken)
    {
        string exit;
        lock (ListenerSync) exit = socksExit;
        var tunnel = RelayService.ActiveTunnel(exit, RelayDirection.UsePeerAsRelay) ??
                     throw new InvalidOperationException("relay corridor closed");
        var localNode = NodeState.LoadOrCreate().NodeId;
        var udp = new UdpClient(new IPEndPoint(IPAddress.Loopback, 0));
        var bound = (IPEndPoint)udp.Client.LocalEndPoint!;
        var session = new RelayUdpSession
        {
            SessionId = $"{localNode}_{DateTimeOffset.UtcNow.ToUnixTimeMilliseconds()}_{Random.Shared.Next(1000, 9999)}_udp",
            RelayId = tunnel.RelayId, ClientNodeId = localNode, ExitNodeId = exit,
            Udp = udp, Control = control, ExitSide = false
        };
        UdpSessions[session.SessionId] = session;
        var address = IPAddress.Loopback.GetAddressBytes();
        await stream.WriteAsync(new byte[] { 5, 0, 0, 1, address[0], address[1], address[2], address[3],
            (byte)(bound.Port >> 8), (byte)bound.Port }, cancellationToken);
        NodeState.AppendEvent($"RELAY_UDP_ASSOC session={session.SessionId} port={bound.Port}");
        _ = PumpLocalUdpAsync(session, cancellationToken);
        try
        {
            var keepAlive = new byte[1];
            while (await stream.ReadAsync(keepAlive, cancellationToken) > 0) { }
        }
        catch { }
        if (UdpSessions.TryRemove(session.SessionId, out var removed)) removed.Dispose();
    }

    private static async Task PumpLocalUdpAsync(RelayUdpSession session, CancellationToken cancellationToken)
    {
        try
        {
            while (!cancellationToken.IsCancellationRequested)
            {
                var received = await session.Udp.ReceiveAsync(cancellationToken);
                session.LocalClient ??= received.RemoteEndPoint;
                if (!TryParseSocksUdp(received.Buffer, out var host, out var port, out var payload)) continue;
                Interlocked.Add(ref session.BytesOut, payload.Length);
                var sent = await AndroidNodeTransport.SendRelayUdpAsync(session.ExitNodeId, session.RelayId,
                    session.SessionId, session.ClientNodeId, session.ExitNodeId, host, port, payload, cancellationToken);
                if (!sent.Success) break;
            }
        }
        catch (OperationCanceledException) { }
        catch (ObjectDisposedException) { }
    }

    private static async Task HandleUdpDataAsync(NodePacket packet, CancellationToken cancellationToken)
    {
        var payload = packet.BinaryPayload ?? System.Text.Encoding.UTF8.GetBytes(packet.Payload);
        if (packet.ExitNodeId == NodeState.LoadOrCreate().NodeId)
        {
            if (!RelayService.CanAcceptOpen(packet.RelayId, packet.ClientNodeId) ||
                packet.SessionId.Length == 0 || InvalidDestination(packet.DestinationPort)) return;
            var session = UdpSessions.GetOrAdd(packet.SessionId, sessionKey =>
            {
                var created = new RelayUdpSession
                {
                    SessionId = packet.SessionId, RelayId = packet.RelayId,
                    ClientNodeId = packet.ClientNodeId, ExitNodeId = packet.ExitNodeId,
                    Udp = new UdpClient(AddressFamily.InterNetwork), ExitSide = true
                };
                _ = PumpExitUdpAsync(created, CancellationToken.None);
                return created;
            });
            var addresses = await Dns.GetHostAddressesAsync(packet.DestinationHost, cancellationToken);
            var address = addresses.FirstOrDefault(item => item.AddressFamily == AddressFamily.InterNetwork);
            if (address is null) return;
            await session.Udp.SendAsync(payload, new IPEndPoint(address, packet.DestinationPort), cancellationToken);
            Interlocked.Add(ref session.BytesIn, payload.Length);
            return;
        }

        if (!UdpSessions.TryGetValue(packet.SessionId, out var client) || client.LocalClient is null) return;
        var framed = BuildSocksUdp(packet.DestinationHost, packet.DestinationPort, payload);
        await client.Udp.SendAsync(framed, client.LocalClient, cancellationToken);
        Interlocked.Add(ref client.BytesIn, payload.Length);
    }

    private static async Task PumpExitUdpAsync(RelayUdpSession session, CancellationToken cancellationToken)
    {
        try
        {
            while (!cancellationToken.IsCancellationRequested)
            {
                var received = await session.Udp.ReceiveAsync(cancellationToken);
                Interlocked.Add(ref session.BytesOut, received.Buffer.Length);
                await AndroidNodeTransport.SendRelayUdpAsync(session.ClientNodeId, session.RelayId,
                    session.SessionId, session.ClientNodeId, session.ExitNodeId,
                    received.RemoteEndPoint.Address.ToString(), received.RemoteEndPoint.Port,
                    received.Buffer, cancellationToken);
            }
        }
        catch { }
    }

    private static bool TryParseSocksUdp(byte[] data, out string host, out int port, out byte[] payload)
    {
        host = string.Empty; port = 0; payload = [];
        if (data.Length < 10 || data[0] != 0 || data[1] != 0 || data[2] != 0) return false;
        var offset = 4;
        switch (data[3])
        {
            case 1:
                if (data.Length < offset + 6) return false;
                host = new IPAddress(data.AsSpan(offset, 4)).ToString(); offset += 4; break;
            case 3:
                var length = data[offset++];
                if (data.Length < offset + length + 2) return false;
                host = System.Text.Encoding.UTF8.GetString(data, offset, length); offset += length; break;
            case 4:
                if (data.Length < offset + 18) return false;
                host = new IPAddress(data.AsSpan(offset, 16)).ToString(); offset += 16; break;
            default: return false;
        }
        port = data[offset] * 256 + data[offset + 1]; offset += 2;
        payload = data.AsSpan(offset).ToArray();
        return port > 0;
    }

    private static byte[] BuildSocksUdp(string host, int port, byte[] payload)
    {
        byte[] address;
        byte type;
        if (IPAddress.TryParse(host, out var ip))
        {
            address = ip.GetAddressBytes(); type = (byte)(address.Length == 4 ? 1 : 4);
        }
        else
        {
            var name = System.Text.Encoding.UTF8.GetBytes(host);
            address = new byte[name.Length + 1]; address[0] = (byte)name.Length; name.CopyTo(address, 1); type = 3;
        }
        var result = new byte[4 + address.Length + 2 + payload.Length];
        result[3] = type; address.CopyTo(result, 4);
        var offset = 4 + address.Length; result[offset] = (byte)(port >> 8); result[offset + 1] = (byte)port;
        payload.CopyTo(result, offset + 2); return result;
    }

    private static async Task HandleOpenAsync(NodePacket packet, CancellationToken cancellationToken)
    {
        if (!RelayService.CanAcceptOpen(packet.RelayId, packet.ClientNodeId) || packet.ExitNodeId != NodeState.LoadOrCreate().NodeId ||
            packet.SessionId.Length == 0 || InvalidDestination(packet.DestinationPort))
        {
            await AndroidNodeTransport.SendRelayTrafficReplyAsync(packet, "RELAY_OPEN_FAIL", null, "relay open rejected", cancellationToken);
            return;
        }
        try
        {
            var client = new TcpClient();
            using var timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
            timeout.CancelAfter(TimeSpan.FromSeconds(15));
            await client.ConnectAsync(packet.DestinationHost, packet.DestinationPort, timeout.Token);
            var session = new RelayTrafficSession
            {
                SessionId = packet.SessionId, RelayId = packet.RelayId, ClientNodeId = packet.ClientNodeId,
                ExitNodeId = packet.ExitNodeId, Host = packet.DestinationHost, Port = packet.DestinationPort,
                Client = client, ExitSide = true, OpenConfirmed = true
            };
            Sessions[session.SessionId] = session;
            await AndroidNodeTransport.SendRelayTrafficAsync(session, "RELAY_OPEN_OK", null, string.Empty, cancellationToken);
            _ = PumpToRelayAsync(session, cancellationToken);
        }
        catch (Exception ex)
        {
            await AndroidNodeTransport.SendRelayTrafficReplyAsync(packet, "RELAY_OPEN_FAIL", null, ex.Message, cancellationToken);
        }
    }

    private static async Task HandleOpenOkAsync(NodePacket packet, CancellationToken cancellationToken)
    {
        if (!Sessions.TryGetValue(packet.SessionId, out var session)) return;
        session.OpenConfirmed = true;
        await WriteLocalAsync(session, new byte[] { 5, 0, 0, 1, 0, 0, 0, 0, 0, 0 }, cancellationToken);
        _ = PumpToRelayAsync(session, cancellationToken);
    }

    private static async Task HandleDataAsync(NodePacket packet, CancellationToken cancellationToken)
    {
        if (!Sessions.TryGetValue(packet.SessionId, out var session)) return;
        var bytes = packet.BinaryPayload ?? System.Text.Encoding.UTF8.GetBytes(packet.Payload);
        await WriteLocalAsync(session, bytes, cancellationToken);
        Interlocked.Add(ref session.BytesIn, bytes.Length);
    }

    private static async Task PumpToRelayAsync(RelayTrafficSession session, CancellationToken cancellationToken)
    {
        var buffer = new byte[4096];
        try
        {
            var stream = session.Client.GetStream();
            while (!cancellationToken.IsCancellationRequested)
            {
                var read = await stream.ReadAsync(buffer, cancellationToken);
                if (read == 0) break;
                var bytes = buffer.AsSpan(0, read).ToArray();
                Interlocked.Add(ref session.BytesOut, read);
                var sent = await AndroidNodeTransport.SendRelayTrafficAsync(
                    session, "RELAY_DATA", bytes, string.Empty, cancellationToken);
                if (!sent.Success) break;
            }
        }
        catch { }
        await CloseSessionAsync(session.SessionId, true);
    }

    private static async Task WriteLocalAsync(RelayTrafficSession session, byte[] bytes, CancellationToken cancellationToken)
    {
        await session.WriteGate.WaitAsync(cancellationToken);
        try { await session.Client.GetStream().WriteAsync(bytes, cancellationToken); }
        finally { session.WriteGate.Release(); }
    }

    private static async Task CloseSessionAsync(string id, bool notify)
    {
        if (!Sessions.TryRemove(id, out var session)) return;
        if (notify)
            await AndroidNodeTransport.SendRelayTrafficAsync(session, "RELAY_CLOSE", null, string.Empty, CancellationToken.None);
        session.Dispose();
    }

    private static async Task<byte[]> ReadAsync(NetworkStream stream, int count, CancellationToken cancellationToken)
    {
        var bytes = new byte[count];
        await stream.ReadExactlyAsync(bytes, cancellationToken);
        return bytes;
    }

    private static bool InvalidDestination(int port) => port <= 0 || port > 65535 || port is 25 or 465 or 587;
}
