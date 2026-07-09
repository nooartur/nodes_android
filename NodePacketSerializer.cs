using System.Text;

namespace nodes_android;

internal static class NodePacketSerializer
{
    public static string Serialize(NodePacket packet)
    {
        return Encoding.UTF8.GetString(SerializeBytes(packet));
    }

    public static byte[] SerializeBytes(NodePacket packet)
    {
        var payload = packet.BinaryPayload ?? Encoding.UTF8.GetBytes(packet.Payload);
        var payloadSize = payload.Length;
        var text = new StringBuilder();

        text.Append("version:").Append(packet.Version).Append('\n');
        text.Append("id:").Append(packet.Id).Append('\n');
        text.Append("from:").Append(packet.From).Append('\n');
        text.Append("to:").Append(packet.To).Append('\n');
        text.Append("category:").Append(packet.Category).Append('\n');
        text.Append("type:").Append(packet.Type).Append('\n');
        text.Append("timestamp:").Append(packet.Timestamp).Append('\n');
        text.Append("ttl:").Append(packet.Ttl).Append('\n');
        text.Append("hops:").Append(packet.Hops).Append('\n');
        text.Append("listen_port:").Append(packet.ListenPort).Append('\n');
        text.Append("reply_to:").Append(packet.ReplyTo).Append('\n');
        text.Append("relay_id:").Append(packet.RelayId).Append('\n');
        text.Append("client_node_id:").Append(packet.ClientNodeId).Append('\n');
        text.Append("exit_node_id:").Append(packet.ExitNodeId).Append('\n');
        text.Append("hop_count:").Append(packet.HopCount).Append('\n');
        text.Append("direction:").Append(packet.Direction).Append('\n');
        text.Append("session_id:").Append(packet.SessionId).Append('\n');
        text.Append("destination_host:").Append(packet.DestinationHost).Append('\n');
        text.Append("destination_port:").Append(packet.DestinationPort).Append('\n');
        text.Append("reason:").Append(packet.Reason).Append('\n');
        text.Append("payload_size:").Append(payloadSize).Append('\n');
        text.Append('\n');
        var header = Encoding.UTF8.GetBytes(text.ToString());
        var result = new byte[header.Length + payload.Length];
        header.CopyTo(result, 0);
        payload.CopyTo(result, header.Length);
        return result;
    }

    public static NodePacket Deserialize(string data)
    {
        var packet = new NodePacket();
        var split = data.IndexOf("\n\n", StringComparison.Ordinal);
        if (split < 0)
        {
            return packet;
        }

        var header = data[..split];
        var body = data[(split + 2)..];
        var values = new Dictionary<string, string>(StringComparer.Ordinal);

        foreach (var line in header.Split('\n'))
        {
            var index = line.IndexOf(':');
            if (index <= 0)
            {
                continue;
            }

            values[line[..index]] = line[(index + 1)..];
        }

        packet.Version = ReadInt(values, "version");
        packet.Id = Read(values, "id");
        packet.From = Read(values, "from");
        packet.To = Read(values, "to");
        packet.Category = Read(values, "category");
        packet.Type = Read(values, "type");
        packet.Timestamp = ReadUlong(values, "timestamp");
        packet.Ttl = ReadInt(values, "ttl");
        packet.Hops = ReadInt(values, "hops");
        packet.ListenPort = ReadInt(values, "listen_port");
        packet.ReplyTo = Read(values, "reply_to");
        packet.RelayId = Read(values, "relay_id");
        packet.ClientNodeId = Read(values, "client_node_id");
        packet.ExitNodeId = Read(values, "exit_node_id");
        packet.HopCount = ReadInt(values, "hop_count");
        packet.Direction = Read(values, "direction");
        packet.SessionId = Read(values, "session_id");
        packet.DestinationHost = Read(values, "destination_host");
        packet.DestinationPort = ReadInt(values, "destination_port");
        packet.Reason = Read(values, "reason");
        packet.Payload = body;

        return packet;
    }

    public static NodePacket Deserialize(byte[] data)
    {
        var split = -1;
        for (var i = 0; i + 1 < data.Length; i++)
        {
            if (data[i] == (byte)'\n' && data[i + 1] == (byte)'\n') { split = i; break; }
        }
        if (split < 0) return new NodePacket();
        var header = Encoding.UTF8.GetString(data, 0, split);
        var packet = Deserialize(header + "\n\n");
        var bodyOffset = split + 2;
        var body = data.AsSpan(bodyOffset).ToArray();
        if (packet.Category == "RELAY" && packet.Type is "RELAY_DATA" or "RELAY_UDP_DATA")
            packet.BinaryPayload = body;
        else
            packet.Payload = Encoding.UTF8.GetString(body);
        return packet;
    }

    private static string Read(IReadOnlyDictionary<string, string> values, string key)
    {
        return values.TryGetValue(key, out var value) ? value : string.Empty;
    }

    private static int ReadInt(IReadOnlyDictionary<string, string> values, string key)
    {
        return int.TryParse(Read(values, key), out var value) ? value : 0;
    }

    private static ulong ReadUlong(IReadOnlyDictionary<string, string> values, string key)
    {
        return ulong.TryParse(Read(values, key), out var value) ? value : 0;
    }
}
