namespace nodes_android;

internal sealed record PunchRequest(
    string PunchId, string OriginNodeId, string TargetNodeId,
    string OriginIp, int OriginPort, string OriginTicket, long CreatedAt)
{
    public string Serialize() => string.Join("\n",
        $"punch_id={PunchId}", $"origin={OriginNodeId}", $"target={TargetNodeId}",
        $"origin_ip={OriginIp}", $"origin_port={OriginPort}",
        $"origin_ticket={OriginTicket}", $"created_at={CreatedAt}");
}

internal sealed record PunchReady(
    string PunchId, string OriginNodeId, string TargetNodeId,
    string TargetIp, int TargetPort, string TargetTicket, long CreatedAt)
{
    public string Serialize() => string.Join("\n",
        $"punch_id={PunchId}", $"origin={OriginNodeId}", $"target={TargetNodeId}",
        $"target_ip={TargetIp}", $"target_port={TargetPort}",
        $"target_ticket={TargetTicket}", $"created_at={CreatedAt}");
}

internal static class PunchProtocol
{
    public static bool TryParseRequest(string payload, out PunchRequest request)
    {
        request = null!;
        var fields = Fields(payload);
        if (!Token(fields, "punch_id", out var id) || !Node(fields, "origin", out var origin) ||
            !Node(fields, "target", out var target) || !Ip(fields, "origin_ip", out var ip) ||
            !Port(fields, "origin_port", out var port) || !Token(fields, "origin_ticket", out var ticket) ||
            !long.TryParse(Value(fields, "created_at"), out var created) || created <= 0) return false;
        request = new PunchRequest(id, origin, target, ip, port, ticket, created);
        return true;
    }

    public static bool TryParseReady(string payload, out PunchReady ready)
    {
        ready = null!;
        var fields = Fields(payload);
        if (!Token(fields, "punch_id", out var id) || !Node(fields, "origin", out var origin) ||
            !Node(fields, "target", out var target) || !Ip(fields, "target_ip", out var ip) ||
            !Port(fields, "target_port", out var port) || !Token(fields, "target_ticket", out var ticket) ||
            !long.TryParse(Value(fields, "created_at"), out var created) || created <= 0) return false;
        ready = new PunchReady(id, origin, target, ip, port, ticket, created);
        return true;
    }

    private static Dictionary<string, string> Fields(string payload) => payload
        .Replace("\\n", "\n", StringComparison.Ordinal).Split('\n')
        .Select(line => line.Trim()).Where(line => line.Contains('='))
        .Select(line => line.Split('=', 2))
        .GroupBy(parts => parts[0], StringComparer.Ordinal)
        .ToDictionary(group => group.Key, group => group.First()[1], StringComparer.Ordinal);

    private static string Value(IReadOnlyDictionary<string, string> fields, string key) =>
        fields.TryGetValue(key, out var value) ? value : string.Empty;
    private static bool Token(IReadOnlyDictionary<string, string> fields, string key, out string value)
    { value = Value(fields, key); return value.Length is >= 16 and <= 160; }
    private static bool Node(IReadOnlyDictionary<string, string> fields, string key, out string value)
    { value = Value(fields, key).ToLowerInvariant(); return value.Length == 32 && value.All(Uri.IsHexDigit); }
    private static bool Ip(IReadOnlyDictionary<string, string> fields, string key, out string value)
    { value = Value(fields, key); return System.Net.IPAddress.TryParse(value, out _); }
    private static bool Port(IReadOnlyDictionary<string, string> fields, string key, out int value) =>
        int.TryParse(Value(fields, key), out value) && value is > 0 and <= 65535;
}

internal sealed record PunchReversePath(string PreviousHopNodeId, long ExpiresAt);
