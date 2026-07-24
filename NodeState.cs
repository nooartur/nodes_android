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
        return PeerKnowledge.LoadHard(Path.Combine(GetStorageRoot(), "peers.dat"))
            .Select(record => record.Peer)
            .Where(item => !item.NodeId.Equals(state.NodeId, StringComparison.OrdinalIgnoreCase) &&
                           !bootstrapIds.Contains(item.NodeId))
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

    public static SavePeersResult SaveSuggestedPeers(string payload, string sourceNodeId)
    {
        lock (FileLock)
        {
            var parsed = 0;
            var added = 0;
            var state = LoadOrCreate();
            if (sourceNodeId.Length != 32 || !sourceNodeId.All(Uri.IsHexDigit))
                return new SavePeersResult(0, 0, SoftPeerCount);

            var seenEndpoints = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            var bootstrapEndpoints = LoadBootstraps()
                .Select(PeerKnowledge.EndpointKey).ToHashSet(StringComparer.OrdinalIgnoreCase);
            var hardPath = Path.Combine(GetStorageRoot(), "peers.dat");
            var hard = PeerKnowledge.LoadHard(hardPath);
            var softPath = Path.Combine(GetStorageRoot(), "softpeers.dat");
            var soft = PeerKnowledge.LoadSoft(softPath);
            var timestamp = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
            var changed = false;
            var hardChanged = false;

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

                if (!PeerKnowledge.IsValid(peer) ||
                    peer.NodeId.Equals(state.NodeId, StringComparison.OrdinalIgnoreCase) ||
                    !seenEndpoints.Add(PeerKnowledge.EndpointKey(peer)))
                {
                    continue;
                }

                parsed++;
                var key = PeerKnowledge.EndpointKey(peer);
                if (bootstrapEndpoints.Contains(key)) continue;
                var hardRecord = hard.FirstOrDefault(item => PeerKnowledge.SameEndpoint(item.Peer, peer));
                if (hardRecord is not null)
                {
                    var before = string.Join(',', hardRecord.Sources);
                    PeerKnowledge.RememberSource(hardRecord.Sources, sourceNodeId);
                    hardChanged |= !before.Equals(string.Join(',', hardRecord.Sources), StringComparison.Ordinal);
                    continue;
                }
                var existing = soft.FirstOrDefault(item => PeerKnowledge.SameEndpoint(item.Peer, peer));
                if (existing is null)
                {
                    existing = new SoftPeerRecord
                    {
                        Peer = peer, FirstSeenTime = timestamp, LastSeenTime = timestamp,
                        Mentions = 1, Failures = 0
                    };
                    PeerKnowledge.RememberSource(existing.Sources, sourceNodeId);
                    soft.Add(existing);
                    added++;
                }
                else
                {
                    existing.LastSeenTime = timestamp;
                    existing.Mentions++;
                    PeerKnowledge.RememberSource(existing.Sources, sourceNodeId);
                }
                changed = true;
            }

            if (changed) PeerKnowledge.SaveSoft(softPath, soft);
            if (hardChanged) PeerKnowledge.SaveHard(hardPath, hard);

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
            if (!IsAllowedPeer(peer, state.NodeId))
            {
                return;
            }
            if (LoadBootstraps().Any(item => PeerKnowledge.SameEndpoint(item, peer))) return;
            var hardPath = Path.Combine(GetStorageRoot(), "peers.dat");
            var hard = PeerKnowledge.LoadHard(hardPath);
            var known = hard.FirstOrDefault(item => PeerKnowledge.SameEndpoint(item.Peer, peer));
            if (known is not null)
            {
                var now = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
                if (now - known.LastSeenTime >= 60)
                {
                    known.LastSeenTime = now;
                    PeerKnowledge.RememberSource(known.Sources, peer.NodeId);
                    PeerKnowledge.SaveHard(hardPath, hard);
                }
                return;
            }
            UpsertSoftPeer(peer, peer.NodeId, countMention: false);
        }
    }

    public static string PrepareActiveProbe(BootstrapEntry peer)
    {
        lock (FileLock)
        {
            if (LoadBootstraps().Any(item => PeerKnowledge.SameEndpoint(item, peer)))
                return "bootstrap";

            var hardPath = Path.Combine(GetStorageRoot(), "peers.dat");
            if (PeerKnowledge.LoadHard(hardPath).Any(item => PeerKnowledge.SameEndpoint(item.Peer, peer)))
                return "peer";

            var state = LoadOrCreate();
            if (IsAllowedPeer(peer, state.NodeId))
                UpsertSoftPeer(peer, peer.NodeId, countMention: false);
            return "soft";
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
            // A role declaration is retained as an event but is not trusted as
            // promotion evidence. Stage 2 performs the active checks.
            AppendEvent($"HELLO_ROLE {peer.NodeId} {normalizedRole}");
        }
    }

    public static IReadOnlyList<BootstrapEntry> LoadOldestSoftPeers(int limit)
    {
        if (limit <= 0) return Array.Empty<BootstrapEntry>();
        lock (FileLock)
        {
            return PeerKnowledge.LoadSoft(Path.Combine(GetStorageRoot(), "softpeers.dat"))
                .OrderBy(record => record.FirstSeenTime)
                .ThenBy(record => record.Peer.NodeId, StringComparer.OrdinalIgnoreCase)
                .Take(limit)
                .Select(record => record.Peer)
                .ToList();
        }
    }

    public static IReadOnlyList<BootstrapEntry> LoadRefreshPeers(int limit = 10)
    {
        if (limit <= 0) return Array.Empty<BootstrapEntry>();
        lock (FileLock)
        {
            var records = PeerKnowledge.LoadHard(Path.Combine(GetStorageRoot(), "peers.dat"));
            var freshCount = Math.Min(5, limit);
            var oldCount = Math.Max(0, limit - freshCount);
            return records.OrderByDescending(item => item.LastSeenTime).Take(freshCount)
                .Concat(records.OrderBy(item => item.LastSeenTime).Take(oldCount))
                .Select(item => item.Peer)
                .DistinctBy(PeerKnowledge.EndpointKey, StringComparer.OrdinalIgnoreCase)
                .Take(limit).ToList();
        }
    }

    public static IReadOnlyList<BootstrapEntry> LoadRefreshSoftPeers(int limit = 10)
    {
        if (limit <= 0) return Array.Empty<BootstrapEntry>();
        lock (FileLock)
        {
            var records = PeerKnowledge.LoadSoft(Path.Combine(GetStorageRoot(), "softpeers.dat"));
            var selected = records.OrderByDescending(item => item.Mentions)
                .ThenByDescending(item => item.Sources.Count).Take(Math.Min(5, limit))
                .Concat(records.OrderBy(item => item.LastSeenTime).Take(Math.Min(3, Math.Max(0, limit - 5))))
                .Select(item => item.Peer).ToList();
            var randomCount = Math.Max(0, limit - 8);
            for (var i = 0; i < randomCount && records.Count > 0; i++)
                selected.Add(records[Random.Shared.Next(records.Count)].Peer);
            return selected
                .DistinctBy(PeerKnowledge.EndpointKey, StringComparer.OrdinalIgnoreCase)
                .Take(limit).ToList();
        }
    }

    public static IReadOnlyList<LookupCandidate> LookupCandidates(string targetNodeId)
    {
        lock (FileLock)
        {
            var candidates = new List<LookupCandidate>();
            candidates.AddRange(LoadBootstraps()
                .Where(item => item.NodeId.Equals(targetNodeId, StringComparison.OrdinalIgnoreCase))
                .Select(item => new LookupCandidate(item, 0, false, "bootstrap")));
            candidates.AddRange(PeerKnowledge.LoadHard(Path.Combine(GetStorageRoot(), "peers.dat"))
                .Where(item => item.Peer.NodeId.Equals(targetNodeId, StringComparison.OrdinalIgnoreCase))
                .Select(item => new LookupCandidate(item.Peer, item.LastSeenTime, false, "peer")));
            candidates.AddRange(PeerKnowledge.LoadSoft(Path.Combine(GetStorageRoot(), "softpeers.dat"))
                .Where(item => item.Peer.NodeId.Equals(targetNodeId, StringComparison.OrdinalIgnoreCase))
                .Select(item => new LookupCandidate(item.Peer, item.LastSeenTime, false, "soft")));
            return candidates
                .DistinctBy(item => PeerKnowledge.EndpointKey(item.Endpoint), StringComparer.OrdinalIgnoreCase)
                .ToList();
        }
    }

    public static IReadOnlyList<BootstrapEntry> LoadDeliveryCandidates(string targetNodeId)
    {
        lock (FileLock)
        {
            var result = new List<BootstrapEntry>();
            var endpointKeys = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            void Add(BootstrapEntry peer)
            {
                if (!peer.NodeId.Equals(targetNodeId, StringComparison.OrdinalIgnoreCase) ||
                    !PeerKnowledge.IsValid(peer) ||
                    !endpointKeys.Add($"{peer.Ip}\n{peer.Port}"))
                    return;
                result.Add(peer);
            }

            // A connected runtime session is handled by AndroidNodeTransport.
            // Persistent alternatives follow the same order as the C++ node:
            // verified peers, bootstrap records, then soft observations.
            foreach (var record in PeerKnowledge.LoadHard(
                         Path.Combine(GetStorageRoot(), "peers.dat"))
                         .Where(item => item.Peer.NodeId.Equals(
                             targetNodeId, StringComparison.OrdinalIgnoreCase))
                         .OrderByDescending(item => item.LastSeenTime)
                         .ThenByDescending(item => item.Successes)
                         .ThenBy(item => item.Failures))
                Add(record.Peer);

            foreach (var peer in LoadBootstraps())
                Add(peer);

            foreach (var record in PeerKnowledge.LoadSoft(
                         Path.Combine(GetStorageRoot(), "softpeers.dat"))
                         .Where(item => item.Peer.NodeId.Equals(
                             targetNodeId, StringComparison.OrdinalIgnoreCase))
                         .OrderByDescending(item => item.LastSeenTime)
                         .ThenByDescending(item => item.Mentions))
                Add(record.Peer);

            return result;
        }
    }

    public static void ObserveBootstrapRequester(BootstrapEntry peer)
    {
        lock (FileLock)
        {
            var state = LoadOrCreate();
            if (IsAllowedPeer(peer, state.NodeId))
                UpsertSoftPeer(peer, peer.NodeId, countMention: false);
        }
    }

    public static void RecordBootstrapProbeSuccess(BootstrapEntry peer, string tier, bool advertisesBootstrap)
    {
        lock (FileLock)
        {
            var now = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
            if (tier == "bootstrap") return;

            var hardPath = Path.Combine(GetStorageRoot(), "peers.dat");
            var hard = PeerKnowledge.LoadHard(hardPath);
            var record = hard.FirstOrDefault(item => PeerKnowledge.SameEndpoint(item.Peer, peer));
            if (tier == "soft")
            {
                var softPath = Path.Combine(GetStorageRoot(), "softpeers.dat");
                var soft = PeerKnowledge.LoadSoft(softPath);
                var observation = soft.FirstOrDefault(item => PeerKnowledge.SameEndpoint(item.Peer, peer));
                if (observation is null) return;
                soft.Remove(observation);
                PeerKnowledge.SaveSoft(softPath, soft);
                record = new HardPeerRecord
                {
                    Peer = peer,
                    FirstSeenTime = observation.FirstSeenTime,
                    LastSeenTime = now,
                    Successes = 1,
                    Failures = 0,
                    LastFailureTime = 0
                };
                foreach (var source in observation.Sources) record.Sources.Add(source);
                PeerKnowledge.RememberSource(record.Sources, peer.NodeId);
                hard.Add(record);
                PeerKnowledge.SaveHard(hardPath, hard);
                AppendEvent($"PEER_PROMOTE soft peer={peer.NodeId} endpoint={peer.Ip}:{peer.Port}");
                return;
            }

            if (record is null) return;
            record.Successes++;
            record.Failures = 0;
            record.LastSeenTime = now;
            PeerKnowledge.RememberSource(record.Sources, peer.NodeId);
            PeerKnowledge.SaveHard(hardPath, hard);

            var rules = NetworkRules.Load();
            var stableFrom = Math.Max(record.FirstSeenTime, record.LastFailureTime);
            var stableFor = now - stableFrom;
            if (advertisesBootstrap && record.Successes >= rules.BootstrapSuccesses &&
                stableFor >= rules.BootstrapStableHours * 3600 &&
                !hard.Any(item => item != record && item.Peer.NodeId.Equals(peer.NodeId, StringComparison.OrdinalIgnoreCase)) &&
                !PeerKnowledge.LoadSoft(Path.Combine(GetStorageRoot(), "softpeers.dat"))
                    .Any(item => item.Peer.NodeId.Equals(peer.NodeId, StringComparison.OrdinalIgnoreCase)))
            {
                UpsertBootstrap(peer);
                hard.Remove(record);
                PeerKnowledge.SaveHard(hardPath, hard);
                AppendEvent($"PEER_PROMOTE bootstrap peer={peer.NodeId} endpoint={peer.Ip}:{peer.Port}");
            }
        }
    }

    public static void RecordBootstrapProbeFailure(BootstrapEntry peer, string tier)
    {
        lock (FileLock)
        {
            var now = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
            if (tier == "bootstrap")
            {
                RemoveContact("bootstrap.dat", peer.NodeId);
                var hardPath = Path.Combine(GetStorageRoot(), "peers.dat");
                var hard = PeerKnowledge.LoadHard(hardPath);
                if (!hard.Any(item => PeerKnowledge.SameEndpoint(item.Peer, peer)))
                {
                    hard.Add(new HardPeerRecord
                    {
                        Peer = peer, FirstSeenTime = now, LastSeenTime = 0,
                        Successes = 0, Failures = 1, LastFailureTime = now
                    });
                }
                PeerKnowledge.SaveHard(hardPath, hard);
                AppendEvent($"PEER_DEMOTE bootstrap peer={peer.NodeId} endpoint={peer.Ip}:{peer.Port}");
                return;
            }

            if (tier == "peer")
            {
                var path = Path.Combine(GetStorageRoot(), "peers.dat");
                var hard = PeerKnowledge.LoadHard(path);
                var record = hard.FirstOrDefault(item => PeerKnowledge.SameEndpoint(item.Peer, peer));
                if (record is null) return;
                record.Successes = 0;
                record.Failures++;
                record.LastFailureTime = now;
                PeerKnowledge.SaveHard(path, hard);
                var rules = NetworkRules.Load();
                var failureBase = record.LastSeenTime == 0 ? record.FirstSeenTime : record.LastSeenTime;
                if (record.Failures >= rules.PeerFailures && now - failureBase >= rules.PeerFailureHours * 3600)
                    AppendEvent($"LOOKUP_REQUIRED peer={peer.NodeId} failures={record.Failures}");
                return;
            }

            if (tier == "soft")
            {
                var path = Path.Combine(GetStorageRoot(), "softpeers.dat");
                var soft = PeerKnowledge.LoadSoft(path);
                var record = soft.FirstOrDefault(item => PeerKnowledge.SameEndpoint(item.Peer, peer));
                if (record is null) return;
                record.Failures++;
                PeerKnowledge.SaveSoft(path, soft);
            }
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

    private static bool UpsertSoftPeer(BootstrapEntry peer, string sourceNodeId, bool countMention)
    {
        if (!PeerKnowledge.IsValid(peer)) return false;

        if (LoadBootstraps().Any(item => PeerKnowledge.SameEndpoint(item, peer))) return false;

        var hardPath = Path.Combine(GetStorageRoot(), "peers.dat");
        if (PeerKnowledge.LoadHard(hardPath).Any(item => PeerKnowledge.SameEndpoint(item.Peer, peer)))
            return false;

        var path = Path.Combine(GetStorageRoot(), "softpeers.dat");
        var records = PeerKnowledge.LoadSoft(path);
        var existing = records.FirstOrDefault(record => PeerKnowledge.SameEndpoint(record.Peer, peer));
        var timestamp = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
        var added = false;
        if (existing is null)
        {
            added = true;
            existing = new SoftPeerRecord
            {
                Peer = peer,
                FirstSeenTime = timestamp,
                LastSeenTime = timestamp,
                Mentions = countMention ? 1 : 0,
                Failures = 0
            };
            PeerKnowledge.RememberSource(existing.Sources, sourceNodeId);
            records.Add(existing);
        }
        else
        {
            if (!countMention && timestamp - existing.LastSeenTime < 60)
                return false;
            existing.LastSeenTime = timestamp;
            if (countMention) existing.Mentions++;
            PeerKnowledge.RememberSource(existing.Sources, sourceNodeId);
        }

        PeerKnowledge.SaveSoft(path, records);
        return added;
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
        var bootstraps = ParseContacts(bootstrapText);
        var peersPath = Path.Combine(GetStorageRoot(), "peers.dat");
        var hard = PeerKnowledge.LoadHard(peersPath)
            .Where(record => !record.Peer.NodeId.Equals(selfNodeId, StringComparison.OrdinalIgnoreCase))
            .Where(record => !bootstraps.Any(bootstrap =>
                bootstrap.NodeId.Equals(record.Peer.NodeId, StringComparison.OrdinalIgnoreCase)))
            .ToList();
        PeerKnowledge.SaveHard(peersPath, hard);

        var softPath = Path.Combine(GetStorageRoot(), "softpeers.dat");
        var soft = PeerKnowledge.LoadSoft(softPath)
            .Where(record => !record.Peer.NodeId.Equals(selfNodeId, StringComparison.OrdinalIgnoreCase))
            .Where(record => !bootstraps.Any(bootstrap => PeerKnowledge.SameEndpoint(bootstrap, record.Peer)))
            .Where(record => !hard.Any(peer => PeerKnowledge.SameEndpoint(peer.Peer, record.Peer)))
            .ToList();
        PeerKnowledge.SaveSoft(softPath, soft);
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

    internal static string GetStorageRoot()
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
