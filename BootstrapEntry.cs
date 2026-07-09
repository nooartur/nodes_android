namespace nodes_android;

internal sealed record BootstrapEntry(string NodeId, string Ip, int Port)
{
    public override string ToString()
    {
        return $"{NodeId} {Ip} {Port}";
    }

    public static bool TryParse(string line, out BootstrapEntry entry, out string error)
    {
        entry = new BootstrapEntry(string.Empty, string.Empty, 0);
        error = string.Empty;

        var parts = line.Split(' ', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
        string nodeId;
        string ip;
        string portText;

        if (parts.Length == 2 && TrySplitEndpoint(parts[1], out var splitIp, out var splitPort))
        {
            nodeId = parts[0];
            ip = splitIp;
            portText = splitPort;
        }
        else if (parts.Length == 3)
        {
            nodeId = parts[0];
            ip = parts[1];
            portText = parts[2];
        }
        else
        {
            error = "expected node_id ip port or node_id ip:port";
            return false;
        }

        if (!IsNodeId(nodeId))
        {
            error = "node_id must be 32 hex characters";
            return false;
        }

        if (!int.TryParse(portText, out var port) || port is <= 0 or > 65535)
        {
            error = "port must be 1..65535";
            return false;
        }

        entry = new BootstrapEntry(nodeId, ip, port);
        return true;
    }

    private static bool TrySplitEndpoint(string endpoint, out string ip, out string port)
    {
        ip = string.Empty;
        port = string.Empty;

        var index = endpoint.LastIndexOf(':');
        if (index <= 0 || index >= endpoint.Length - 1)
        {
            return false;
        }

        ip = endpoint[..index];
        port = endpoint[(index + 1)..];
        return true;
    }

    private static bool IsNodeId(string value)
    {
        return value.Length == 32 &&
               value.All(ch => ch is >= '0' and <= '9' or >= 'a' and <= 'f' or >= 'A' and <= 'F');
    }
}
