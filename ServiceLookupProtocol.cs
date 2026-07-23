using System.Net;

namespace nodes_android;

internal sealed record ServiceLookupRequest(
    string QueryId,
    string OriginNodeId,
    string Capability,
    long CreatedAt)
{
    public string Serialize() => string.Join("\n",
        $"query_id={QueryId}",
        $"origin={OriginNodeId}",
        $"capability={Capability}",
        $"created_at={CreatedAt}");
}

internal sealed record ServiceLookupResponse(
    string QueryId,
    string OriginNodeId,
    string ObserverNodeId,
    string Capability,
    bool Found,
    string ProviderNodeId,
    string Ip,
    int Port,
    long LastSeen)
{
    public string Serialize() => string.Join("\n",
        $"query_id={QueryId}",
        $"origin={OriginNodeId}",
        $"observer={ObserverNodeId}",
        $"capability={Capability}",
        $"found={(Found ? 1 : 0)}",
        $"provider={(Found ? ProviderNodeId : "-")}",
        $"ip={(Found ? Ip : "-")}",
        $"port={(Found ? Port : 0)}",
        $"last_seen={LastSeen}");
}

internal static class ServiceLookupProtocol
{
    public static bool IsValidCapability(string value)
    {
        if (value.Length is < 1 or > 64) return false;
        return value.All(ch => char.IsAsciiLetterOrDigit(ch) ||
            ch is '.' or '-' or '_' or ':' or '/');
    }

    public static bool TryParseRequest(string payload, out ServiceLookupRequest request)
    {
        request = null!;
        var fields = Fields(payload);
        if (!RequiredNode(fields, "origin", out var origin) ||
            !fields.TryGetValue("query_id", out var queryId) || queryId.Length is < 16 or > 160 ||
            !fields.TryGetValue("capability", out var capability) || !IsValidCapability(capability) ||
            !long.TryParse(Value(fields, "created_at"), out var createdAt) || createdAt <= 0)
            return false;
        request = new ServiceLookupRequest(queryId, origin, capability, createdAt);
        return true;
    }

    public static bool TryParseResponse(string payload, out ServiceLookupResponse response)
    {
        response = null!;
        var fields = Fields(payload);
        if (!RequiredNode(fields, "origin", out var origin) ||
            !RequiredNode(fields, "observer", out var observer) ||
            !fields.TryGetValue("query_id", out var queryId) || queryId.Length is < 16 or > 160 ||
            !fields.TryGetValue("capability", out var capability) || !IsValidCapability(capability) ||
            !int.TryParse(Value(fields, "found"), out var foundValue) || foundValue is < 0 or > 1 ||
            !long.TryParse(Value(fields, "last_seen"), out var lastSeen) || lastSeen < 0)
            return false;

        if (foundValue == 0)
        {
            response = new ServiceLookupResponse(queryId, origin, observer, capability,
                false, string.Empty, string.Empty, 0, lastSeen);
            return true;
        }

        if (!RequiredNode(fields, "provider", out var provider) ||
            !IPAddress.TryParse(Value(fields, "ip"), out _) ||
            !int.TryParse(Value(fields, "port"), out var port) || port is <= 0 or > 65535 ||
            lastSeen == 0)
            return false;
        response = new ServiceLookupResponse(queryId, origin, observer, capability,
            true, provider, Value(fields, "ip"), port, lastSeen);
        return true;
    }

    private static Dictionary<string, string> Fields(string payload)
    {
        var result = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (var raw in payload.Replace("\\n", "\n", StringComparison.Ordinal).Split('\n'))
        {
            var line = raw.Trim();
            var split = line.IndexOf('=');
            if (split > 0) result.TryAdd(line[..split], line[(split + 1)..].Trim());
        }
        return result;
    }

    private static string Value(IReadOnlyDictionary<string, string> fields, string key) =>
        fields.TryGetValue(key, out var value) ? value : string.Empty;

    private static bool RequiredNode(
        IReadOnlyDictionary<string, string> fields,
        string key,
        out string nodeId)
    {
        nodeId = Value(fields, key).ToLowerInvariant();
        return nodeId.Length == 32 && nodeId.All(Uri.IsHexDigit);
    }
}
