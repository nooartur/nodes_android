namespace nodes_android;

internal sealed class NodePacket
{
    public int Version { get; set; } = 2;
    public string Id { get; set; } = string.Empty;
    public string From { get; set; } = string.Empty;
    public string To { get; set; } = string.Empty;
    public string Category { get; set; } = string.Empty;
    public string Type { get; set; } = string.Empty;
    public ulong Timestamp { get; set; }
    public int Ttl { get; set; }
    public int Hops { get; set; }
    public int ListenPort { get; set; }
    public string Payload { get; set; } = string.Empty;
    public string ReplyTo { get; set; } = string.Empty;
    public string RelayId { get; set; } = string.Empty;
    public string ClientNodeId { get; set; } = string.Empty;
    public string ExitNodeId { get; set; } = string.Empty;
    public int HopCount { get; set; }
    public string Direction { get; set; } = string.Empty;
    public string SessionId { get; set; } = string.Empty;
    public string DestinationHost { get; set; } = string.Empty;
    public int DestinationPort { get; set; }
    public string Reason { get; set; } = string.Empty;
    public byte[]? BinaryPayload { get; set; }
}
