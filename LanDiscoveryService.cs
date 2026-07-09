using System.Collections.Concurrent;
using System.Net;
using System.Net.Sockets;
using System.Text;

namespace nodes_android;

internal static class LanDiscoveryService
{
    private const int DiscoveryPort = 40150;
    private static readonly ConcurrentDictionary<string, BootstrapEntry> Contacts =
        new(StringComparer.OrdinalIgnoreCase);
    private static readonly object Sync = new();
    private static CancellationTokenSource? lifetime;
    private static UdpClient? listener;
#if ANDROID
    private static Android.Net.Wifi.WifiManager.MulticastLock? multicastLock;
#endif

    public static BootstrapEntry? Find(string nodeId) =>
        Contacts.TryGetValue(nodeId, out var contact) ? contact : null;

    public static void Start(string localNodeId, int localPort)
    {
        Stop();
        if (localPort <= 0) return;

        lock (Sync)
        {
            lifetime = new CancellationTokenSource();
            try
            {
#if ANDROID
                var wifi = Android.App.Application.Context.GetSystemService(Android.Content.Context.WifiService)
                    as Android.Net.Wifi.WifiManager;
                multicastLock = wifi?.CreateMulticastLock("2p2-lan-discovery");
                multicastLock?.SetReferenceCounted(false);
                multicastLock?.Acquire();
#endif
                listener = new UdpClient(AddressFamily.InterNetwork);
                listener.Client.SetSocketOption(SocketOptionLevel.Socket, SocketOptionName.ReuseAddress, true);
                listener.Client.Bind(new IPEndPoint(IPAddress.Any, DiscoveryPort));
                listener.EnableBroadcast = true;
                _ = ListenAsync(listener, localNodeId, lifetime.Token);
                _ = BroadcastAsync(localNodeId, localPort, lifetime.Token);
                NodeState.AppendEvent($"LAN_DISCOVERY_START udp={DiscoveryPort}");
            }
            catch (Exception ex)
            {
                NodeState.AppendEvent($"LAN_DISCOVERY_FAIL {ex.GetType().Name}: {ex.Message}");
                Stop();
            }
        }
    }

    public static void Stop()
    {
        lock (Sync)
        {
            lifetime?.Cancel();
            listener?.Dispose();
            listener = null;
            lifetime?.Dispose();
            lifetime = null;
#if ANDROID
            if (multicastLock?.IsHeld == true) multicastLock.Release();
            multicastLock?.Dispose();
            multicastLock = null;
#endif
            Contacts.Clear();
        }
    }

    private static async Task ListenAsync(UdpClient udp, string localNodeId, CancellationToken cancellationToken)
    {
        while (!cancellationToken.IsCancellationRequested)
        {
            try
            {
                var result = await udp.ReceiveAsync(cancellationToken);
                var text = Encoding.ASCII.GetString(result.Buffer).Trim();
                var split = text.LastIndexOf(':');
                if (split <= 0 || !int.TryParse(text[(split + 1)..], out var port) || port is <= 0 or > 65535)
                    continue;
                var id = text[..split];
                if (id.Length != 32 || !id.All(Uri.IsHexDigit) ||
                    id.Equals(localNodeId, StringComparison.OrdinalIgnoreCase)) continue;

                var ip = result.RemoteEndPoint.Address.MapToIPv4().ToString();
                var contact = new BootstrapEntry(id, ip, port);
                var changed = !Contacts.TryGetValue(id, out var previous) || previous != contact;
                Contacts[id] = contact;
                if (changed)
                {
                    NodeState.AppendEvent($"LAN_PEER {id} {ip}:{port}");
                }
                AndroidNodeTransport.ObserveLanPeer(contact);
            }
            catch (OperationCanceledException) { return; }
            catch (ObjectDisposedException) { return; }
            catch (Exception ex)
            {
                NodeState.AppendEvent($"LAN_DISCOVERY_RX_FAIL {ex.GetType().Name}: {ex.Message}");
                await Task.Delay(1000, cancellationToken);
            }
        }
    }

    private static async Task BroadcastAsync(string nodeId, int port, CancellationToken cancellationToken)
    {
        using var udp = new UdpClient(AddressFamily.InterNetwork) { EnableBroadcast = true };
        var payload = Encoding.ASCII.GetBytes($"{nodeId}:{port}");
        var endpoint = new IPEndPoint(IPAddress.Broadcast, DiscoveryPort);
        while (!cancellationToken.IsCancellationRequested)
        {
            try { await udp.SendAsync(payload, endpoint, cancellationToken); }
            catch (OperationCanceledException) { return; }
            catch (Exception ex) { NodeState.AppendEvent($"LAN_DISCOVERY_TX_FAIL {ex.GetType().Name}: {ex.Message}"); }
            await Task.Delay(TimeSpan.FromSeconds(5), cancellationToken);
        }
    }
}
