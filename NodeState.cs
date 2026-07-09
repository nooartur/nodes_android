using System.Security.Cryptography;
using System.Text;

namespace nodes_android;

internal sealed record NodeState(
    string NodeId,
    string LogPath,
    string DebugLogPath,
    string BootstrapText,
    string PeersText,
    string EventsText,
    string DebugEventsText)
{
    private const int EvidenceMedium = 2;
    private const long NormalLogLimit = 10 * 1024 * 1024;
    private const long DebugLogLimit = 2 * 1024 * 1024;
    private static readonly object FileLock = new();
    private static readonly HashSet<string> StartLogged = new(StringComparer.OrdinalIgnoreCase);
    private static readonly Dictionary<string, DateTimeOffset> LastDebugEntry = new(StringComparer.Ordinal);
    private static readonly HashSet<string> HighVolumeActions = new(StringComparer.Ordinal)
    {
        "ACK_SEND", "ACK_RECV", "RETRY", "DROP", "SEND", "DELIVER", "RECV", "SEND_PEERS",
        "RELAY_RELAY_DATA", "RELAY_RELAY_UDP_DATA", "RELAY_DATA_REJECT"
    };
    private static readonly HashSet<string> UserActions = new(StringComparer.Ordinal)
    {
        "START", "SHUTDOWN", "PORT", "ERROR", "BOOTSTRAP", "MESSAGE", "MESSAGE_SENT",
        "MAIL", "MAIL_SENT", "MAIL_RECEIVED", "RELAY", "RELAY_START", "RELAY_STOP"
    };

    public static NodeState LoadOrCreate()
    {
        lock (FileLock)
        {
            var root = GetStorageRoot();
            var nodeId = LoadOrCreateNodeId(Path.Combine(root, "identity.dat"));
            var logPath = Path.Combine(root, $"{nodeId}.log");
            var debugLogPath = Path.Combine(root, $"{nodeId}.debug.log");
            EnsureLogs(logPath, debugLogPath);

            var bootstrapText = ReadFileOrEmpty(Path.Combine(root, "bootstrap.dat"));
            PruneReservedContacts(nodeId, bootstrapText);

            var contacts = new StringBuilder();
            AppendContactFile(contacts, "bootstrap.dat", bootstrapText);
            AppendContactFile(contacts, "peers.dat", ReadFileOrEmpty(Path.Combine(root, "peers.dat")));
            AppendContactFile(contacts, "softpeers.dat", ReadFileOrEmpty(Path.Combine(root, "softpeers.dat")));

            return new NodeState(
                nodeId,
                logPath,
                debugLogPath,
                bootstrapText,
                contacts.ToString().TrimEnd(),
                ReadTail(logPath, 60),
                ReadTail(debugLogPath, 60));
        }
    }

    public static SaveResult SaveBootstrap(string text)
    {
        var normalized = NormalizeLines(text);
        var validation = ValidateContacts(normalized);
        var state = LoadOrCreate();

        if (!validation.Success)
        {
            AppendEvent("BOOTSTRAP_SAVE_FAIL " + validation.Message);
            return validation;
        }

        lock (FileLock)
        {
            File.WriteAllText(Path.Combine(GetStorageRoot(), "bootstrap.dat"), normalized);
            PruneReservedContacts(state.NodeId, normalized);
        }

        AppendEvent("BOOTSTRAP_SAVE " + (string.IsNullOrWhiteSpace(normalized)
            ? "empty"
            : normalized.Replace(Environment.NewLine, " | ")));
        return new SaveResult(true, "bootstrap.dat saved");
    }

    public static IReadOnlyList<BootstrapEntry> LoadBootstraps()
    {
        return LoadContacts("bootstrap.dat");
    }

    public static IReadOnlyList<BootstrapEntry> LoadPeers()
    {
        var state = LoadOrCreate();
        var bootstrapIds = LoadBootstraps().Select(item => item.NodeId).ToHashSet(StringComparer.OrdinalIgnoreCase);
        return LoadContacts("peers.dat")
            .Where(item => item.NodeId != state.NodeId && !bootstrapIds.Contains(item.NodeId))
            .ToList();
    }

    public static int SoftPeerCount => CountNonEmptyLines(Path.Combine(GetStorageRoot(), "softpeers.dat"));

    public static IReadOnlyList<KnownContact> LoadKnownContacts()
    {
        var state = LoadOrCreate();
        var ids = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var contact in LoadBootstraps().Concat(LoadPeers())) ids.Add(contact.NodeId);
        var softPath = Path.Combine(GetStorageRoot(), "softpeers.dat");
        if (File.Exists(softPath))
        {
            foreach (var line in File.ReadAllLines(softPath))
            {
                var id = line.Split(' ', StringSplitOptions.RemoveEmptyEntries).FirstOrDefault();
                if (id?.Length == 32 && id.All(Uri.IsHexDigit)) ids.Add(id);
            }
        }
        foreach (var id in AndroidNodeTransport.RuntimeNodeIds) ids.Add(id);
        ids.Remove(state.NodeId);
        var online = AndroidNodeTransport.RuntimeNodeIds.ToHashSet(StringComparer.OrdinalIgnoreCase);
        return ids.OrderBy(id => id, StringComparer.Ordinal)
            .Select(id => new KnownContact(id, online.Contains(id))).ToList();
    }

    public static string LoadChatHistory(int count = 40)
    {
        var state = LoadOrCreate();
        var lines = File.ReadLines(state.LogPath)
            .Where(line => line.Contains(" MESSAGE ", StringComparison.Ordinal) ||
                           line.Contains(" MESSAGE_SENT ", StringComparison.Ordinal))
            .TakeLast(count)
            .ToArray();
        return lines.Length == 0 ? "No messages" : string.Join(Environment.NewLine, lines);
    }

    public static SavePeersResult SaveSuggestedPeers(string payload, int hops = 1)
    {
        lock (FileLock)
        {
            var parsed = 0;
            var added = 0;
            var state = LoadOrCreate();
            var bootstrapIds = LoadBootstraps().Select(item => item.NodeId).ToHashSet(StringComparer.OrdinalIgnoreCase);

            foreach (var rawLine in NormalizePacketText(payload).Split('\n'))
            {
                var line = rawLine.Trim();
                if (line.Length == 0 || line.StartsWith("capabilities=", StringComparison.Ordinal))
                {
                    continue;
                }

                if (!BootstrapEntry.TryParse(line, out var peer, out _))
                {
                    continue;
                }

                parsed++;
                if (peer.NodeId == state.NodeId || bootstrapIds.Contains(peer.NodeId))
                {
                    continue;
                }

                if (UpsertSoftPeer(peer, EvidenceMedium, Math.Max(1, hops)))
                {
                    added++;
                }
            }

            var total = CountNonEmptyLines(Path.Combine(GetStorageRoot(), "softpeers.dat"));
            AppendEvent($"SOFTPEERS_SAVE parsed={parsed} added={added} total={total}");
            return new SavePeersResult(parsed, added, total);
        }
    }

    public static void ObserveDirectPeer(BootstrapEntry peer)
    {
        lock (FileLock)
        {
            var state = LoadOrCreate();
            if (!IsAllowedPeer(peer, state.NodeId) || IsBootstrap(peer.NodeId))
            {
                return;
            }

            UpsertContact("peers.dat", peer);
            UpsertSoftPeer(peer, EvidenceMedium, 1);
        }
    }

    public static void ApplyHelloRole(BootstrapEntry peer, string role)
    {
        lock (FileLock)
        {
            var state = LoadOrCreate();
            if (!IsAllowedPeer(peer, state.NodeId))
            {
                return;
            }

            var normalizedRole = role.Trim().ToLowerInvariant();
            if (normalizedRole == "bootstrap")
            {
                UpsertBootstrap(peer);
                RemoveContact("peers.dat", peer.NodeId);
                RemoveContact("softpeers.dat", peer.NodeId);
            }
            else if (normalizedRole == "master" && IsHonestIp(peer.Ip))
            {
                UpsertContact("peers.dat", peer);
                RemoveContact("softpeers.dat", peer.NodeId);
            }
            else
            {
                RemoveContact("peers.dat", peer.NodeId);
                UpsertSoftPeer(peer, EvidenceMedium, 1);
            }

            AppendEvent($"HELLO_ROLE {peer.NodeId} {normalizedRole}");
        }
    }

    public static void AppendEvent(string detail)
    {
        var separator = detail.IndexOf(' ');
        var action = separator < 0 ? detail.Trim() : detail[..separator].Trim();
        var message = separator < 0 ? string.Empty : detail[(separator + 1)..].Trim();
        Log(action.Length == 0 ? "DEBUG" : action, message);
    }

    public static void Log(string action, string detail)
    {
        lock (FileLock)
        {
            var root = GetStorageRoot();
            var nodeId = LoadOrCreateNodeId(Path.Combine(root, "identity.dat"));
            var normalizedAction = action.Trim();
            var line = $"{DateTimeOffset.UtcNow.ToUnixTimeSeconds()} {normalizedAction}" +
                       (string.IsNullOrWhiteSpace(detail) ? string.Empty : " " + detail.Trim());

            if (IsUserAction(normalizedAction))
            {
                AppendRotating(Path.Combine(root, $"{nodeId}.log"), line, NormalLogLimit);
                return;
            }

            if (normalizedAction == "RELAY_RELAY_DATA")
            {
                return;
            }

            var throttleKey = HighVolumeActions.Contains(normalizedAction)
                ? normalizedAction
                : normalizedAction + "\n" + detail;
            var now = DateTimeOffset.UtcNow;
            if (LastDebugEntry.TryGetValue(throttleKey, out var previous) && now - previous < TimeSpan.FromSeconds(60))
            {
                return;
            }

            LastDebugEntry[throttleKey] = now;
            AppendRotating(Path.Combine(root, $"{nodeId}.debug.log"), line, DebugLogLimit);
        }
    }

    private static IReadOnlyList<BootstrapEntry> LoadContacts(string fileName)
    {
        lock (FileLock)
        {
            var path = Path.Combine(GetStorageRoot(), fileName);
            if (!File.Exists(path))
            {
                return Array.Empty<BootstrapEntry>();
            }

            var result = new Dictionary<string, BootstrapEntry>(StringComparer.OrdinalIgnoreCase);
            foreach (var line in File.ReadLines(path))
            {
                if (BootstrapEntry.TryParse(line.Trim(), out var entry, out _))
                {
                    result[entry.NodeId] = entry;
                }
            }

            return result.Values.ToList();
        }
    }

    private static bool UpsertSoftPeer(BootstrapEntry peer, int evidence, int hops)
    {
        var path = Path.Combine(GetStorageRoot(), "softpeers.dat");
        var records = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        if (File.Exists(path))
        {
            foreach (var line in File.ReadLines(path).Where(value => !string.IsNullOrWhiteSpace(value)))
            {
                var nodeId = line.Split(' ', StringSplitOptions.RemoveEmptyEntries).FirstOrDefault();
                if (!string.IsNullOrWhiteSpace(nodeId))
                {
                    records[nodeId] = line.Trim();
                }
            }
        }

        var existed = records.ContainsKey(peer.NodeId);
        var timestamp = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
        records[peer.NodeId] = $"{peer.NodeId} {peer.Ip} {peer.Port} {evidence} {timestamp} {hops}";
        File.WriteAllLines(path, records.Values.OrderBy(value => value, StringComparer.Ordinal));
        return !existed;
    }

    private static void UpsertContact(string fileName, BootstrapEntry peer)
    {
        var contacts = LoadContacts(fileName).ToDictionary(item => item.NodeId, StringComparer.OrdinalIgnoreCase);
        contacts[peer.NodeId] = peer;
        File.WriteAllLines(
            Path.Combine(GetStorageRoot(), fileName),
            contacts.Values.OrderBy(item => item.NodeId, StringComparer.Ordinal).Select(item => item.ToString()));
    }

    private static void UpsertBootstrap(BootstrapEntry peer)
    {
        var contacts = LoadContacts("bootstrap.dat").ToDictionary(item => item.NodeId, StringComparer.OrdinalIgnoreCase);
        contacts[peer.NodeId] = peer;
        File.WriteAllLines(
            Path.Combine(GetStorageRoot(), "bootstrap.dat"),
            contacts.Values.OrderBy(item => item.NodeId, StringComparer.Ordinal)
                .Select(item => $"{item.NodeId} {item.Ip}:{item.Port}"));
    }

    private static void PruneReservedContacts(string selfNodeId, string bootstrapText)
    {
        var reserved = ParseContacts(bootstrapText).Select(item => item.NodeId).ToHashSet(StringComparer.OrdinalIgnoreCase);
        reserved.Add(selfNodeId);

        foreach (var fileName in new[] { "peers.dat", "softpeers.dat" })
        {
            var path = Path.Combine(GetStorageRoot(), fileName);
            if (!File.Exists(path))
            {
                continue;
            }

            var kept = File.ReadLines(path)
                .Where(line => !string.IsNullOrWhiteSpace(line))
                .Where(line =>
                {
                    var nodeId = line.Split(' ', StringSplitOptions.RemoveEmptyEntries).FirstOrDefault();
                    return !string.IsNullOrWhiteSpace(nodeId) && !reserved.Contains(nodeId);
                })
                .Distinct(StringComparer.Ordinal)
                .OrderBy(line => line, StringComparer.Ordinal)
                .ToList();
            File.WriteAllLines(path, kept);
        }
    }

    private static void RemoveContact(string fileName, string nodeId)
    {
        var path = Path.Combine(GetStorageRoot(), fileName);
        if (!File.Exists(path))
        {
            return;
        }

        var kept = File.ReadLines(path).Where(line =>
                !string.Equals(line.Split(' ', StringSplitOptions.RemoveEmptyEntries).FirstOrDefault(), nodeId,
                    StringComparison.OrdinalIgnoreCase))
            .ToList();
        File.WriteAllLines(path, kept);
    }

    private static bool IsBootstrap(string nodeId)
    {
        return LoadBootstraps().Any(item => string.Equals(item.NodeId, nodeId, StringComparison.OrdinalIgnoreCase));
    }

    private static bool IsAllowedPeer(BootstrapEntry peer, string selfNodeId)
    {
        return peer.Port > 0 && !string.IsNullOrWhiteSpace(peer.Ip) &&
               !string.Equals(peer.NodeId, selfNodeId, StringComparison.OrdinalIgnoreCase);
    }

    private static bool IsHonestIp(string ip)
    {
        if (!System.Net.IPAddress.TryParse(ip, out var address))
        {
            return false;
        }

        var bytes = address.GetAddressBytes();
        if (bytes.Length != 4)
        {
            return !System.Net.IPAddress.IsLoopback(address);
        }

        return bytes[0] != 10 && bytes[0] != 127 && bytes[0] != 0 &&
               !(bytes[0] == 192 && bytes[1] == 168) &&
               !(bytes[0] == 169 && bytes[1] == 254) &&
               !(bytes[0] == 172 && bytes[1] is >= 16 and <= 31);
    }

    private static string LoadOrCreateNodeId(string identityPath)
    {
        if (File.Exists(identityPath))
        {
            var existing = File.ReadAllText(identityPath).Trim();
            if (existing.Length == 32 && existing.All(Uri.IsHexDigit))
            {
                return existing;
            }
        }

        Span<byte> bytes = stackalloc byte[16];
        RandomNumberGenerator.Fill(bytes);
        var nodeId = Convert.ToHexString(bytes).ToLowerInvariant();
        File.WriteAllText(identityPath, nodeId);
        return nodeId;
    }

    private static string GetStorageRoot()
    {
        var root = FileSystem.AppDataDirectory;
        Directory.CreateDirectory(root);
        return root;
    }

    private static void EnsureLogs(string logPath, string debugLogPath)
    {
        if (!File.Exists(debugLogPath))
        {
            File.WriteAllText(debugLogPath, string.Empty);
        }

        if (StartLogged.Add(logPath))
        {
            AppendRotating(
                logPath,
                $"{DateTimeOffset.UtcNow.ToUnixTimeSeconds()} START ANDROID NODE STARTED",
                NormalLogLimit);
        }
    }

    private static bool IsUserAction(string action)
    {
        return UserActions.Contains(action) ||
               action.StartsWith("GUI_", StringComparison.Ordinal) ||
               action.StartsWith("STREAM_ERROR", StringComparison.Ordinal) ||
               action.StartsWith("CONNECTION_", StringComparison.Ordinal);
    }

    private static void AppendRotating(string path, string line, long limit)
    {
        if (File.Exists(path) && new FileInfo(path).Length >= limit)
        {
            var oldPath = path + ".old";
            File.Move(path, oldPath, overwrite: true);
        }

        File.AppendAllText(path, line + Environment.NewLine);
    }

    private static void AppendContactFile(StringBuilder output, string name, string text)
    {
        if (output.Length > 0)
        {
            output.AppendLine();
        }

        output.AppendLine(name + ":");
        output.AppendLine(string.IsNullOrWhiteSpace(text) ? "empty or missing" : text);
    }

    private static string ReadFileOrEmpty(string path)
    {
        return File.Exists(path) ? File.ReadAllText(path).Trim() : string.Empty;
    }

    private static string ReadTail(string path, int count)
    {
        if (!File.Exists(path))
        {
            return "no events";
        }

        var lines = File.ReadLines(path).Where(line => !string.IsNullOrWhiteSpace(line)).ToArray();
        return lines.Length == 0
            ? "no events"
            : string.Join(Environment.NewLine, lines.Skip(Math.Max(0, lines.Length - count)));
    }

    private static int CountNonEmptyLines(string path)
    {
        return File.Exists(path) ? File.ReadLines(path).Count(line => !string.IsNullOrWhiteSpace(line)) : 0;
    }

    private static IReadOnlyList<BootstrapEntry> ParseContacts(string text)
    {
        var result = new List<BootstrapEntry>();
        foreach (var line in NormalizePacketText(text).Split('\n'))
        {
            if (BootstrapEntry.TryParse(line.Trim(), out var entry, out _))
            {
                result.Add(entry);
            }
        }

        return result;
    }

    private static string NormalizePacketText(string text)
    {
        return text.Replace("\\r\\n", "\n", StringComparison.Ordinal)
            .Replace("\\n", "\n", StringComparison.Ordinal)
            .Replace("\r\n", "\n", StringComparison.Ordinal)
            .Replace('\r', '\n');
    }

    private static string NormalizeLines(string text)
    {
        return string.Join(Environment.NewLine, NormalizePacketText(text).Split('\n')
            .Select(line => line.Trim()).Where(line => line.Length > 0));
    }

    private static SaveResult ValidateContacts(string text)
    {
        var lineNumber = 0;
        foreach (var line in NormalizePacketText(text).Split('\n').Where(line => line.Length > 0))
        {
            lineNumber++;
            if (!BootstrapEntry.TryParse(line, out _, out var error))
            {
                return new SaveResult(false, $"Line {lineNumber}: {error}");
            }
        }

        return new SaveResult(true, "ok");
    }
}

internal sealed record SaveResult(bool Success, string Message);
internal sealed record SavePeersResult(int Parsed, int Added, int Total);
internal sealed record KnownContact(string NodeId, bool Online);
