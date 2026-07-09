using System.Collections.Concurrent;
using System.Net;
using System.Net.NetworkInformation;
using System.Net.Sockets;

namespace nodes_android;

internal sealed record LanScanDevice(string Name, string Ip, IReadOnlyList<int> OpenPorts)
{
    public override string ToString() => $"{Name} {string.Join(' ', OpenPorts.Select(port => $"{Ip}:{port}"))}";
}

internal static class LanScannerService
{
    internal static readonly int[] KnownPorts =
    [
        22, 53, 80, 443, 445, 554, 631, 1883, 3000, 5000,
        8000, 8080, 8443, 9100, 40127, 40128, 40129, 40130, 40227, 40228
    ];

    public static async Task<IReadOnlyList<LanScanDevice>> ScanAsync(
        IProgress<(int Done, int Total)>? progress = null,
        CancellationToken cancellationToken = default)
    {
        var local = FindLocalIpv4() ?? throw new InvalidOperationException("Active IPv4 LAN is unavailable");
        var octets = local.GetAddressBytes();
        var results = new ConcurrentBag<LanScanDevice>();
        var completed = 0;
        var targets = Enumerable.Range(1, 254)
            .Select(last => new IPAddress([octets[0], octets[1], octets[2], (byte)last]))
            .Where(ip => !ip.Equals(local))
            .ToArray();

        await Parallel.ForEachAsync(targets, new ParallelOptions
        {
            MaxDegreeOfParallelism = 48,
            CancellationToken = cancellationToken
        }, async (ip, token) =>
        {
            var open = new List<int>();
            foreach (var port in KnownPorts)
                if (await IsOpenAsync(ip, port, token)) open.Add(port);

            if (open.Count > 0)
                results.Add(new LanScanDevice(await ResolveNameAsync(ip), ip.ToString(), open));
            progress?.Report((Interlocked.Increment(ref completed), targets.Length));
        });

        return results.OrderBy(item => IPAddress.Parse(item.Ip).GetAddressBytes(), ByteArrayComparer.Instance).ToList();
    }

    private static async Task<bool> IsOpenAsync(IPAddress ip, int port, CancellationToken cancellationToken)
    {
        using var client = new TcpClient(AddressFamily.InterNetwork);
        try
        {
            using var timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
            timeout.CancelAfter(250);
            await client.ConnectAsync(ip, port, timeout.Token);
            return true;
        }
        catch (Exception ex) when (ex is SocketException or OperationCanceledException) { return false; }
    }

    private static async Task<string> ResolveNameAsync(IPAddress ip)
    {
        try
        {
            var lookup = Dns.GetHostEntryAsync(ip);
            return (await lookup.WaitAsync(TimeSpan.FromMilliseconds(700))).HostName.TrimEnd('.');
        }
        catch { return ip.ToString(); }
    }

    private static IPAddress? FindLocalIpv4() => NetworkInterface.GetAllNetworkInterfaces()
        .Where(item => item.OperationalStatus == OperationalStatus.Up &&
                       item.NetworkInterfaceType is not NetworkInterfaceType.Loopback)
        .SelectMany(item => item.GetIPProperties().UnicastAddresses)
        .Select(item => item.Address)
        .Where(address => address.AddressFamily == AddressFamily.InterNetwork && IsPrivateLan(address))
        .OrderByDescending(address => address.GetAddressBytes()[0] == 192)
        .FirstOrDefault();

    private static bool IsPrivateLan(IPAddress address)
    {
        var bytes = address.GetAddressBytes();
        return bytes[0] == 10 || bytes[0] == 192 && bytes[1] == 168 ||
               bytes[0] == 172 && bytes[1] is >= 16 and <= 31;
    }

    private sealed class ByteArrayComparer : IComparer<byte[]>
    {
        public static readonly ByteArrayComparer Instance = new();
        public int Compare(byte[]? x, byte[]? y)
        {
            if (x is null || y is null) return 0;
            for (var i = 0; i < Math.Min(x.Length, y.Length); i++)
                if (x[i] != y[i]) return x[i].CompareTo(y[i]);
            return x.Length.CompareTo(y.Length);
        }
    }
}
