namespace nodes_android;

internal sealed record LookupCandidate(
    BootstrapEntry Endpoint,
    long LastSeen,
    bool Live,
    string Source);

internal sealed record LookupRequest(
    string QueryId,
    string OriginNodeId,
    string TargetNodeId,
    string Purpose,
    int Forwarded,
    int ForwardLimit,
    long CreatedAt)
{
    public string Serialize() => string.Join("\n",
        $"query_id={QueryId}",
        $"origin={OriginNodeId}",
        $"target={TargetNodeId}",
        $"purpose={Purpose}",
        $"forwarded={Forwarded}",
        $"forward_limit={ForwardLimit}",
        $"created_at={CreatedAt}");

    public LookupRequest ForwardedOnce() => this with { Forwarded = Forwarded + 1 };
}

internal sealed record LookupResponse(
    string QueryId,
    string OriginNodeId,
    string TargetNodeId,
    string ObserverNodeId,
    bool Found,
    string Ip,
    int Port,
    long LastSeen,
    bool Live,
    string Source)
{
    // Locally derived by the lookup origin from the immediate packet sender.
    // It is deliberately absent from the wire payload and must never be trusted from a remote node.
    public string ReceivedViaNodeId { get; init; } = string.Empty;

    public string Serialize() => string.Join("\n",
        $"query_id={QueryId}",
        $"origin={OriginNodeId}",
        $"target={TargetNodeId}",
        $"observer={ObserverNodeId}",
        $"found={(Found ? 1 : 0)}",
        $"ip={(Found ? Ip : "-")}",
        $"port={(Found ? Port : 0)}",
        $"last_seen={LastSeen}",
        $"live={(Live ? 1 : 0)}",
        $"source={Source}");

    public string ResultKey => $"{ObserverNodeId}\n{ReceivedViaNodeId}\n{Ip}\n{Port}\n{Source}";
}

internal sealed record ResolveRequest(
    string ResolveId,
    string QueryId,
    string OriginNodeId,
    string TargetNodeId,
    string ObserverNodeId,
    string Ip,
    int Port,
    string Source,
    long CreatedAt)
{
    public string Serialize() => string.Join("\n",
        $"resolve_id={ResolveId}",
        $"query_id={QueryId}",
        $"origin={OriginNodeId}",
        $"target={TargetNodeId}",
        $"observer={ObserverNodeId}",
        $"ip={Ip}",
        $"port={Port}",
        $"source={Source}",
        $"created_at={CreatedAt}");

    public string ForwardKey => LookupProtocol.ForwardKey(QueryId, ObserverNodeId, Ip, Port, Source);
}

internal sealed record ResolveResponse(
    string ResolveId,
    string OriginNodeId,
    string TargetNodeId,
    bool Success,
    string Reason)
{
    public string Serialize() => string.Join("\n",
        $"resolve_id={ResolveId}",
        $"origin={OriginNodeId}",
        $"target={TargetNodeId}",
        $"success={(Success ? 1 : 0)}",
        $"reason={Reason}");
}

internal static class LookupProtocol
{
    public static string ForwardKey(string queryId, string observer, string ip, int port, string source) =>
        $"{queryId}\n{observer}\n{ip}\n{port}\n{source}";

    public static bool TryParseRequest(string payload, out LookupRequest request)
    {
        request = null!;
        var fields = Fields(payload);
        if (!RequiredNode(fields, "origin", out var origin) ||
            !RequiredNode(fields, "target", out var target) ||
            !fields.TryGetValue("query_id", out var queryId) || queryId.Length is < 16 or > 160 ||
            !int.TryParse(Value(fields, "forwarded"), out var forwarded) || forwarded < 0 || forwarded > 8 ||
            !int.TryParse(Value(fields, "forward_limit"), out var limit) || limit < 0 || limit > 8 ||
            !long.TryParse(Value(fields, "created_at"), out var created) || created <= 0)
            return false;
        var purpose = Value(fields, "purpose");
        if (purpose.Length == 0 || purpose.Length > 64) return false;
        request = new LookupRequest(queryId, origin, target, purpose, forwarded, limit, created);
        return true;
    }

    public static bool TryParseResponse(string payload, out LookupResponse response)
    {
        response = null!;
        var fields = Fields(payload);
        if (!RequiredNode(fields, "origin", out var origin) ||
            !RequiredNode(fields, "target", out var target) ||
            !RequiredNode(fields, "observer", out var observer) ||
            !fields.TryGetValue("query_id", out var queryId) || queryId.Length is < 16 or > 160 ||
            !int.TryParse(Value(fields, "found"), out var foundValue) || foundValue is < 0 or > 1 ||
            !int.TryParse(Value(fields, "live"), out var liveValue) || liveValue is < 0 or > 1 ||
            !long.TryParse(Value(fields, "last_seen"), out var lastSeen) || lastSeen < 0)
            return false;
        var found = foundValue == 1;
        var ip = Value(fields, "ip");
        if (!int.TryParse(Value(fields, "port"), out var port)) return false;
        if (found && (!System.Net.IPAddress.TryParse(ip, out _) || port is <= 0 or > 65535)) return false;
        var source = Value(fields, "source");
        if (source.Length == 0 || source.Length > 32) return false;
        response = new LookupResponse(queryId, origin, target, observer, found,
            found ? ip : string.Empty, found ? port : 0, lastSeen, liveValue == 1, source);
        return true;
    }

    public static bool TryParseResolveRequest(string payload, out ResolveRequest request)
    {
        request = null!;
        var fields = Fields(payload);
        if (!RequiredNode(fields, "origin", out var origin) ||
            !RequiredNode(fields, "target", out var target) ||
            !RequiredNode(fields, "observer", out var observer) ||
            !ValidToken(Value(fields, "resolve_id")) || !ValidToken(Value(fields, "query_id")) ||
            !System.Net.IPAddress.TryParse(Value(fields, "ip"), out _) ||
            !int.TryParse(Value(fields, "port"), out var port) || port is <= 0 or > 65535 ||
            !long.TryParse(Value(fields, "created_at"), out var created) || created <= 0)
            return false;
        var source = Value(fields, "source");
        if (source is not ("runtime" or "bootstrap" or "peer")) return false;
        request = new ResolveRequest(Value(fields, "resolve_id"), Value(fields, "query_id"), origin,
            target, observer, Value(fields, "ip"), port, source, created);
        return true;
    }

    public static bool TryParseResolveResponse(string payload, out ResolveResponse response)
    {
        response = null!;
        var fields = Fields(payload);
        if (!RequiredNode(fields, "origin", out var origin) ||
            !RequiredNode(fields, "target", out var target) ||
            !ValidToken(Value(fields, "resolve_id")) ||
            !int.TryParse(Value(fields, "success"), out var success) || success is < 0 or > 1)
            return false;
        var reason = Value(fields, "reason");
        if (reason.Length > 96) return false;
        response = new ResolveResponse(Value(fields, "resolve_id"), origin, target, success == 1, reason);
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

    private static bool ValidToken(string value) => value.Length is >= 16 and <= 160;

    private static bool RequiredNode(IReadOnlyDictionary<string, string> fields, string key, out string nodeId)
    {
        nodeId = Value(fields, key).ToLowerInvariant();
        return nodeId.Length == 32 && nodeId.All(Uri.IsHexDigit);
    }
}
