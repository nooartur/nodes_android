using System.Text;

namespace nodes_android;

internal sealed record PersistentTransaction(
    NodePacket Packet,
    long CreatedAt,
    long NextAttempt,
    int Attempts,
    bool ForceWeak);

internal static class PersistentTransactionQueue
{
    private const long LifetimeSeconds = 30L * 24 * 60 * 60;
    private static readonly object Gate = new();

    private static string QueuePath => Path.Combine(NodeState.GetStorageRoot(), "transactions");

    public static bool Enqueue(NodePacket packet, bool forceWeak = false)
    {
        if (!IsDurable(packet) || !IsSafeId(packet.Id)) return false;
        lock (Gate)
        {
            Directory.CreateDirectory(QueuePath);
            var path = PathFor(packet.Id);
            if (File.Exists(path)) return true;
            var now = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
            Write(path, new PersistentTransaction(packet, now, now, 0, forceWeak));
            return true;
        }
    }

    public static IReadOnlyList<PersistentTransaction> LoadDue(long now, int limit = 20) =>
        Load(item => item.NextAttempt <= now, limit, now);

    public static IReadOnlyList<PersistentTransaction> LoadTarget(string targetNodeId, int limit = 50)
    {
        var now = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
        return Load(item =>
            item.NextAttempt <= now &&
            item.Packet.To.Equals(targetNodeId, StringComparison.OrdinalIgnoreCase), limit, now);
    }

    public static IReadOnlyList<PersistentTransaction> ClaimDue(
        long now, string? targetNodeId = null, int limit = 20)
    {
        lock (Gate)
        {
            var due = LoadUnlocked(item =>
                    item.NextAttempt <= now &&
                    (targetNodeId is null ||
                     item.Packet.To.Equals(targetNodeId, StringComparison.OrdinalIgnoreCase)),
                limit, now);
            foreach (var item in due)
            {
                var attempts = item.Attempts + 1;
                var delay = Math.Min(3600L, 10L * attempts * attempts);
                Write(PathFor(item.Packet.Id), item with
                {
                    Attempts = attempts,
                    NextAttempt = now + delay
                });
            }
            return due;
        }
    }

    public static void MarkAttempt(string packetId)
    {
        if (!IsSafeId(packetId)) return;
        lock (Gate)
        {
            var path = PathFor(packetId);
            if (!TryRead(path, out var item)) return;
            var attempts = item.Attempts + 1;
            var delay = Math.Min(3600L, 10L * attempts * attempts);
            Write(path, item with
            {
                Attempts = attempts,
                NextAttempt = DateTimeOffset.UtcNow.ToUnixTimeSeconds() + delay
            });
        }
    }

    public static bool Complete(string packetId)
    {
        if (!IsSafeId(packetId)) return false;
        lock (Gate)
        {
            var path = PathFor(packetId);
            if (!File.Exists(path)) return false;
            File.Delete(path);
            return true;
        }
    }

    public static bool IsDurable(NodePacket packet)
    {
        if (packet.Category is "DATA" or "MAIL" or "PACKAGE") return true;
        if (packet.Category != "RELAY") return false;
        return string.IsNullOrEmpty(packet.SessionId) && packet.Type is
            ("RELAY_REQUEST" or "RELAY_APPROVE" or "RELAY_REJECT" or "RELAY_CANCEL" or "RELAY_CLOSE");
    }

    private static IReadOnlyList<PersistentTransaction> Load(
        Func<PersistentTransaction, bool> predicate, int limit, long now)
    {
        lock (Gate)
        {
            return LoadUnlocked(predicate, limit, now);
        }
    }

    private static IReadOnlyList<PersistentTransaction> LoadUnlocked(
        Func<PersistentTransaction, bool> predicate, int limit, long now)
    {
        if (!Directory.Exists(QueuePath)) return Array.Empty<PersistentTransaction>();
        var result = new List<PersistentTransaction>();
        foreach (var path in Directory.EnumerateFiles(QueuePath, "*.txn"))
        {
            if (!TryRead(path, out var item)) continue;
            if (now >= item.CreatedAt && now - item.CreatedAt >= LifetimeSeconds)
            {
                File.Delete(path);
                NodeState.AppendEvent($"TRANSACTION_EXPIRED id={item.Packet.Id} target={item.Packet.To}");
                continue;
            }
            if (predicate(item)) result.Add(item);
        }
        return result.OrderBy(item => item.NextAttempt).ThenBy(item => item.CreatedAt).Take(limit).ToList();
    }

    private static void Write(string path, PersistentTransaction item)
    {
        var wire = Convert.ToBase64String(NodePacketSerializer.SerializeBytes(item.Packet));
        var text = new StringBuilder()
            .Append("version=1\n")
            .Append("created_at=").Append(item.CreatedAt).Append('\n')
            .Append("next_attempt=").Append(item.NextAttempt).Append('\n')
            .Append("attempts=").Append(item.Attempts).Append('\n')
            .Append("force_weak=").Append(item.ForceWeak ? 1 : 0).Append('\n')
            .Append("payload=").Append(wire).Append('\n')
            .ToString();
        var temp = path + ".tmp";
        File.WriteAllText(temp, text, Encoding.UTF8);
        File.Move(temp, path, true);
    }

    private static bool TryRead(string path, out PersistentTransaction item)
    {
        item = null!;
        try
        {
            var values = File.ReadLines(path)
                .Select(line => line.Split('=', 2))
                .Where(parts => parts.Length == 2)
                .ToDictionary(parts => parts[0], parts => parts[1], StringComparer.Ordinal);
            if (!long.TryParse(values.GetValueOrDefault("created_at"), out var created) ||
                !long.TryParse(values.GetValueOrDefault("next_attempt"), out var next) ||
                !int.TryParse(values.GetValueOrDefault("attempts"), out var attempts) ||
                !values.TryGetValue("payload", out var payload)) return false;
            var packet = NodePacketSerializer.Deserialize(Convert.FromBase64String(payload));
            if (string.IsNullOrEmpty(packet.Id) || !IsDurable(packet)) return false;
            item = new PersistentTransaction(packet, created, next, attempts,
                values.GetValueOrDefault("force_weak") == "1");
            return true;
        }
        catch { return false; }
    }

    private static string PathFor(string packetId) => Path.Combine(QueuePath, packetId + ".txn");

    private static bool IsSafeId(string value) => value.Length is > 0 and <= 128 &&
        value.All(ch => char.IsAsciiLetterOrDigit(ch) || ch is '-' or '_');
}
