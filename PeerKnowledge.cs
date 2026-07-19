using System.Net;

namespace nodes_android;

internal sealed class SoftPeerRecord
{
    public required BootstrapEntry Peer { get; init; }
    public long FirstSeenTime { get; set; }
    public long LastSeenTime { get; set; }
    public long Mentions { get; set; }
    public long Failures { get; set; }
    public List<string> Sources { get; } = new();

    public override string ToString() =>
        $"{Peer.NodeId} {Peer.Ip} {Peer.Port} {FirstSeenTime} {LastSeenTime} " +
        $"{Mentions} {Failures} {PeerKnowledge.FormatSources(Sources)}";
}

internal sealed class HardPeerRecord
{
    public required BootstrapEntry Peer { get; init; }
    public long FirstSeenTime { get; set; }
    public long LastSeenTime { get; set; }
    public long Successes { get; set; }
    public long Failures { get; set; }
    public long LastFailureTime { get; set; }
    public List<string> Sources { get; } = new();

    public override string ToString() =>
        $"{Peer.NodeId} {Peer.Ip} {Peer.Port} {FirstSeenTime} {LastSeenTime} " +
        $"{Successes} {Failures} {LastFailureTime} {PeerKnowledge.FormatSources(Sources)}";
}

internal static class PeerKnowledge
{
    public static string EndpointKey(BootstrapEntry peer) =>
        $"{peer.NodeId}\n{peer.Ip}\n{peer.Port}";

    public static bool SameEndpoint(BootstrapEntry left, BootstrapEntry right) =>
        left.NodeId.Equals(right.NodeId, StringComparison.OrdinalIgnoreCase) &&
        left.Ip.Equals(right.Ip, StringComparison.OrdinalIgnoreCase) &&
        left.Port == right.Port;

    public static bool IsValid(BootstrapEntry peer) =>
        peer.NodeId.Length == 32 && peer.NodeId.All(Uri.IsHexDigit) &&
        IPAddress.TryParse(peer.Ip, out _) && peer.Port is > 0 and <= 65535;

    public static void RememberSource(List<string> sources, string sourceNodeId)
    {
        if (sourceNodeId.Length != 32 || !sourceNodeId.All(Uri.IsHexDigit)) return;
        sources.RemoveAll(value => value.Equals(sourceNodeId, StringComparison.OrdinalIgnoreCase));
        sources.Insert(0, sourceNodeId);
        if (sources.Count > 7) sources.RemoveRange(7, sources.Count - 7);
    }

    public static string FormatSources(IEnumerable<string> sources)
    {
        var values = sources.Take(7).ToArray();
        return values.Length == 0 ? "-" : string.Join(',', values);
    }

    public static List<SoftPeerRecord> LoadSoft(string path)
    {
        if (!File.Exists(path)) return new List<SoftPeerRecord>();
        return File.ReadLines(path)
            .Select(TryParseSoft)
            .Where(record => record is not null)
            .Cast<SoftPeerRecord>()
            .ToList();
    }

    public static List<HardPeerRecord> LoadHard(string path)
    {
        if (!File.Exists(path)) return new List<HardPeerRecord>();
        return File.ReadLines(path)
            .Select(TryParseHard)
            .Where(record => record is not null)
            .Cast<HardPeerRecord>()
            .ToList();
    }

    public static void SaveSoft(string path, IEnumerable<SoftPeerRecord> records)
    {
        var temp = path + ".tmp";
        File.WriteAllLines(temp, records
            .OrderBy(record => record.Peer.NodeId, StringComparer.OrdinalIgnoreCase)
            .ThenBy(record => record.Peer.Ip, StringComparer.OrdinalIgnoreCase)
            .ThenBy(record => record.Peer.Port)
            .Select(record => record.ToString()));
        File.Move(temp, path, true);
    }

    public static void SaveHard(string path, IEnumerable<HardPeerRecord> records)
    {
        var temp = path + ".tmp";
        File.WriteAllLines(temp, records
            .OrderBy(record => record.Peer.NodeId, StringComparer.OrdinalIgnoreCase)
            .Select(record => record.ToString()));
        File.Move(temp, path, true);
    }

    private static SoftPeerRecord? TryParseSoft(string line)
    {
        var parts = line.Split(' ', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
        if (parts.Length != 8 || !TryPeer(parts, out var peer) ||
            !long.TryParse(parts[3], out var firstSeen) || firstSeen <= 0 ||
            !long.TryParse(parts[4], out var lastSeen) || lastSeen <= 0 ||
            !long.TryParse(parts[5], out var mentions) || mentions < 0 ||
            !long.TryParse(parts[6], out var failures) || failures < 0)
            return null;

        var record = new SoftPeerRecord
        {
            Peer = peer,
            FirstSeenTime = firstSeen,
            LastSeenTime = lastSeen,
            Mentions = mentions,
            Failures = failures
        };
        ReadSources(parts[7], record.Sources);
        return record;
    }

    private static HardPeerRecord? TryParseHard(string line)
    {
        var parts = line.Split(' ', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
        if (parts.Length != 9 || !TryPeer(parts, out var peer) ||
            !long.TryParse(parts[3], out var firstSeen) || firstSeen <= 0 ||
            !long.TryParse(parts[4], out var lastSeen) || lastSeen < 0 ||
            !long.TryParse(parts[5], out var successes) || successes < 0 ||
            !long.TryParse(parts[6], out var failures) || failures < 0 ||
            !long.TryParse(parts[7], out var lastFailure) || lastFailure < 0)
            return null;

        var record = new HardPeerRecord
        {
            Peer = peer,
            FirstSeenTime = firstSeen,
            LastSeenTime = lastSeen,
            Successes = successes,
            Failures = failures,
            LastFailureTime = lastFailure
        };
        ReadSources(parts[8], record.Sources);
        return record;
    }

    private static bool TryPeer(string[] parts, out BootstrapEntry peer)
    {
        peer = new BootstrapEntry(parts[0], parts[1], 0);
        if (!int.TryParse(parts[2], out var port)) return false;
        peer = new BootstrapEntry(parts[0], parts[1], port);
        return IsValid(peer);
    }

    private static void ReadSources(string text, List<string> destination)
    {
        if (text == "-") return;
        foreach (var source in text.Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries))
        {
            if (source.Length == 32 && source.All(Uri.IsHexDigit) &&
                !destination.Contains(source, StringComparer.OrdinalIgnoreCase))
                destination.Add(source);
            if (destination.Count == 7) break;
        }
    }
}
