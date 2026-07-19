namespace nodes_android;

internal sealed record AutoRelayOpen(
    string CircuitId, string OriginNodeId, string TargetNodeId, long CreatedAt)
{
    public string Serialize() => string.Join("\n",
        $"circuit_id={CircuitId}", $"origin={OriginNodeId}",
        $"target={TargetNodeId}", $"created_at={CreatedAt}");
}

internal static class AutoRelayProtocol
{
    public const string Open = "AUTO_RELAY_OPEN";
    public const string OpenOk = "AUTO_RELAY_OPEN_OK";
    public const string Data = "AUTO_RELAY_DATA";
    public const string Close = "AUTO_RELAY_CLOSE";

    public static bool TryParse(string payload, out AutoRelayOpen value)
    {
        value = null!;
        var fields = payload.Replace("\\n", "\n", StringComparison.Ordinal)
            .Split('\n').Select(line => line.Split('=', 2))
            .Where(parts => parts.Length == 2)
            .GroupBy(parts => parts[0], StringComparer.Ordinal)
            .ToDictionary(group => group.Key, group => group.First()[1], StringComparer.Ordinal);
        var id = Get(fields, "circuit_id");
        var origin = Get(fields, "origin").ToLowerInvariant();
        var target = Get(fields, "target").ToLowerInvariant();
        if (id.Length is < 16 or > 160 || !ValidNode(origin) || !ValidNode(target) ||
            !long.TryParse(Get(fields, "created_at"), out var created) || created <= 0) return false;
        value = new AutoRelayOpen(id, origin, target, created);
        return true;
    }

    private static string Get(IReadOnlyDictionary<string, string> fields, string key) =>
        fields.TryGetValue(key, out var value) ? value : string.Empty;
    private static bool ValidNode(string value) => value.Length == 32 && value.All(Uri.IsHexDigit);
}

internal sealed class AutoRelayCircuit(
    string circuitId, string originNodeId, string targetNodeId,
    string? previousHopNodeId, string? nextHopNodeId)
{
    public string CircuitId { get; } = circuitId;
    public string OriginNodeId { get; } = originNodeId;
    public string TargetNodeId { get; } = targetNodeId;
    public string? PreviousHopNodeId { get; } = previousHopNodeId;
    public string? NextHopNodeId { get; } = nextHopNodeId;
    public bool Active { get; set; }
    public long LastUsed { get; set; } = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
}
