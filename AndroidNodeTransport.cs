using System.Buffers.Binary;
using System.Collections.Concurrent;
using System.Net;
using System.Net.Sockets;
using System.Security.Cryptography;
using System.Text;

namespace nodes_android;

internal static class AndroidNodeTransport
{
    private static readonly SemaphoreSlim StartupGate = new(1, 1);
    private static readonly ConcurrentDictionary<string, NodePacket> PendingAcks = new(StringComparer.Ordinal);
    private static readonly ConcurrentDictionary<string, PendingProbe> PendingProbes = new(StringComparer.Ordinal);
    private static readonly ConcurrentDictionary<string, long> SeenLookups = new(StringComparer.Ordinal);
    private static readonly ConcurrentDictionary<string, long> SeenInboundPackets = new(StringComparer.Ordinal);
    private static readonly ConcurrentDictionary<string, LookupReversePath> LookupReversePaths = new(StringComparer.Ordinal);
    private static readonly ConcurrentDictionary<string, LookupForwardPath> LookupForwardPaths = new(StringComparer.Ordinal);
    private static readonly ConcurrentDictionary<string, ConcurrentDictionary<string, LookupResponse>> LookupResults = new(StringComparer.Ordinal);
    private static readonly ConcurrentDictionary<string, ConcurrentDictionary<string, ServiceProviderEntry>> ServiceProviders = new(StringComparer.Ordinal);
    private static readonly ConcurrentDictionary<string, PendingServiceQuery> PendingServiceQueries = new(StringComparer.Ordinal);
    private static readonly ConcurrentDictionary<string, ConcurrentDictionary<string, ServiceLookupResponse>> ServiceLookupResults = new(StringComparer.Ordinal);
    private static readonly ConcurrentDictionary<string, byte> Capabilities = new(StringComparer.Ordinal)
    {
        ["chat"] = 0,
        ["relay"] = 0,
        ["artifact-store"] = 0,
        ["android"] = 0,
        ["maui"] = 0
    };
    private static readonly ConcurrentDictionary<string, ResolveReversePath> ResolveReversePaths = new(StringComparer.Ordinal);
    private static readonly ConcurrentDictionary<string, TaskCompletionSource<ResolveResponse>> PendingResolves = new(StringComparer.Ordinal);
    private static readonly ConcurrentDictionary<string, PendingResolveRoute> PendingResolveRoutes = new(StringComparer.Ordinal);
    private static readonly ConcurrentDictionary<string, PunchReversePath> PunchReversePaths = new(StringComparer.Ordinal);
    private static readonly ConcurrentDictionary<string, AutoRelayCircuit> AutoRelayCircuits = new(StringComparer.Ordinal);
    private static readonly ConcurrentDictionary<string, string> AutoRelayByPeer = new(StringComparer.OrdinalIgnoreCase);
    private static readonly ConcurrentDictionary<string, TaskCompletionSource<bool>> PendingAutoRelays = new(StringComparer.Ordinal);
    private static readonly ConcurrentDictionary<string, byte> AutoRouteMonitors = new(StringComparer.OrdinalIgnoreCase);
    private static readonly ConcurrentDictionary<string, byte> AutoRouteRecoveries = new(StringComparer.OrdinalIgnoreCase);
    private static readonly ConcurrentDictionary<string, long> CryptoRecoveryLast = new(StringComparer.OrdinalIgnoreCase);
    private static readonly ConcurrentDictionary<string, byte> ActiveArtifactTransfers = new(StringComparer.Ordinal);
    private static readonly ConcurrentDictionary<string, byte> ActiveLanProbes = new(StringComparer.OrdinalIgnoreCase);
    private static readonly NodeProgramBus ProgramBus = new();
    private static CancellationTokenSource lifetime = new();
    private static TcpListener? listener;
    private static Task? acceptTask;
    private static Task? refreshTask;
    private static Task? transactionTask;
    private static Task? programBusTask;
    private static int listenPort;
    private static string nodeId = string.Empty;
    private static long bootstrapModeUntil;
    private static int refreshBootstrapCursor;

    public static int ListenPort => listenPort;
    public static string ActiveNodeId => nodeId;
    public static string ProgramBusPath => Path.Combine(
        Microsoft.Maui.Storage.FileSystem.AppDataDirectory, "program_bus.sqlite");
    public static bool IsProgramBusOpen => ProgramBus.IsOpen;
    public static int RuntimeRouteCount => AndroidRouteManager.Count;
    public static IReadOnlyList<string> RuntimeNodeIds => AndroidRouteManager.NodeIds;
    public static bool IsBootstrapMode => DateTimeOffset.UtcNow.ToUnixTimeSeconds() <
                                          Interlocked.Read(ref bootstrapModeUntil);

    internal static T WithChessProgramBusAccess<T>(Func<T> action) =>
        ProgramBus.WithExternalAccess(action);

    public static bool AddCapability(string capability)
    {
        capability = capability.Trim().ToLowerInvariant();
        return ServiceLookupProtocol.IsValidCapability(capability) &&
            Capabilities.TryAdd(capability, 0);
    }

    public static IReadOnlyList<ServiceLookupResponse> GetServiceResults(string queryId)
    {
        return ServiceLookupResults.TryGetValue(queryId, out var results)
            ? results.Values.OrderBy(item => item.ProviderNodeId, StringComparer.Ordinal).ToList()
            : Array.Empty<ServiceLookupResponse>();
    }

    public static NodeActionResult EnableBootstrapMode(int seconds)
    {
        if (!LocalCredentialService.IsUnlocked)
            return new NodeActionResult(false, "node is locked");
        if (listenPort == 0 || seconds <= 0)
        {
            return new NodeActionResult(false, "node is not running or duration is invalid");
        }

        Interlocked.Exchange(
            ref bootstrapModeUntil,
            DateTimeOffset.UtcNow.AddSeconds(seconds).ToUnixTimeSeconds());
        NodeState.AppendEvent($"BOOTSTRAP enabled seconds={seconds}");
        _ = SyncSeedDistributionRoleAsync(seconds);
        return new NodeActionResult(true, $"bootstrap enabled for {seconds} seconds");
    }

    private static async Task SyncSeedDistributionRoleAsync(int bootstrapSeconds)
    {
        try
        {
            var enabled = await SeedService.EnableHttpAsync(nodeId, listenPort, lifetime.Token);
            if (!enabled.Success)
            {
                NodeState.AppendEvent("SEED_ROLE_SYNC_FAIL " + enabled.Message);
            }

            await Task.Delay(TimeSpan.FromSeconds(bootstrapSeconds + 1), lifetime.Token);
            if (IsBootstrapMode) return;

            await SeedService.StopHttpAsync(preserveEnabledSetting: false);
            await SeedService.RegenerateAsync(lifetime.Token);
            NodeState.AppendEvent("SEED_ROLE slave distribution=bootstrap");
        }
        catch (OperationCanceledException)
        {
        }
        catch (Exception ex)
        {
            NodeState.AppendEvent($"SEED_ROLE_SYNC_FAIL {ex.GetType().Name}: {ex.Message}");
        }
    }

    internal static void ObserveLanPeer(BootstrapEntry contact)
    {
        if (contact.NodeId.Equals(nodeId, StringComparison.OrdinalIgnoreCase) ||
            AndroidRouteManager.Find(contact.NodeId) is { IsConnected: true } route &&
            route.IsDirectPeer(contact.NodeId) ||
            !ActiveLanProbes.TryAdd(contact.NodeId, 0))
            return;

        _ = ProbeLanPeerSafeAsync(contact);
    }

    private static async Task ProbeLanPeerSafeAsync(BootstrapEntry contact)
    {
        try
        {
            var tier = NodeState.PrepareActiveProbe(contact);
            var result = await ProbeAsync(contact, tier, lifetime.Token, requireDirect: true);
            NodeState.AppendEvent(result.Responded
                ? $"LAN_CONNECTED peer={contact.NodeId} tier={tier} {contact.Ip}:{contact.Port}"
                : $"LAN_NO_REPLY peer={contact.NodeId} tier={tier} {contact.Ip}:{contact.Port}");
        }
        catch (OperationCanceledException) { }
        finally
        {
            ActiveLanProbes.TryRemove(contact.NodeId, out _);
        }
    }

    public static async Task<NodeActionResult> SendChatAsync(
        string targetNodeId,
        string message,
        CancellationToken cancellationToken = default)
    {
        if (!LocalCredentialService.IsUnlocked)
            return new NodeActionResult(false, "node is locked");
        targetNodeId = targetNodeId.Trim();
        message = message.Trim();
        if (targetNodeId.Length != 32 || !targetNodeId.All(Uri.IsHexDigit) || message.Length == 0)
        {
            return new NodeActionResult(false, "node_id and message are required");
        }

        var packet = BuildPacket(targetNodeId, "DATA", "CHAT", message, 5);
        var delivered = await SubmitTransactionAsync(packet, cancellationToken);
        if (!delivered)
            return new NodeActionResult(true, "message queued; automatic route recovery started");
        NodeState.AppendEvent($"SEND {packet.Id} -> {targetNodeId}");
        NodeState.AppendEvent($"MESSAGE_SENT to {targetNodeId} {message}");
        return new NodeActionResult(true, "message sent");
    }

    public static async Task<NodeActionResult> SendCryptoOfferAsync(
        string targetNodeId,
        CancellationToken cancellationToken = default)
    {
        if (!LocalCredentialService.IsUnlocked)
            return new NodeActionResult(false, "node is locked");
        targetNodeId = targetNodeId.Trim();
        var payload = NodeCryptoState.BuildOfferPayload(targetNodeId);
        if (targetNodeId.Length != 32 || !targetNodeId.All(Uri.IsHexDigit) || payload.Length == 0)
        {
            return new NodeActionResult(false, "crypto offer is not ready");
        }

        var packet = BuildPacket(targetNodeId, "CONTROL", "CRYPTO_OFFER", payload, 2);
        if (!await ReplyPacketAsync(targetNodeId, packet, cancellationToken, forceWeak: true))
        {
            return new NodeActionResult(false, "no runtime route to node");
        }

        NodeState.AppendEvent($"CRYPTO_OFFER_TX peer={targetNodeId}");
        return new NodeActionResult(true, "crypto offer sent");
    }

    public static async Task<NodeActionResult> SendCryptoBlockAsync(
        string targetNodeId,
        ulong blockSeconds,
        CancellationToken cancellationToken = default)
    {
        if (!LocalCredentialService.IsUnlocked)
            return new NodeActionResult(false, "node is locked");
        targetNodeId = targetNodeId.Trim();
        if (targetNodeId.Length != 32 || !targetNodeId.All(Uri.IsHexDigit) || blockSeconds == 0)
        {
            return new NodeActionResult(false, "node_id and blocking_time are required");
        }

        var packet = BuildPacket(targetNodeId, "CONTROL", "CRYPTO_BLOCK", $"seconds:{blockSeconds}\n", 2);
        if (!await ReplyPacketAsync(targetNodeId, packet, cancellationToken, forceWeak: true))
        {
            return new NodeActionResult(false, "no runtime route to node");
        }

        NodeState.AppendEvent($"CRYPTO_BLOCK_TX peer={targetNodeId} seconds={blockSeconds}");
        return new NodeActionResult(true, "crypto block request sent");
    }

    public static async Task<NodeActionResult> SendMailAsync(
        string targetNodeId,
        string body,
        string subject = "",
        StagedAttachment? attachment = null,
        string link = "",
        CancellationToken cancellationToken = default)
    {
        if (!LocalCredentialService.IsUnlocked)
            return new NodeActionResult(false, "node is locked");
        targetNodeId = targetNodeId.Trim();
        body = body.Trim();
        if (targetNodeId.Length != 32 || !targetNodeId.All(Uri.IsHexDigit) || body.Length == 0)
        {
            return new NodeActionResult(false, "node_id and body are required");
        }

        var state = NodeState.LoadOrCreate();
        var mail = await MailStore.CreateOutboxAsync(
            state.NodeId, targetNodeId, body, subject.Trim(), attachment, link, cancellationToken);
        return await SendStoredMailAsync(mail, cancellationToken);
    }

    public static async Task<NodeActionResult> RetryMailAsync(
        string mailId,
        CancellationToken cancellationToken = default)
    {
        if (MailStore.Read("outbox", mailId) is not MailMessage mail)
        {
            return new NodeActionResult(false, "mail not found in outbox");
        }

        return await SendStoredMailAsync(mail, cancellationToken);
    }

    public static async Task<int> RetryAllMailAsync(CancellationToken cancellationToken = default)
    {
        var started = 0;
        foreach (var item in MailStore.List("outbox"))
        {
            if ((await RetryMailAsync(item.Id, cancellationToken)).Success) started++;
        }
        return started;
    }

    private static async Task<int> RetryAllMailReceiptsAsync(CancellationToken cancellationToken = default)
    {
        var started = 0;
        foreach (var item in MailStore.List("receipts"))
        {
            if (MailStore.Read("receipts", item.Id) is not MailReceipt receipt ||
                string.IsNullOrWhiteSpace(receipt.To))
            {
                continue;
            }

            var packet = BuildPacket(receipt.To, "MAIL", "MAIL_RECEIPT", MailStore.Serialize(receipt), 5);
            if (!await SubmitTransactionAsync(packet, cancellationToken)) continue;
            started++;
        }

        return started;
    }

    internal static async Task<NodeActionResult> SendRelayControlAsync(
        string targetNodeId,
        string type,
        string relayId,
        string reason = "",
        CancellationToken cancellationToken = default)
    {
        var packet = BuildPacket(targetNodeId, "RELAY", type, reason, 3);
        packet.RelayId = relayId;
        packet.ReplyTo = relayId;
        packet.Reason = reason;
        packet.HopCount = 0;
        var delivered = await SubmitTransactionAsync(packet, cancellationToken);
        NodeState.AppendEvent($"RELAY_{type} to={targetNodeId} relay_id={relayId}");
        return new NodeActionResult(true, delivered ? type.ToLowerInvariant() : type.ToLowerInvariant() + " queued");
    }

    internal static async Task<NodeActionResult> EnsureDirectRouteAsync(
        string targetNodeId,
        CancellationToken cancellationToken = default)
    {
        if (AndroidRouteManager.Find(targetNodeId) is { IsConnected: true } existing &&
            existing.IsDirectPeer(targetNodeId))
            return new NodeActionResult(true, $"direct route {existing.RemoteIp}:{existing.RemotePort}");

        var contact = LanDiscoveryService.Find(targetNodeId);
        for (var attempt = 0; contact is null && attempt < 6; attempt++)
        {
            await Task.Delay(TimeSpan.FromSeconds(1), cancellationToken);
            contact = LanDiscoveryService.Find(targetNodeId);
        }

        contact ??= NodeState.LoadPeers().FirstOrDefault(item =>
                item.NodeId.Equals(targetNodeId, StringComparison.OrdinalIgnoreCase))
            ?? NodeState.LoadBootstraps().FirstOrDefault(item =>
                item.NodeId.Equals(targetNodeId, StringComparison.OrdinalIgnoreCase));
        if (contact is null)
            return new NodeActionResult(false, "direct relay peer not found; keep both nodes on LAN for discovery");

        var endpoint = $"{contact.Ip}:{contact.Port}";
        var result = await ProbeAsync(contact, "direct-relay", cancellationToken, requireDirect: true);
        var route = AndroidRouteManager.Find(targetNodeId);
        if (!result.Connected || route is null || !route.IsConnected || !route.IsDirectPeer(targetNodeId))
            return new NodeActionResult(false, $"direct relay connection failed: {endpoint}");

        NodeState.AppendEvent($"RELAY_DIRECT peer={targetNodeId} route={route.RemoteIp}:{route.RemotePort}");
        return new NodeActionResult(true, $"direct route {route.RemoteIp}:{route.RemotePort}");
    }

    internal static async Task<NodeActionResult> SendRelayTrafficAsync(
        RelayTrafficSession session,
        string type,
        byte[]? payload,
        string reason,
        CancellationToken cancellationToken)
    {
        var target = session.ExitSide ? session.ClientNodeId : session.ExitNodeId;
        var packet = BuildPacket(target, "RELAY", type, string.Empty, 1);
        packet.RelayId = session.RelayId;
        packet.ReplyTo = session.RelayId;
        packet.SessionId = session.SessionId;
        packet.ClientNodeId = session.ClientNodeId;
        packet.ExitNodeId = session.ExitNodeId;
        packet.DestinationHost = session.Host;
        packet.DestinationPort = session.Port;
        packet.HopCount = 0;
        packet.Reason = reason;
        packet.BinaryPayload = payload;
        if (!await ReplyPacketAsync(target, packet, cancellationToken))
            return new NodeActionResult(false, "relay route unavailable");
        return new NodeActionResult(true, type.ToLowerInvariant());
    }

    internal static async Task<NodeActionResult> SendRelayTrafficReplyAsync(
        NodePacket original,
        string type,
        byte[]? payload,
        string reason,
        CancellationToken cancellationToken)
    {
        var packet = BuildPacket(original.From, "RELAY", type, string.Empty, 1);
        packet.RelayId = original.RelayId;
        packet.ReplyTo = original.RelayId;
        packet.SessionId = original.SessionId;
        packet.ClientNodeId = original.ClientNodeId;
        packet.ExitNodeId = original.ExitNodeId;
        packet.DestinationHost = original.DestinationHost;
        packet.DestinationPort = original.DestinationPort;
        packet.HopCount = 0;
        packet.Reason = reason;
        packet.BinaryPayload = payload;
        return await ReplyPacketAsync(original.From, packet, cancellationToken)
            ? new NodeActionResult(true, type.ToLowerInvariant())
            : new NodeActionResult(false, "relay route unavailable");
    }

    internal static async Task<NodeActionResult> SendRelayUdpAsync(
        string targetNodeId, string relayId, string sessionId,
        string clientNodeId, string exitNodeId, string host, int port,
        byte[] payload, CancellationToken cancellationToken)
    {
        var packet = BuildPacket(targetNodeId, "RELAY", "RELAY_UDP_DATA", string.Empty, 1);
        packet.RelayId = relayId;
        packet.ReplyTo = relayId;
        packet.SessionId = sessionId;
        packet.ClientNodeId = clientNodeId;
        packet.ExitNodeId = exitNodeId;
        packet.DestinationHost = host;
        packet.DestinationPort = port;
        packet.HopCount = 0;
        packet.BinaryPayload = payload;
        return await ReplyPacketAsync(targetNodeId, packet, cancellationToken)
            ? new NodeActionResult(true, "relay_udp_data")
            : new NodeActionResult(false, "relay UDP route unavailable");
    }

    private static async Task<NodeActionResult> SendStoredMailAsync(
        MailMessage mail,
        CancellationToken cancellationToken)
    {
        if (mail.Attempts >= 20)
        {
            return new NodeActionResult(false, "mail retry limit reached");
        }

        mail.Attempts++;
        mail.LastAttempt = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
        await MailStore.UpdateOutboxAsync(mail, cancellationToken);
        var packet = BuildPacket(mail.To, "MAIL", "MAIL_SEND", MailStore.Serialize(mail), mail.Ttl);
        if (!await SubmitTransactionAsync(packet, cancellationToken))
        {
            NodeState.AppendEvent($"MAIL_QUEUED {mail.Id} -> {mail.To}");
            return new NodeActionResult(true, "mail queued; automatic route recovery started");
        }
        NodeState.AppendEvent($"MAIL_TX mail_id={mail.Id} packet_id={packet.Id} to={mail.To} attempts={mail.Attempts}");
        return new NodeActionResult(true, "mail sent; waiting for receipt");
    }

    public static async Task<NodeActionResult> StartBootstrapDiscoveryAsync(
        CancellationToken cancellationToken = default)
    {
        if (!LocalCredentialService.IsUnlocked)
            return new NodeActionResult(false, "node is locked");
        await StartupGate.WaitAsync(cancellationToken);
        try
        {
            await EnsureNodeStartedAsync(cancellationToken);

            var rules = NetworkRules.Load();
            var bootstraps = NodeState.LoadBootstraps();
            NodeState.AppendEvent($"BOOTSTRAP_START count={bootstraps.Count}");
            var bootstrapResults = await ProbeAllAsync(bootstraps, "bootstrap", cancellationToken);
            var bootstrapReplies = bootstrapResults.Count(result => result.Responded);

            var peers = NodeState.LoadPeers();
            NodeState.AppendEvent($"BOOTSTRAP_PEERS peers={peers.Count}");
            var peerResults = await ProbeAllAsync(peers, "peer", cancellationToken);
            var peerReplies = peerResults.Count(result => result.Responded);
            var soft = NodeState.LoadOldestSoftPeers((int)Math.Min(int.MaxValue, rules.SoftProbeLimit));
            NodeState.AppendEvent($"BOOTSTRAP_SOFT peers={soft.Count}");
            var softResults = await ProbeAllAsync(soft, "soft", cancellationToken);
            var softReplies = softResults.Count(result => result.Responded);
            NodeState.AppendEvent($"BOOTSTRAP_DONE bootstrap={bootstrapReplies}/{bootstraps.Count} peer={peerReplies}/{peers.Count} soft={softReplies}/{soft.Count}");

            var totalReplies = bootstrapReplies + peerReplies + softReplies;
            return totalReplies > 0
                ? new NodeActionResult(true, $"network checks replied {totalReplies}")
                : new NodeActionResult(false, "no bootstrap, peer or soft peer replied");
        }
        finally
        {
            StartupGate.Release();
        }
    }

    public static async Task<NodeActionResult> StartLookupAsync(
        string targetNodeId,
        string purpose = "mail",
        CancellationToken cancellationToken = default)
    {
        targetNodeId = targetNodeId.Trim().ToLowerInvariant();
        purpose = purpose.Trim().ToLowerInvariant();
        if (targetNodeId.Length != 32 || !targetNodeId.All(Uri.IsHexDigit))
            return new NodeActionResult(false, "invalid target node_id");
        if (purpose.Length == 0 || purpose.Length > 64)
            return new NodeActionResult(false, "invalid lookup purpose");
        await EnsureNodeStartedAsync(cancellationToken);

        CleanupLookupState();
        var rules = NetworkRules.Load();
        var queryId = GenerateMessageId();
        var now = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
        var request = new LookupRequest(queryId, nodeId, targetNodeId, purpose, 0,
            (int)rules.LookupForwardLimit, now);
        SeenLookups[queryId] = now;
        var results = LookupResults.GetOrAdd(queryId,
            _ => new ConcurrentDictionary<string, LookupResponse>(StringComparer.OrdinalIgnoreCase));

        foreach (var response in BuildLocalLookupResponses(request))
            if (response.Found)
            {
                var localResponse = response with { ReceivedViaNodeId = nodeId };
                results[localResponse.ResultKey] = localResponse;
                NodeState.AppendEvent($"LOOKUP_RESULT query={localResponse.QueryId} target={localResponse.TargetNodeId} observer={localResponse.ObserverNodeId} received_via={localResponse.ReceivedViaNodeId} endpoint={localResponse.Ip}:{localResponse.Port} live={(localResponse.Live ? 1 : 0)} last_seen={localResponse.LastSeen} source={localResponse.Source}");
            }

        var bootstraps = NodeState.LoadBootstraps()
            .Where(item => !item.NodeId.Equals(nodeId, StringComparison.OrdinalIgnoreCase))
            .DistinctBy(PeerKnowledge.EndpointKey, StringComparer.OrdinalIgnoreCase)
            .ToList();
        var sent = 0;
        foreach (var contact in bootstraps)
            if (await SendLookupRequestToContactAsync(contact, request, cancellationToken)) sent++;

        NodeState.AppendEvent($"LOOKUP_START query={queryId} target={targetNodeId} purpose={purpose} sent={sent} limit={request.ForwardLimit}");
        var waitSeconds = Math.Clamp(rules.ProbeTimeoutSeconds + rules.LookupForwardLimit * 2, 2, 30);
        await Task.Delay(TimeSpan.FromSeconds(waitSeconds), cancellationToken);
        var found = results.Values.Where(item => item.Found)
            .OrderByDescending(item => item.Live)
            .ThenByDescending(item => item.LastSeen)
            .ToList();
        NodeState.AppendEvent($"LOOKUP_DONE query={queryId} target={targetNodeId} results={found.Count}");
        return new NodeActionResult(sent > 0 || found.Count > 0,
            $"lookup {targetNodeId}: {found.Count} candidate(s), requested {sent} bootstrap(s)");
    }

    public static async Task<NodeActionResult> StartServiceLookupAsync(
        string capability,
        CancellationToken cancellationToken = default)
    {
        capability = capability.Trim().ToLowerInvariant();
        if (!ServiceLookupProtocol.IsValidCapability(capability))
            return new NodeActionResult(false, "invalid service capability");
        await EnsureNodeStartedAsync(cancellationToken);
        CleanupServiceLookupState();

        var queryId = GenerateMessageId();
        var now = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
        var request = new ServiceLookupRequest(queryId, nodeId, capability, now);
        PendingServiceQueries[queryId] = new PendingServiceQuery(capability, now);
        var results = ServiceLookupResults.GetOrAdd(queryId,
            _ => new ConcurrentDictionary<string, ServiceLookupResponse>(StringComparer.OrdinalIgnoreCase));

        if (IsBootstrapMode)
            foreach (var response in BuildLocalServiceResponses(request))
                results[response.ProviderNodeId] = response;

        var bootstraps = NodeState.LoadBootstraps()
            .Where(item => !item.NodeId.Equals(nodeId, StringComparison.OrdinalIgnoreCase))
            .DistinctBy(PeerKnowledge.EndpointKey, StringComparer.OrdinalIgnoreCase)
            .ToList();
        var sent = 0;
        foreach (var contact in bootstraps)
            if (await SendServiceLookupRequestAsync(contact, request, cancellationToken)) sent++;

        NodeState.AppendEvent($"SERVICE_LOOKUP_START query={queryId} capability={capability} sent={sent}");
        var waitSeconds = Math.Clamp(NetworkRules.Load().ProbeTimeoutSeconds, 2, 10);
        await Task.Delay(TimeSpan.FromSeconds(waitSeconds), cancellationToken);
        var found = results.Values.OrderBy(item => item.ProviderNodeId, StringComparer.Ordinal).ToList();
        NodeState.AppendEvent($"SERVICE_LOOKUP_DONE query={queryId} capability={capability} results={found.Count}");
        var providers = found.Count == 0
            ? "none"
            : string.Join(", ", found.Select(item => $"{item.ProviderNodeId} {item.Ip}:{item.Port}"));
        return new NodeActionResult(sent > 0 || found.Count > 0,
            $"service lookup {queryId}: {found.Count} provider(s), requested {sent} bootstrap(s); {providers}");
    }

    public static async Task<NodeActionResult> StartResolveAsync(
        string targetNodeId,
        CancellationToken cancellationToken = default)
    {
        targetNodeId = targetNodeId.Trim().ToLowerInvariant();
        if (targetNodeId.Length != 32 || !targetNodeId.All(Uri.IsHexDigit))
            return new NodeActionResult(false, "invalid target node_id");
        await EnsureNodeStartedAsync(cancellationToken);
        CleanupLookupState();

        if (AndroidRouteManager.Find(targetNodeId) is { IsConnected: true } direct &&
            direct.IsDirectPeer(targetNodeId))
        {
            NodeState.AppendEvent($"RESOLVE_DONE target={targetNodeId} level=runtime next_hop={targetNodeId}");
            if (NetworkRules.Load().ForceRelay)
                _ = OpenAutoRelayAsync(targetNodeId, lifetime.Token);
            return new NodeActionResult(true, $"resolved direct runtime route to {targetNodeId}");
        }

        var latest = SeenLookups.OrderByDescending(item => item.Value)
            .Select(item => new { item.Key, Results = LookupResults.TryGetValue(item.Key, out var value) ? value : null })
            .FirstOrDefault(item => item.Results is not null && item.Results.Values.Any(result =>
                result.Found && result.TargetNodeId.Equals(targetNodeId, StringComparison.OrdinalIgnoreCase)));
        if (latest?.Results is null)
            return new NodeActionResult(false, $"no fresh lookup for {targetNodeId}; run lookup first");

        var all = latest.Results.Values.Where(item => item.Found &&
            item.TargetNodeId.Equals(targetNodeId, StringComparison.OrdinalIgnoreCase)).ToList();
        var knownNextHops = NodeState.LoadBootstraps().Concat(NodeState.LoadPeers())
            .GroupBy(item => item.NodeId, StringComparer.OrdinalIgnoreCase)
            .ToDictionary(group => group.Key, group => group.First(), StringComparer.OrdinalIgnoreCase);
        var usable = all.Where(item => item.Source is "runtime" or "bootstrap" or "peer")
            .Where(item => item.ReceivedViaNodeId.Equals(nodeId, StringComparison.OrdinalIgnoreCase) ||
                           AndroidRouteManager.Find(item.ReceivedViaNodeId) is { IsConnected: true } ||
                           knownNextHops.ContainsKey(item.ReceivedViaNodeId))
            .OrderBy(item => item.Live ? 1 : item.Source == "bootstrap" ? 2 : 3)
            .ThenByDescending(item => item.LastSeen)
            .ToList();

        if (usable.Count == 0)
        {
            var soft = all.Where(item => item.Source == "soft")
                .OrderByDescending(item => item.LastSeen).FirstOrDefault();
            if (soft is null) return new NodeActionResult(false, $"lookup has no usable route to {targetNodeId}");
            var check = await ProbeAsync(new BootstrapEntry(targetNodeId, soft.Ip, soft.Port), "soft", cancellationToken, requireDirect: true);
            NodeState.AppendEvent($"RESOLVE_SOFT_CHECK target={targetNodeId} endpoint={soft.Ip}:{soft.Port} replied={(check.Responded ? 1 : 0)}");
            return new NodeActionResult(false, check.Responded
                ? "soft candidate verified; repeat lookup and resolve"
                : "soft candidate did not answer; repeat lookup later");
        }

        var selected = usable[0];
        if (selected.ReceivedViaNodeId.Equals(nodeId, StringComparison.OrdinalIgnoreCase))
        {
            try
            {
                var targetSession = await GetOrConnectSessionAsync(
                    new BootstrapEntry(targetNodeId, selected.Ip, selected.Port), cancellationToken, requireDirect: true);
                AndroidRouteManager.Bind(targetNodeId, targetSession);
                NodeState.AppendEvent($"RESOLVE_DONE target={targetNodeId} level={ResolveLevel(selected)} next_hop={targetNodeId} observer={selected.ObserverNodeId}");
                if (NetworkRules.Load().ForceRelay)
                    _ = OpenAutoRelayAsync(targetNodeId, lifetime.Token);
                return new NodeActionResult(true, $"resolved {targetNodeId} directly via {selected.Source}");
            }
            catch (Exception ex) when (ex is not OperationCanceledException)
            {
                NodeState.AppendEvent($"RESOLVE_FAIL target={targetNodeId} direct_connect={ex.GetType().Name}");
                return new NodeActionResult(false, "selected local endpoint is not reachable");
            }
        }

        var via = AndroidRouteManager.Find(selected.ReceivedViaNodeId);
        if (via is null || !via.IsConnected)
        {
            if (!knownNextHops.TryGetValue(selected.ReceivedViaNodeId, out var viaContact))
                return new NodeActionResult(false, "selected next hop is no longer known");
            try { via = await GetOrConnectSessionAsync(viaContact, cancellationToken, requireDirect: true); }
            catch (Exception ex) when (ex is not OperationCanceledException)
            {
                NodeState.AppendEvent($"RESOLVE_FAIL target={targetNodeId} next_hop={selected.ReceivedViaNodeId} {ex.GetType().Name}");
                return new NodeActionResult(false, "selected next hop is unreachable");
            }
        }
        var resolveId = GenerateMessageId();
        var request = new ResolveRequest(resolveId, selected.QueryId, nodeId, targetNodeId,
            selected.ObserverNodeId, selected.Ip, selected.Port, selected.Source,
            DateTimeOffset.UtcNow.ToUnixTimeSeconds());
        var completion = new TaskCompletionSource<ResolveResponse>(TaskCreationOptions.RunContinuationsAsynchronously);
        PendingResolves[resolveId] = completion;
        PendingResolveRoutes[resolveId] = new PendingResolveRoute(
            targetNodeId, selected.ReceivedViaNodeId, DateTimeOffset.UtcNow.AddMinutes(5).ToUnixTimeSeconds());
        try
        {
            await via.SendAsync(BuildPacket(selected.ReceivedViaNodeId, "ROUTING", "RESOLVE_REQUEST", request.Serialize(), 2),
                cancellationToken, forceWeak: true);
            NodeState.AppendEvent($"RESOLVE_START id={resolveId} query={selected.QueryId} target={targetNodeId} level={ResolveLevel(selected)} next_hop={selected.ReceivedViaNodeId} observer={selected.ObserverNodeId}");
            var response = await completion.Task.WaitAsync(TimeSpan.FromSeconds(10), cancellationToken);
            if (response.Success) _ = StartPunchAsync(targetNodeId, lifetime.Token);
            return new NodeActionResult(response.Success,
                response.Success ? $"resolved {targetNodeId} via {selected.ReceivedViaNodeId}" : $"resolve failed: {response.Reason}");
        }
        catch (TimeoutException)
        {
            return new NodeActionResult(false, "resolve confirmation timed out");
        }
        finally
        {
            PendingResolves.TryRemove(resolveId, out _);
            PendingResolveRoutes.TryRemove(resolveId, out _);
        }
    }

    private static string ResolveLevel(LookupResponse response) =>
        response.Live ? "live-via" : response.Source == "bootstrap" ? "bootstrap" : "peer";

    public static async Task<NodeActionResult> StartPunchAsync(
        string targetNodeId, CancellationToken cancellationToken = default)
    {
        targetNodeId = targetNodeId.Trim().ToLowerInvariant();
        if (targetNodeId.Length != 32 || !targetNodeId.All(Uri.IsHexDigit))
            return new NodeActionResult(false, "invalid target node_id");
        await EnsureNodeStartedAsync(cancellationToken);
        if (NetworkRules.Load().ForceRelay)
            return await OpenAutoRelayAsync(targetNodeId, cancellationToken);
        if (PunchTransport.HasDirectRoute(targetNodeId))
            return new NodeActionResult(true, $"UDP direct route to {targetNodeId} is already active");
        var route = AndroidRouteManager.Find(targetNodeId);
        if (route is null || !route.IsConnected)
            return new NodeActionResult(false, "resolve route is required before punch");
        if (route.IsDirectPeer(targetNodeId))
            return new NodeActionResult(true, "target already has a direct TCP route");
        var representativeId = route.DirectPeerNodeId;
        var representative = route.DirectContact ?? route.KnownContact;
        if (representativeId is null || representative is null)
            return new NodeActionResult(false, "resolved next hop has no UDP endpoint");
        var observed = await PunchTransport.DiscoverAsync(representative, cancellationToken);
        if (observed is null) return await OpenAutoRelayAsync(targetNodeId, cancellationToken);
        var request = new PunchRequest(GenerateMessageId(), nodeId, targetNodeId,
            observed.Ip, observed.Port, observed.Ticket, DateTimeOffset.UtcNow.ToUnixTimeSeconds());
        await route.SendAsync(BuildPacket(targetNodeId, "ROUTING", "PUNCH_REQUEST", request.Serialize(), 2),
            cancellationToken, forceWeak: true);
        NodeState.AppendEvent($"PUNCH_REQUEST id={request.PunchId} target={targetNodeId} via={representativeId} observed={observed.Ip}:{observed.Port}");
        _ = MonitorPunchFallbackAsync(targetNodeId);
        return new NodeActionResult(true, $"UDP punch started: {request.PunchId}");
    }

    private static async Task MonitorPunchFallbackAsync(string targetNodeId)
    {
        if (!AutoRouteMonitors.TryAdd(targetNodeId, 0)) return;
        try
        {
            var seconds = (int)NetworkRules.Load().PunchAttemptSeconds;
            await Task.Delay(TimeSpan.FromSeconds(seconds + 1), lifetime.Token);
            if (!PunchTransport.HasDirectRoute(targetNodeId))
            {
                var result = await OpenAutoRelayAsync(targetNodeId, lifetime.Token);
                NodeState.AppendEvent($"PUNCH_FALLBACK_RELAY target={targetNodeId} success={(result.Success ? 1 : 0)} {result.Message}");
                if (result.Success) await FlushQueuedDeliveryAsync(targetNodeId);
            }
            else await FlushQueuedDeliveryAsync(targetNodeId);
        }
        catch (OperationCanceledException) { }
        finally { AutoRouteMonitors.TryRemove(targetNodeId, out _); }
    }

    private static async Task<bool> SubmitTransactionAsync(
        NodePacket packet, CancellationToken cancellationToken, bool forceWeak = false)
    {
        PersistentTransactionQueue.Enqueue(packet, forceWeak);
        PendingAcks[packet.Id] = packet;
        var delivered = await ReplyPacketAsync(packet.To, packet, cancellationToken, forceWeak);
        PersistentTransactionQueue.MarkAttempt(packet.Id);
        if (!delivered)
        {
            NodeState.AppendEvent($"AUTO_ROUTE_QUEUE id={packet.Id} target={packet.To}");
            _ = RecoverAutomaticRouteAsync(packet.To);
        }
        return delivered;
    }

    private static async Task RecoverAutomaticRouteAsync(string targetNodeId)
    {
        if (!AutoRouteRecoveries.TryAdd(targetNodeId, 0)) return;
        try
        {
            if (AndroidRouteManager.Find(targetNodeId) is not { IsConnected: true })
            {
                var lookup = await StartLookupAsync(targetNodeId, "automatic-delivery", lifetime.Token);
                if (!lookup.Success) return;
                var resolve = await StartResolveAsync(targetNodeId, lifetime.Token);
                if (!resolve.Success) return;
            }
            else
            {
                await StartPunchAsync(targetNodeId, lifetime.Token);
            }

            var deadline = DateTimeOffset.UtcNow.AddSeconds(
                NetworkRules.Load().PunchAttemptSeconds + 15);
            while (DateTimeOffset.UtcNow < deadline && !lifetime.IsCancellationRequested)
            {
                if (PunchTransport.HasDirectRoute(targetNodeId) ||
                    AutoRelayByPeer.TryGetValue(targetNodeId, out var id) &&
                    AutoRelayCircuits.TryGetValue(id, out var circuit) && circuit.Active ||
                    AndroidRouteManager.Find(targetNodeId) is { IsConnected: true } direct && direct.IsDirectPeer(targetNodeId) &&
                    !PunchTransport.ForceRelay)
                {
                    await FlushQueuedDeliveryAsync(targetNodeId);
                    return;
                }
                await Task.Delay(500, lifetime.Token);
            }
        }
        catch (OperationCanceledException) { }
        finally { AutoRouteRecoveries.TryRemove(targetNodeId, out _); }
    }

    private static async Task FlushQueuedDeliveryAsync(string targetNodeId)
    {
        foreach (var queued in PersistentTransactionQueue.ClaimDue(
                     DateTimeOffset.UtcNow.ToUnixTimeSeconds(), targetNodeId, 50))
        {
            var item = queued.Packet;
            if (!await ReplyPacketAsync(
                    targetNodeId, item, lifetime.Token, queued.ForceWeak,
                    Math.Max(0, queued.Attempts))) continue;
            PendingAcks[item.Id] = item;
            NodeState.AppendEvent($"AUTO_ROUTE_FLUSH id={item.Id} target={targetNodeId}");
        }
    }

    private static async Task TransactionLoopAsync(CancellationToken cancellationToken)
    {
        while (!cancellationToken.IsCancellationRequested)
        {
            foreach (var queued in PersistentTransactionQueue.ClaimDue(
                         DateTimeOffset.UtcNow.ToUnixTimeSeconds()))
            {
                var packet = queued.Packet;
                PendingAcks[packet.Id] = packet;
                var delivered = await ReplyPacketAsync(
                    packet.To, packet, cancellationToken, queued.ForceWeak,
                    Math.Max(0, queued.Attempts));
                if (!delivered) _ = RecoverAutomaticRouteAsync(packet.To);
            }
            await Task.Delay(TimeSpan.FromSeconds(2), cancellationToken);
        }
    }

    public static async Task<NodeActionResult> ReloadFromStorageAsync(
        CancellationToken cancellationToken = default)
    {
        await StopAsync(cancellationToken);
        await StartupGate.WaitAsync(cancellationToken);
        try
        {
            await EnsureNodeStartedAsync(cancellationToken);
            NodeState.AppendEvent($"CORE_RELOADED node={nodeId}");
        }
        finally
        {
            StartupGate.Release();
        }

        return await StartBootstrapDiscoveryAsync(cancellationToken);
    }

    public static async Task StopAsync(CancellationToken cancellationToken = default)
    {
        await StartupGate.WaitAsync(cancellationToken);
        try
        {
            await SystemTunnel.Current.StopAsync();
            await RelayTrafficService.StopSocksAsync();
            RelayService.Stop();
            await SeedService.StopHttpAsync(preserveEnabledSetting: true);
            listener?.Stop();
            listener = null;
            LanDiscoveryService.Stop();
            lifetime.Cancel();
            await PunchTransport.StopAsync();
            AndroidRouteManager.Reset();
            PendingAcks.Clear();
            foreach (var pending in PendingProbes.Values) pending.Completion.TrySetCanceled();
            PendingProbes.Clear();
            ActiveArtifactTransfers.Clear();
            ActiveLanProbes.Clear();
            SeenLookups.Clear();
            LookupReversePaths.Clear();
            LookupForwardPaths.Clear();
            LookupResults.Clear();
            ServiceProviders.Clear();
            PendingServiceQueries.Clear();
            ServiceLookupResults.Clear();
            ResolveReversePaths.Clear();
            foreach (var pending in PendingResolves.Values) pending.TrySetCanceled();
            PendingResolves.Clear();
            PendingResolveRoutes.Clear();
            PunchReversePaths.Clear();
            AutoRelayCircuits.Clear();
            AutoRelayByPeer.Clear();
            foreach (var pending in PendingAutoRelays.Values) pending.TrySetCanceled();
            PendingAutoRelays.Clear();
            AutoRouteMonitors.Clear();
            AutoRouteRecoveries.Clear();
            nodeId = string.Empty;
            listenPort = 0;
            var stoppingAcceptTask = acceptTask;
            acceptTask = null;
            var stoppingRefreshTask = refreshTask;
            refreshTask = null;
            var stoppingTransactionTask = transactionTask;
            transactionTask = null;
            var stoppingProgramBusTask = programBusTask;
            programBusTask = null;
            if (stoppingAcceptTask is not null)
            {
                try { await stoppingAcceptTask.WaitAsync(TimeSpan.FromSeconds(2), cancellationToken); }
                catch (OperationCanceledException) { }
                catch (TimeoutException) { }
            }
            if (stoppingRefreshTask is not null)
            {
                try { await stoppingRefreshTask.WaitAsync(TimeSpan.FromSeconds(2), cancellationToken); }
                catch (OperationCanceledException) { }
                catch (TimeoutException) { }
            }
            if (stoppingTransactionTask is not null)
            {
                try { await stoppingTransactionTask.WaitAsync(TimeSpan.FromSeconds(2), cancellationToken); }
                catch (OperationCanceledException) { }
                catch (TimeoutException) { }
            }
            if (stoppingProgramBusTask is not null)
            {
                try { await stoppingProgramBusTask.WaitAsync(TimeSpan.FromSeconds(2), cancellationToken); }
                catch (OperationCanceledException) { }
                catch (TimeoutException) { }
            }
            ProgramBus.Close();
            lifetime.Dispose();
            lifetime = new CancellationTokenSource();
        }
        finally
        {
            StartupGate.Release();
        }
    }

    private static async Task EnsureNodeStartedAsync(CancellationToken cancellationToken)
    {
        if (!string.IsNullOrEmpty(nodeId))
        {
            return;
        }

        nodeId = NodeState.LoadOrCreate().NodeId;
        var busNow = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
        if (!ProgramBus.Open(ProgramBusPath, out var busError) ||
            !ProgramBus.PublishRuntimeValue("local-node-id", nodeId, busNow, out busError))
        {
            NodeState.AppendEvent($"PROGRAM_BUS_START_FAIL {busError}");
        }
        else
        {
            NodeState.AppendEvent($"PROGRAM_BUS_START native-sqlite=1 path={ProgramBusPath}");
        }
        NodeShutdownService.ResetAfterStart();
        var artifactResult = await SelfArtifactStore.RegisterInstalledAsync(nodeId, cancellationToken);
        if (!artifactResult.Success)
        {
            NodeState.AppendEvent("TRANSPORT_START artifact registration failed");
        }

        StartListener();
        if (listenPort > 0)
            PunchTransport.Start(nodeId, listenPort, OnPunchPacketAsync, lifetime.Token);
        LanDiscoveryService.Start(nodeId, listenPort);
        var seedResult = await SeedService.InitializeAsync(nodeId, listenPort, cancellationToken);
        if (!seedResult.Success)
        {
            NodeState.AppendEvent("SEED_START_FAIL " + seedResult.Message);
        }

        NodeState.AppendEvent($"TRANSPORT_STARTED port={listenPort} role=slave");
        refreshBootstrapCursor = 0;
        refreshTask = Task.Run(() => RefreshLoopAsync(lifetime.Token), CancellationToken.None);
        transactionTask = Task.Run(() => TransactionLoopAsync(lifetime.Token), CancellationToken.None);
        if (ProgramBus.IsOpen)
        {
            programBusTask = Task.Run(() => ProgramBusLoopAsync(lifetime.Token), CancellationToken.None);
            _ = Task.Run(async () =>
            {
                try { await StartServiceLookupAsync("chess-arbiter/v1", lifetime.Token); }
                catch (OperationCanceledException) { }
                catch (Exception ex)
                {
                    NodeState.AppendEvent($"CHESS_ARBITER_LOOKUP_FAIL {ex.GetType().Name}: {ex.Message}");
                }
            }, CancellationToken.None);
        }
    }

    private static async Task ProgramBusLoopAsync(CancellationToken cancellationToken)
    {
        var consumerId = "android-node-" + nodeId;
        while (!cancellationToken.IsCancellationRequested)
        {
            var outbound = ProgramBus.ClaimOutbound(consumerId,
                DateTimeOffset.UtcNow.ToUnixTimeSeconds(), out var busError);
            if (outbound is null)
            {
                if (busError.Length > 0) NodeState.AppendEvent($"PROGRAM_BUS_CLAIM_FAIL {busError}");
                await Task.Delay(500, cancellationToken);
                continue;
            }

            var peerIsValid = ProgramWireProtocol.IsValidToken(outbound.PeerNodeId);
            var serialized = ProgramWireProtocol.TrySerialize(outbound.Message, out var wire, out var wireError);
            if (!peerIsValid || !serialized)
            {
                var reason = wireError.Length > 0 ? wireError : "invalid peer node id";
                ProgramBus.FailOutbound(outbound.Message.MessageId,
                    DateTimeOffset.UtcNow.ToUnixTimeSeconds(), reason, out _);
                NodeState.AppendEvent($"PROGRAM_TX_REJECT id={outbound.Message.MessageId} {reason}");
                continue;
            }

            try
            {
                var packet = BuildPacket(outbound.PeerNodeId, "DATA", "CHAT", wire, 5);
                var delivered = await SubmitTransactionAsync(packet, cancellationToken);
                ProgramBus.CompleteOutbound(outbound.Message.MessageId,
                    DateTimeOffset.UtcNow.ToUnixTimeSeconds(), out var completeError);
                NodeState.AppendEvent($"PROGRAM_TX id={outbound.Message.MessageId} peer={outbound.PeerNodeId} " +
                    $"command={outbound.Message.Command} immediate={(delivered ? 1 : 0)}");
                if (completeError.Length > 0)
                    NodeState.AppendEvent($"PROGRAM_BUS_COMPLETE_FAIL id={outbound.Message.MessageId} {completeError}");
            }
            catch (OperationCanceledException) { throw; }
            catch (Exception ex)
            {
                ProgramBus.FailOutbound(outbound.Message.MessageId,
                    DateTimeOffset.UtcNow.ToUnixTimeSeconds(), ex.Message, out _);
                NodeState.AppendEvent($"PROGRAM_TX_FAIL id={outbound.Message.MessageId} {ex.GetType().Name}: {ex.Message}");
            }
        }
    }

    private static void StartListener()
    {
        foreach (var port in new[] { 40127, 40128, 40129, 40130 })
        {
            try
            {
                listener = new TcpListener(IPAddress.Any, port);
                listener.Start();
                listenPort = port;
                acceptTask = AcceptLoopAsync(listener, lifetime.Token);
                return;
            }
            catch (SocketException)
            {
                listener?.Stop();
                listener = null;
            }
        }

        listenPort = 0;
        NodeState.AppendEvent("LISTENER_FAIL ports=40127..40130");
    }

    private static async Task AcceptLoopAsync(TcpListener activeListener, CancellationToken cancellationToken)
    {
        while (!cancellationToken.IsCancellationRequested)
        {
            try
            {
                var client = await activeListener.AcceptTcpClientAsync(cancellationToken);
                client.NoDelay = true;
                if (await IsPackageStreamAsync(client, cancellationToken))
                {
                    _ = ReceiveArtifactStreamSafeAsync(client, cancellationToken);
                    continue;
                }

                var session = new NodeSession(client, null, OnPacketAsync, OnSessionClosed);
                session.Start(cancellationToken);
                NodeState.AppendEvent($"CONNECTION_ACCEPT {session.RemoteIp}:{session.RemotePort}");
            }
            catch (OperationCanceledException)
            {
                return;
            }
            catch (Exception ex)
            {
                NodeState.AppendEvent($"LISTENER_ERROR {ex.GetType().Name}: {ex.Message}");
                await Task.Delay(1000, cancellationToken);
            }
        }
    }

    private static async Task<IReadOnlyList<ProbeResult>> ProbeAllAsync(
        IReadOnlyList<BootstrapEntry> contacts,
        string source,
        CancellationToken cancellationToken)
    {
        if (contacts.Count == 0)
        {
            return Array.Empty<ProbeResult>();
        }

        var distinct = contacts
            .Where(contact => contact.NodeId != nodeId)
            .DistinctBy(PeerKnowledge.EndpointKey, StringComparer.OrdinalIgnoreCase)
            .ToList();
        return await Task.WhenAll(distinct.Select(contact => ProbeAsync(contact, source, cancellationToken)));
    }

    private static async Task RefreshLoopAsync(CancellationToken cancellationToken)
    {
        var nextBootstrap = DateTimeOffset.UtcNow;
        var nextPeers = DateTimeOffset.UtcNow.AddSeconds(30);
        var nextSoft = DateTimeOffset.UtcNow.AddMinutes(1);
        while (!cancellationToken.IsCancellationRequested)
        {
            try
            {
                if (IsBootstrapMode)
                {
                    var nowDisabled = DateTimeOffset.UtcNow;
                    nextBootstrap = nowDisabled.Add(Jitter(TimeSpan.FromSeconds(10)));
                    nextPeers = nowDisabled.Add(Jitter(TimeSpan.FromMinutes(5)));
                    nextSoft = nowDisabled.Add(Jitter(TimeSpan.FromMinutes(30)));
                    await Task.Delay(TimeSpan.FromSeconds(1), cancellationToken);
                    continue;
                }

                var now = DateTimeOffset.UtcNow;
                if (now >= nextBootstrap)
                {
                    await RefreshBootstrapPresenceAsync(cancellationToken);
                    nextBootstrap = DateTimeOffset.UtcNow.Add(Jitter(TimeSpan.FromSeconds(10)));
                }
                if (!IsBootstrapMode && now >= nextPeers)
                {
                    var peers = NodeState.LoadRefreshPeers(10);
                    var results = await ProbeRefreshBatchAsync(peers, "peer", cancellationToken);
                    NodeState.AppendEvent($"REFRESH_PEERS replied={results.Count(item => item.Responded)}/{peers.Count}");
                    nextPeers = DateTimeOffset.UtcNow.Add(Jitter(TimeSpan.FromMinutes(5)));
                }
                if (!IsBootstrapMode && now >= nextSoft)
                {
                    var soft = NodeState.LoadRefreshSoftPeers(10);
                    var results = await ProbeRefreshBatchAsync(soft, "soft", cancellationToken);
                    NodeState.AppendEvent($"REFRESH_SOFT replied={results.Count(item => item.Responded)}/{soft.Count}");
                    nextSoft = DateTimeOffset.UtcNow.Add(Jitter(TimeSpan.FromMinutes(30)));
                }
                await Task.Delay(TimeSpan.FromSeconds(1), cancellationToken);
            }
            catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested) { break; }
            catch (Exception ex)
            {
                NodeState.AppendEvent($"REFRESH_FAIL {ex.GetType().Name}: {ex.Message}");
                await Task.Delay(TimeSpan.FromSeconds(5), cancellationToken);
            }
        }
    }

    private static async Task RefreshBootstrapPresenceAsync(CancellationToken cancellationToken)
    {
        var bootstraps = NodeState.LoadBootstraps()
            .Where(item => !item.NodeId.Equals(nodeId, StringComparison.OrdinalIgnoreCase))
            .DistinctBy(PeerKnowledge.EndpointKey, StringComparer.OrdinalIgnoreCase).ToList();
        if (bootstraps.Count == 0) return;
        var selected = new List<BootstrapEntry>();
        for (var i = 0; i < Math.Min(3, bootstraps.Count); i++)
            selected.Add(bootstraps[(refreshBootstrapCursor + i) % bootstraps.Count]);
        refreshBootstrapCursor = (refreshBootstrapCursor + selected.Count) % bootstraps.Count;
        var sent = 0;
        foreach (var contact in selected)
        {
            if (IsBootstrapMode) break;
            try
            {
                var session = await GetOrConnectSessionAsync(contact, cancellationToken, requireDirect: true);
                var packet = BuildPacket(contact.NodeId, "CONTROL", "REFRESH_REQUEST",
                    $"sent_at={DateTimeOffset.UtcNow.ToUnixTimeSeconds()}\ncapabilities={CapabilitiesString()}", 1);
                await SendInitialPacketAsync(session, packet, cancellationToken, forceWeak: true);
                sent++;
            }
            catch (Exception ex) when (ex is not OperationCanceledException)
            {
                NodeState.AppendEvent($"REFRESH_BOOTSTRAP_FAIL peer={contact.NodeId} {ex.GetType().Name}");
            }
        }
        NodeState.AppendEvent($"REFRESH_BOOTSTRAP sent={sent}/{selected.Count}");
    }

    private static async Task<IReadOnlyList<ProbeResult>> ProbeRefreshBatchAsync(
        IReadOnlyList<BootstrapEntry> contacts, string source, CancellationToken cancellationToken)
    {
        var results = new List<ProbeResult>();
        foreach (var contact in contacts.DistinctBy(PeerKnowledge.EndpointKey, StringComparer.OrdinalIgnoreCase))
        {
            if (IsBootstrapMode || cancellationToken.IsCancellationRequested) break;
            results.Add(await ProbeAsync(contact, source, cancellationToken));
        }
        return results;
    }

    private static TimeSpan Jitter(TimeSpan interval)
    {
        var factor = 0.8 + Random.Shared.NextDouble() * 0.4;
        return TimeSpan.FromMilliseconds(Math.Max(1000, interval.TotalMilliseconds * factor));
    }

    private static async Task<ProbeResult> ProbeAsync(
        BootstrapEntry contact,
        string source,
        CancellationToken cancellationToken,
        bool requireDirect = false)
    {
        NodeSession? session = null;
        string? requestId = null;
        try
        {
            session = await GetOrConnectSessionAsync(contact, cancellationToken, requireDirect);
            var request = BuildBootstrapRequest(contact.NodeId);
            requestId = request.Id;
            var completion = new TaskCompletionSource<ProbeResponse>(TaskCreationOptions.RunContinuationsAsynchronously);
            PendingProbes[request.Id] = new PendingProbe(contact, source, completion);
            await SendInitialPacketAsync(session, request, cancellationToken, forceWeak: true);
            NodeState.AppendEvent($"BOOTSTRAP_REQUEST_SENT source={source} peer={contact.NodeId}");

            var hello = BuildHello(contact.NodeId);
            if (!await ReplyPacketAsync(contact.NodeId, hello, cancellationToken, forceWeak: true))
            {
                await SendInitialPacketAsync(session, hello, cancellationToken, forceWeak: true);
            }

            PendingAcks[hello.Id] = hello;
            NodeState.AppendEvent($"HELLO_SENT peer={contact.NodeId}");

            ProbeResponse? probeResponse = null;
            try
            {
                probeResponse = await completion.Task.WaitAsync(
                    TimeSpan.FromSeconds(NetworkRules.Load().ProbeTimeoutSeconds), cancellationToken);
            }
            catch (TimeoutException) { }
            finally
            {
                PendingProbes.TryRemove(request.Id, out _);
            }
            var responded = probeResponse is not null;
            if (responded)
            {
                NodeState.RecordBootstrapProbeSuccess(contact, source, probeResponse!.AdvertisesBootstrap);
            }
            else
            {
                NodeState.AppendEvent($"CONTACT_NO_REPLY source={source} peer={contact.NodeId}");
                NodeState.RecordBootstrapProbeFailure(contact, source);
            }

            return new ProbeResult(contact, true, responded);
        }
        catch (OperationCanceledException) when (!cancellationToken.IsCancellationRequested)
        {
            NodeState.AppendEvent($"CONTACT_TIMEOUT source={source} {contact.Ip}:{contact.Port}");
            NodeState.RecordBootstrapProbeFailure(contact, source);
            return new ProbeResult(contact, session is not null, false);
        }
        catch (OperationCanceledException)
        {
            throw;
        }
        catch (Exception ex)
        {
            NodeState.AppendEvent($"CONTACT_FAIL source={source} {contact.Ip}:{contact.Port} {ex.GetType().Name}: {ex.Message}");
            NodeState.RecordBootstrapProbeFailure(contact, source);
            return new ProbeResult(contact, false, false);
        }
        finally
        {
            if (requestId is not null) PendingProbes.TryRemove(requestId, out _);
        }
    }

    private static async Task<NodeSession> GetOrConnectSessionAsync(
        BootstrapEntry contact,
        CancellationToken cancellationToken,
        bool requireDirect = false)
    {
        if (AndroidRouteManager.Find(contact.NodeId) is { IsConnected: true } known &&
            known.IsDirectPeer(contact.NodeId) && known.MatchesKnownEndpoint(contact))
        {
            return known;
        }

        using var timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
        timeout.CancelAfter(TimeSpan.FromSeconds(6));
        var client = new TcpClient { NoDelay = true };
        await client.ConnectAsync(contact.Ip, contact.Port, timeout.Token);

        var session = new NodeSession(client, contact, OnPacketAsync, OnSessionClosed);
        session.Start(lifetime.Token);
        NodeState.AppendEvent($"CONNECTION_OPEN {contact.NodeId} {contact.Ip}:{contact.Port}");
        return session;
    }

    private static async Task<bool> WaitForResponseAsync(Task<bool> response, CancellationToken cancellationToken)
    {
        try
        {
            return await response.WaitAsync(TimeSpan.FromSeconds(6), cancellationToken);
        }
        catch (TimeoutException)
        {
            return false;
        }
    }

    private static Task OnPacketAsync(NodeSession session, NodePacket packet, CancellationToken cancellationToken) =>
        OnPacketCoreAsync(session, packet, null, cancellationToken);

    private static Task OnPunchPacketAsync(
        NodePacket packet, BootstrapEntry sender, CancellationToken cancellationToken) =>
        OnPacketCoreAsync(null, packet, sender, cancellationToken);

    private static async Task OnPacketCoreAsync(
        NodeSession? session, NodePacket packet, BootstrapEntry? punchSender,
        CancellationToken cancellationToken, bool relayed = false)
    {
        if (string.IsNullOrWhiteSpace(packet.From) || string.IsNullOrWhiteSpace(packet.Id))
        {
            NodeState.AppendEvent("PACKET_REJECT missing from/id");
            return;
        }

        var sender = relayed
            ? new BootstrapEntry(packet.From, "0.0.0.0", 1)
            : punchSender ?? BuildSender(session!, packet);
        var direct = !relayed && (punchSender is not null || packet.Hops == 0 && session!.TryClaimDirectPeer(packet.From));
        if (direct)
        {
            session?.RememberDirectContact(sender);
            if (session is not null) AndroidRouteManager.Bind(packet.From, session);
            NodeState.ObserveDirectPeer(sender);
        }
        NodeState.AppendEvent(
            $"RECV {packet.Category}/{packet.Type} from={packet.From} route={(relayed ? "auto-relay" : session is null ? "udp:" + sender.Ip + ":" + sender.Port : session.RemoteIp + ":" + session.RemotePort)} payload={PreviewPayload(packet.Payload)}");

        if (packet.Category == "CONTROL" && packet.Type == "ACK")
        {
            var matched = PendingAcks.TryRemove(packet.Payload, out _);
            var completed = PersistentTransactionQueue.Complete(packet.Payload);
            NodeState.AppendEvent($"ACK_RECV id={packet.Payload} matched={matched} durable={completed}");
            return;
        }

        if (packet.Category == "CONTROL" && packet.Type == "ACK_RECOVERY_REQUIRED")
        {
            if (packet.From.Equals(nodeId, StringComparison.OrdinalIgnoreCase) ||
                !TryBeginCryptoRecovery(packet.From))
            {
                NodeState.AppendEvent($"CRYPTO_RECOVERY_SUPPRESS peer={packet.From}");
                return;
            }

            if (string.Compare(nodeId, packet.From, StringComparison.Ordinal) > 0)
            {
                var delegated = BuildPacket(
                    packet.From, "CONTROL", "ACK_RECOVERY_REQUIRED",
                    "delegate_to_coordinator", 1);
                if (await ReplyPacketAsync(packet.From, delegated, cancellationToken, forceWeak: true))
                    NodeState.AppendEvent($"CRYPTO_RECOVERY_DELEGATE peer={packet.From}");
                return;
            }

            var token = Convert.ToHexString(RandomNumberGenerator.GetBytes(16)).ToLowerInvariant();
            var rekey = BuildPacket(packet.From, "CONTROL", "CRYPTO_REKEY", token, 1);
            if (await ReplyPacketAsync(packet.From, rekey, cancellationToken, forceWeak: true))
            {
                NodeCryptoState.SetRecoverySecret(packet.From, token);
                NodeState.AppendEvent($"CRYPTO_REKEY_TX peer={packet.From} coordinator={nodeId}");
                await FlushQueuedDeliveryAsync(packet.From);
            }
            return;
        }

        if (packet.Category == "CONTROL" && packet.Type == "CRYPTO_REKEY")
        {
            if (string.Compare(packet.From, nodeId, StringComparison.Ordinal) >= 0)
            {
                NodeState.AppendEvent(
                    $"CRYPTO_REKEY_REJECT peer={packet.From} coordinator={nodeId}");
                return;
            }
            var token = packet.Payload.Trim();
            if (token.Length > 0)
            {
                NodeCryptoState.SetRecoverySecret(packet.From, token);
                NodeState.AppendEvent($"CRYPTO_REKEY_RX peer={packet.From}");
            }
            return;
        }

        if (packet.Category == "CONTROL" && packet.Type == "CRYPTO_OFFER")
        {
            var offer = ParseControlField(packet.Payload, "offer");
            if (offer.Length > 0)
            {
                var accepted = NodeCryptoState.AcceptSecretOffer(packet.From, offer);
                NodeState.AppendEvent(accepted.Status);
                if (accepted.Success)
                {
                    var accept = BuildPacket(packet.From, "CONTROL", "CRYPTO_ACCEPT", $"nonce:{accepted.Nonce}\n", 2);
                    if (await ReplyPacketAsync(packet.From, accept, cancellationToken, forceWeak: true))
                    {
                        NodeState.AppendEvent($"CRYPTO_ACCEPT_TX peer={packet.From}");
                    }
                }
            }
            return;
        }

        if (packet.Category == "CONTROL" && packet.Type == "CRYPTO_ACCEPT")
        {
            var nonce = ParseControlField(packet.Payload, "nonce");
            if (nonce.Length > 0)
            {
                NodeState.AppendEvent(NodeCryptoState.CompleteSecretAccept(packet.From, nonce));
                var cryptoState = NodeCryptoState.GetPeerState(packet.From);
                if (cryptoState.OutboundStrong && cryptoState.PendingWordHash.Length == 0)
                {
                    var retried = await RetryAllMailAsync(cancellationToken);
                    retried += await RetryAllMailReceiptsAsync(cancellationToken);
                    await FlushQueuedDeliveryAsync(packet.From);
                    if (retried > 0)
                    {
                        NodeState.AppendEvent($"MAIL_RETRY_AFTER_CRYPTO {retried}");
                    }
                }
            }
            return;
        }

        if (packet.Category == "CONTROL" && packet.Type == "CRYPTO_BLOCK")
        {
            var secondsText = ParseControlField(packet.Payload, "seconds");
            if (ulong.TryParse(secondsText, out var blockSeconds) && blockSeconds > 0)
            {
                NodeState.AppendEvent(NodeCryptoState.ApplySecretBlock(packet.From, blockSeconds, "CRYPTO_BLOCK_RX"));
                var ack = BuildPacket(packet.From, "CONTROL", "CRYPTO_BLOCK_ACK", $"seconds:{blockSeconds}\n", 2);
                if (await ReplyPacketAsync(packet.From, ack, cancellationToken, forceWeak: true))
                {
                    NodeState.AppendEvent($"CRYPTO_BLOCK_ACK_TX peer={packet.From}");
                }
            }
            return;
        }

        if (packet.Category == "CONTROL" && packet.Type == "CRYPTO_BLOCK_ACK")
        {
            var secondsText = ParseControlField(packet.Payload, "seconds");
            if (ulong.TryParse(secondsText, out var blockSeconds) && blockSeconds > 0)
            {
                NodeState.AppendEvent(NodeCryptoState.ApplySecretBlock(packet.From, blockSeconds, "CRYPTO_BLOCK_ACK_RX"));
            }
            return;
        }

        var needsAck = NeedsAck(packet);
        var duplicate = RememberInboundPacket(packet.Id);
        if (needsAck)
        {
            if (await ReplyPacketAsync(packet.From, BuildAck(packet), cancellationToken, forceWeak: IsDiscoveryControl(packet)))
            {
                NodeState.AppendEvent($"ACK_SEND id={packet.Id}");
            }
        }

        if (duplicate)
        {
            NodeState.AppendEvent($"DROP_DUPLICATE id={packet.Id} from={packet.From}");
            return;
        }

        if (packet.Category == "CONTROL" && packet.Type == "BOOTSTRAP_RESPONSE")
        {
            if (packet.Hops != 0) return;
            var sourceNodeId = session?.DirectPeerNodeId ?? packet.From;
            var saved = NodeState.SaveSuggestedPeers(packet.Payload, sourceNodeId);
            if (TryTakePendingProbe(session, packet, out var pending, out var correlation))
            {
                var capabilities = ParseControlField(packet.Payload, "capabilities")
                    .Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
                pending.Completion.TrySetResult(new ProbeResponse(
                    capabilities.Contains("bootstrap", StringComparer.OrdinalIgnoreCase)));
                NodeState.AppendEvent($"BOOTSTRAP_RESPONSE_MATCH peer={packet.From} correlation={correlation}");
                await SendPeersAsync(packet.From, cancellationToken);
            }
            else
            {
                NodeState.AppendEvent($"BOOTSTRAP_RESPONSE_UNMATCHED peer={packet.From}");
            }
            NodeState.AppendEvent($"BOOTSTRAP_RESPONSE peers={saved.Parsed} added={saved.Added}");
            return;
        }

        if (packet.Category == "CONTROL" && packet.Type == "BOOTSTRAP_REQUEST")
        {
            if (packet.Hops == 0)
            {
                NodeState.ObserveBootstrapRequester(sender);
                RememberServiceCapabilities(sender, packet.Payload);
                var contacts = NodeState.LoadPeers().Select(peer => peer.ToString());
                var payload = $"reply_to={packet.Id}\ncapabilities={CapabilitiesString()}\n" +
                              string.Join("\n", contacts);
                var response = BuildPacket(packet.From, "CONTROL", "BOOTSTRAP_RESPONSE", payload, 2);
                if (await ReplyPacketAsync(packet.From, response, cancellationToken, forceWeak: true))
                {
                    NodeState.AppendEvent($"BOOTSTRAP_RESPONSE {packet.From}");
                }
            }

            return;
        }

        if (packet.Category == "CONTROL" && packet.Type == "REFRESH_REQUEST")
        {
            if (packet.Hops == 0)
            {
                RememberServiceCapabilities(sender, ParseControlField(packet.Payload, "capabilities"));
                var response = BuildPacket(packet.From, "CONTROL", "REFRESH_RESPONSE",
                    $"reply_to={packet.Id}\nreceived_at={DateTimeOffset.UtcNow.ToUnixTimeSeconds()}", 1);
                if (await ReplyPacketAsync(packet.From, response, cancellationToken, forceWeak: true))
                    NodeState.AppendEvent($"REFRESH_RESPONSE peer={packet.From}");
            }
            return;
        }

        if (packet.Category == "CONTROL" && packet.Type == "SERVICE_LOOKUP_REQUEST")
        {
            if (packet.Hops == 0)
                await HandleServiceLookupRequestAsync(packet, sender, cancellationToken);
            return;
        }

        if (packet.Category == "CONTROL" && packet.Type == "SERVICE_LOOKUP_RESPONSE")
        {
            if (packet.Hops == 0)
                HandleServiceLookupResponse(packet, sender);
            return;
        }

        if (packet.Category == "CONTROL" && packet.Type == "REFRESH_RESPONSE")
        {
            if (packet.Hops == 0)
                NodeState.AppendEvent($"REFRESH_CONFIRMED peer={packet.From}");
            return;
        }

        if (packet.Category == "CONTROL" && packet.Type == "HELLO")
        {
            var role = ParseHelloRole(packet.Payload);
            NodeState.ApplyHelloRole(sender, role);
            if (IsBootstrapMode && TryParseHelloArtifact(packet.Payload, out var announced) &&
                !SelfArtifactStore.LoadArtifacts().Any(item =>
                    string.Equals(item.Hash, announced.Hash, StringComparison.Ordinal)))
            {
                var interest = BuildPacket(packet.From, "CONTROL", "ARTIFACT_INTEREST", announced.Hash, 2);
                if (await ReplyPacketAsync(packet.From, interest, cancellationToken))
                {
                    PendingAcks[interest.Id] = interest;
                    NodeState.AppendEvent($"ARTIFACT_INTEREST_SENT peer={packet.From} hash={announced.Hash}");
                }
            }

            await SendPeersAsync(packet.From, cancellationToken);
            return;
        }

        if (packet.Category == "ROUTING" && packet.Type == "PEERS")
        {
            if (packet.Hops != 0) return;
            var sourceNodeId = session?.DirectPeerNodeId ?? packet.From;
            var saved = NodeState.SaveSuggestedPeers(packet.Payload, sourceNodeId);
            NodeState.AppendEvent($"PEERS_RECV parsed={saved.Parsed} added={saved.Added}");
            return;
        }

        if (packet.Category == "ROUTING" && packet.Type == "LOOKUP_REQUEST")
        {
            if (packet.Hops != 0) return;
            await HandleLookupRequestAsync(packet, cancellationToken);
            return;
        }

        if (packet.Category == "ROUTING" && packet.Type == "LOOKUP_RESPONSE")
        {
            if (packet.Hops != 0) return;
            await HandleLookupResponseAsync(packet, cancellationToken);
            return;
        }

        if (packet.Category == "ROUTING" && packet.Type == "RESOLVE_REQUEST")
        {
            if (packet.Hops != 0) return;
            await HandleResolveRequestAsync(packet, cancellationToken);
            return;
        }

        if (packet.Category == "ROUTING" && packet.Type == "RESOLVE_RESPONSE")
        {
            if (packet.Hops != 0 || session is null) return;
            await HandleResolveResponseAsync(session, packet, cancellationToken);
            return;
        }

        if (packet.Category == "ROUTING" && packet.Type == "PUNCH_REQUEST")
        {
            if (packet.Hops != 0 || session is null) return;
            await HandlePunchRequestAsync(session, packet, sender, cancellationToken);
            return;
        }

        if (packet.Category == "ROUTING" && packet.Type == "PUNCH_READY")
        {
            if (packet.Hops != 0 || session is null) return;
            await HandlePunchReadyAsync(session, packet, cancellationToken);
            return;
        }

        if (packet.Category == "ROUTING" && packet.Type is
            AutoRelayProtocol.Open or AutoRelayProtocol.OpenOk or AutoRelayProtocol.Data or AutoRelayProtocol.Close)
        {
            if (packet.Hops != 0 || session is null) return;
            await HandleAutoRelayAsync(session, packet, cancellationToken);
            return;
        }

        if (packet.Category == "CONTROL" && packet.Type == "ARTIFACT_INTEREST")
        {
            var hash = packet.Payload.Trim();
            _ = SendArtifactStreamSafeAsync(sender, hash, lifetime.Token);
            return;
        }

        if (packet.Category == "DATA" && packet.Type == "CHAT")
        {
            if (string.Equals(packet.To, nodeId, StringComparison.OrdinalIgnoreCase))
            {
                if (ProgramWireProtocol.IsProgramWire(packet.Payload))
                {
                    if (!ProgramWireProtocol.TryParse(packet.Payload, out var programMessage, out var parseError))
                    {
                        NodeState.AppendEvent($"PROGRAM_RX_REJECT from={packet.From} {parseError}");
                        return;
                    }
                    if (!ProgramBus.EnqueueInbound(programMessage, packet.From,
                            DateTimeOffset.UtcNow.ToUnixTimeSeconds(), out var enqueueError))
                    {
                        NodeState.AppendEvent($"PROGRAM_RX_FAIL id={programMessage.MessageId} {enqueueError}");
                        return;
                    }
                    NodeState.AppendEvent($"PROGRAM_RX id={programMessage.MessageId} peer={packet.From} " +
                        $"program={programMessage.ProgramId} command={programMessage.Command} kind={programMessage.Kind}");
                    return;
                }
                NodeState.AppendEvent($"MESSAGE from {packet.From} {packet.Payload}");
                NodeState.AppendEvent($"DELIVER {packet.Id} from {packet.From}");
            }
            else
            {
                NodeState.AppendEvent($"DROP {packet.Id} no_forward_route to={packet.To}");
            }
            return;
        }

        if (packet.Category == "MAIL" && packet.Type == "MAIL_SEND")
        {
            var mail = MailStore.ParseMail(packet.Payload);
            if (mail is null || string.IsNullOrWhiteSpace(mail.Id))
            {
                NodeState.AppendEvent($"MAIL_REJECT invalid_json from {packet.From}");
                return;
            }

            if (string.Equals(packet.To, nodeId, StringComparison.OrdinalIgnoreCase))
            {
                await MailStore.SaveIncomingAsync(mail, cancellationToken);
                NodeState.AppendEvent($"MAIL_INBOX {mail.Id} from {mail.From}");
                var receipt = await MailStore.CreateReceiptAsync(mail, nodeId, "received", cancellationToken);
                var receiptPacket = BuildPacket(mail.From, "MAIL", "MAIL_RECEIPT", MailStore.Serialize(receipt), 5);
                if (await SubmitTransactionAsync(receiptPacket, cancellationToken))
                {
                    NodeState.AppendEvent($"MAIL_RECEIPT_TX mail_id={mail.Id} to={mail.From} status=received");
                }
                else
                {
                    NodeState.AppendEvent($"MAIL_RECEIPT_QUEUED mail_id={mail.Id} to={mail.From}");
                }
            }
            else
            {
                await MailStore.SaveRelayAsync(mail, cancellationToken);
                NodeState.AppendEvent($"MAIL_RELAY_HOLD {mail.Id} to={packet.To} via={packet.From}");
            }
            return;
        }

        if (packet.Category == "MAIL" && packet.Type == "MAIL_RECEIPT")
        {
            var receipt = MailStore.ParseReceipt(packet.Payload);
            if (receipt is null || string.IsNullOrWhiteSpace(receipt.Id))
            {
                NodeState.AppendEvent($"MAIL_RECEIPT_REJECT invalid_json from {packet.From}");
                return;
            }

            await MailStore.SaveReceiptAsync(receipt, cancellationToken);
            await MailStore.MoveToSentAsync(receipt.MailId);
            NodeState.AppendEvent($"MAIL_RECEIPT_RX mail_id={receipt.MailId} from={receipt.From} status={receipt.Status}");
            return;
        }

        if (packet.Category == "RELAY")
        {
            if (string.Equals(packet.To, nodeId, StringComparison.OrdinalIgnoreCase))
                await RelayService.HandlePacketAsync(packet, cancellationToken);
            else
                NodeState.AppendEvent($"RELAY_DATA_REJECT no_forward_route relay_id={packet.RelayId}");
        }
    }

    private static BootstrapEntry BuildSender(NodeSession session, NodePacket packet)
    {
        if (session.KnownContact is { } known &&
            string.Equals(known.NodeId, packet.From, StringComparison.OrdinalIgnoreCase))
        {
            return known;
        }

        var port = packet.ListenPort > 0 ? packet.ListenPort : session.RemotePort;
        var ip = session.RemoteIp;
        if (IPAddress.TryParse(ip, out var address) && address.IsIPv4MappedToIPv6)
        {
            ip = address.MapToIPv4().ToString();
        }

        return new BootstrapEntry(packet.From, ip, port);
    }

    private static async Task SendArtifactStreamSafeAsync(
        BootstrapEntry target,
        string hash,
        CancellationToken cancellationToken)
    {
        var transferKey = target.NodeId + "|" + hash;
        if (!ActiveArtifactTransfers.TryAdd(transferKey, 0))
        {
            NodeState.AppendEvent($"PACKAGE_FETCH_STREAM_SKIP peer={target.NodeId} hash={hash} reason=active");
            return;
        }

        try
        {
            var artifact = SelfArtifactStore.LoadArtifacts()
                .FirstOrDefault(item => string.Equals(item.Hash, hash, StringComparison.Ordinal));
            if (artifact is null || !File.Exists(artifact.LocalPath))
            {
                NodeState.AppendEvent($"PACKAGE_FETCH_RESPONSE_FAIL peer={target.NodeId} hash={hash} reason=not_found");
                return;
            }

            var actualSize = new FileInfo(artifact.LocalPath).Length;
            if (actualSize != artifact.Size)
            {
                NodeState.AppendEvent($"PACKAGE_FETCH_RESPONSE_FAIL peer={target.NodeId} hash={hash} reason=size_mismatch");
                return;
            }

            using var timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
            timeout.CancelAfter(TimeSpan.FromMinutes(5));
            using var client = new TcpClient { NoDelay = true };
            await client.ConnectAsync(target.Ip, target.Port, timeout.Token);
            await using var network = client.GetStream();

            var header = "NOO/1 STREAM\n" +
                         $"hash={artifact.Hash}\n" +
                         $"name={artifact.Name}\n" +
                         $"size={artifact.Size}\n" +
                         $"platform={artifact.Platform}\n" +
                         $"arch={artifact.Architecture}\n" +
                         $"timestamp={artifact.Timestamp}\n" +
                         $"source={artifact.SourceNodeId}\n" +
                         $"from={nodeId}\n" +
                         $"listen_port={listenPort}\n" +
                         "chunk-size=8192\n" +
                         "offset=0\n\n";
            await network.WriteAsync(Encoding.UTF8.GetBytes(header), timeout.Token);

            await using var file = new FileStream(
                artifact.LocalPath, FileMode.Open, FileAccess.Read, FileShare.Read,
                8192, FileOptions.Asynchronous | FileOptions.SequentialScan);
            await file.CopyToAsync(network, 8192, timeout.Token);
            await network.FlushAsync(timeout.Token);
            client.Client.Shutdown(SocketShutdown.Send);
            NodeState.AppendEvent(
                $"PACKAGE_FETCH_STREAM peer={target.NodeId} hash={hash} size={artifact.Size} status=sent");
        }
        catch (Exception ex) when (ex is not OperationCanceledException || !cancellationToken.IsCancellationRequested)
        {
            NodeState.AppendEvent(
                $"PACKAGE_FETCH_RESPONSE_FAIL peer={target.NodeId} hash={hash} {ex.GetType().Name}: {ex.Message}");
        }
        finally
        {
            ActiveArtifactTransfers.TryRemove(transferKey, out _);
        }
    }

    private static async Task SendPeersAsync(string targetNodeId, CancellationToken cancellationToken)
    {
        var payload = string.Join('\n', NodeState.LoadPeers().Select(peer => peer.ToString()));
        var packet = BuildPacket(targetNodeId, "ROUTING", "PEERS", payload, 2);
        if (await ReplyPacketAsync(targetNodeId, packet, cancellationToken))
        {
            NodeState.AppendEvent($"SEND_PEERS peer={targetNodeId}");
        }
    }

    private static void RememberServiceCapabilities(BootstrapEntry provider, string advertised)
    {
        if (!IsBootstrapMode || !PeerKnowledge.IsValid(provider)) return;
        var now = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
        foreach (var capability in advertised.Split(',',
                     StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries))
        {
            var normalized = capability.ToLowerInvariant();
            if (normalized == "bootstrap" || !ServiceLookupProtocol.IsValidCapability(normalized)) continue;
            var providers = ServiceProviders.GetOrAdd(normalized,
                _ => new ConcurrentDictionary<string, ServiceProviderEntry>(StringComparer.OrdinalIgnoreCase));
            providers[provider.NodeId] = new ServiceProviderEntry(provider, now);
        }
    }

    private static IEnumerable<ServiceLookupResponse> BuildLocalServiceResponses(
        ServiceLookupRequest request)
    {
        var now = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
        if (Capabilities.ContainsKey(request.Capability))
            yield return new ServiceLookupResponse(request.QueryId, request.OriginNodeId,
                nodeId, request.Capability, true, nodeId, "127.0.0.1", listenPort, now);

        if (!ServiceProviders.TryGetValue(request.Capability, out var providers)) yield break;
        foreach (var item in providers.ToArray())
        {
            if (item.Value.LastSeen + 300 < now)
            {
                providers.TryRemove(item.Key, out _);
                continue;
            }
            yield return new ServiceLookupResponse(request.QueryId, request.OriginNodeId,
                nodeId, request.Capability, true, item.Value.Provider.NodeId,
                item.Value.Provider.Ip, item.Value.Provider.Port, item.Value.LastSeen);
        }
    }

    private static async Task HandleServiceLookupRequestAsync(
        NodePacket packet,
        BootstrapEntry sender,
        CancellationToken cancellationToken)
    {
        var now = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
        if (!IsBootstrapMode ||
            !ServiceLookupProtocol.TryParseRequest(packet.Payload, out var request) ||
            !request.OriginNodeId.Equals(packet.From, StringComparison.OrdinalIgnoreCase) ||
            request.CreatedAt < now - 300 || request.CreatedAt > now + 60)
        {
            NodeState.AppendEvent($"SERVICE_LOOKUP_REJECT from={packet.From}");
            return;
        }

        var responses = BuildLocalServiceResponses(request).ToList();
        if (responses.Count == 0)
            responses.Add(new ServiceLookupResponse(request.QueryId, request.OriginNodeId,
                nodeId, request.Capability, false, string.Empty, string.Empty, 0, 0));
        foreach (var response in responses)
        {
            var reply = BuildPacket(sender.NodeId, "CONTROL", "SERVICE_LOOKUP_RESPONSE",
                response.Serialize(), 1);
            await ReplyPacketAsync(sender.NodeId, reply, cancellationToken, forceWeak: true);
        }
        NodeState.AppendEvent($"SERVICE_LOOKUP_RESPONSE query={request.QueryId} capability={request.Capability} providers={responses.Count(item => item.Found)}");
    }

    private static void HandleServiceLookupResponse(NodePacket packet, BootstrapEntry sender)
    {
        if (!ServiceLookupProtocol.TryParseResponse(packet.Payload, out var response) ||
            !response.OriginNodeId.Equals(nodeId, StringComparison.OrdinalIgnoreCase) ||
            !response.ObserverNodeId.Equals(packet.From, StringComparison.OrdinalIgnoreCase) ||
            !sender.NodeId.Equals(packet.From, StringComparison.OrdinalIgnoreCase) ||
            !PendingServiceQueries.TryGetValue(response.QueryId, out var pending) ||
            !pending.Capability.Equals(response.Capability, StringComparison.Ordinal))
        {
            NodeState.AppendEvent($"SERVICE_LOOKUP_RESPONSE_REJECT from={packet.From}");
            return;
        }
        if (!response.Found) return;
        if (response.ProviderNodeId.Equals(response.ObserverNodeId, StringComparison.OrdinalIgnoreCase))
            response = response with { Ip = sender.Ip };
        var results = ServiceLookupResults.GetOrAdd(response.QueryId,
            _ => new ConcurrentDictionary<string, ServiceLookupResponse>(StringComparer.OrdinalIgnoreCase));
        results.TryAdd(response.ProviderNodeId, response);
        NodeState.SaveSuggestedPeers($"{response.ProviderNodeId} {response.Ip} {response.Port}", sender.NodeId);
        if (ProgramBus.IsOpen && !ProgramBus.PublishService(response.Capability,
                response.ProviderNodeId, response.Ip, response.Port,
                DateTimeOffset.UtcNow.ToUnixTimeSeconds(), out var busError))
            NodeState.AppendEvent($"PROGRAM_SERVICE_PUBLISH_FAIL provider={response.ProviderNodeId} {busError}");
        NodeState.AppendEvent($"SERVICE_LOOKUP_RESULT query={response.QueryId} capability={response.Capability} provider={response.ProviderNodeId} endpoint={response.Ip}:{response.Port} observer={response.ObserverNodeId}");
    }

    private static async Task<bool> SendServiceLookupRequestAsync(
        BootstrapEntry contact,
        ServiceLookupRequest request,
        CancellationToken cancellationToken)
    {
        try
        {
            var session = await GetOrConnectSessionAsync(contact, cancellationToken, requireDirect: true);
            var packet = BuildPacket(contact.NodeId, "CONTROL", "SERVICE_LOOKUP_REQUEST",
                request.Serialize(), 1);
            await SendInitialPacketAsync(session, packet, cancellationToken, forceWeak: true);
            return true;
        }
        catch (Exception ex) when (ex is not OperationCanceledException)
        {
            NodeState.AppendEvent($"SERVICE_LOOKUP_SEND_FAIL query={request.QueryId} peer={contact.NodeId} {ex.GetType().Name}: {ex.Message}");
            return false;
        }
    }

    private static void CleanupServiceLookupState()
    {
        var now = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
        foreach (var item in PendingServiceQueries.Where(item => item.Value.CreatedAt + 300 < now).ToList())
        {
            PendingServiceQueries.TryRemove(item.Key, out _);
            ServiceLookupResults.TryRemove(item.Key, out _);
        }
        foreach (var capability in ServiceProviders)
            foreach (var provider in capability.Value.Where(item => item.Value.LastSeen + 300 < now).ToList())
                capability.Value.TryRemove(provider.Key, out _);
    }

    private static async Task HandleLookupRequestAsync(NodePacket packet, CancellationToken cancellationToken)
    {
        var lookupNow = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
        if (!LookupProtocol.TryParseRequest(packet.Payload, out var request) ||
            request.Forwarded > request.ForwardLimit ||
            request.CreatedAt < lookupNow - 300 || request.CreatedAt > lookupNow + 60)
        {
            NodeState.AppendEvent($"LOOKUP_REJECT from={packet.From}");
            return;
        }
        CleanupLookupState();
        if (!SeenLookups.TryAdd(request.QueryId, DateTimeOffset.UtcNow.ToUnixTimeSeconds()))
        {
            NodeState.AppendEvent($"LOOKUP_DUP query={request.QueryId} from={packet.From}");
            return;
        }
        LookupReversePaths[request.QueryId] = new LookupReversePath(
            packet.From, request.OriginNodeId, DateTimeOffset.UtcNow.AddMinutes(5).ToUnixTimeSeconds());

        var local = BuildLocalLookupResponses(request).ToList();
        if (local.Count == 0)
            local.Add(new LookupResponse(request.QueryId, request.OriginNodeId, request.TargetNodeId,
                nodeId, false, string.Empty, 0, 0, false, "none"));
        foreach (var response in local)
        {
            var reply = BuildPacket(packet.From, "ROUTING", "LOOKUP_RESPONSE", response.Serialize(), 2);
            await ReplyPacketAsync(packet.From, reply, cancellationToken, forceWeak: true);
        }

        var localLimit = (int)NetworkRules.Load().LookupForwardLimit;
        var effectiveLimit = Math.Min(request.ForwardLimit, localLimit);
        if (request.Forwarded >= effectiveLimit) return;
        var forwarded = request.ForwardedOnce();
        foreach (var contact in NodeState.LoadBootstraps()
                     .Where(item => !item.NodeId.Equals(nodeId, StringComparison.OrdinalIgnoreCase) &&
                                    !item.NodeId.Equals(packet.From, StringComparison.OrdinalIgnoreCase) &&
                                    !item.NodeId.Equals(request.OriginNodeId, StringComparison.OrdinalIgnoreCase))
                     .DistinctBy(PeerKnowledge.EndpointKey, StringComparer.OrdinalIgnoreCase))
            await SendLookupRequestToContactAsync(contact, forwarded, cancellationToken);
        NodeState.AppendEvent($"LOOKUP_FORWARD query={request.QueryId} depth={forwarded.Forwarded}/{effectiveLimit}");
    }

    private static async Task HandleLookupResponseAsync(NodePacket packet, CancellationToken cancellationToken)
    {
        if (!LookupProtocol.TryParseResponse(packet.Payload, out var response))
        {
            NodeState.AppendEvent($"LOOKUP_RESPONSE_REJECT from={packet.From}");
            return;
        }
        if (response.Found)
            NodeState.SaveSuggestedPeers(
                $"{response.TargetNodeId} {response.Ip} {response.Port}", packet.From);
        if (response.OriginNodeId.Equals(nodeId, StringComparison.OrdinalIgnoreCase))
        {
            if (!SeenLookups.ContainsKey(response.QueryId)) return;
            if (response.Found)
            {
                response = response with { ReceivedViaNodeId = packet.From };
                var results = LookupResults.GetOrAdd(response.QueryId,
                    _ => new ConcurrentDictionary<string, LookupResponse>(StringComparer.OrdinalIgnoreCase));
                results[response.ResultKey] = response;
                NodeState.AppendEvent($"LOOKUP_RESULT query={response.QueryId} target={response.TargetNodeId} observer={response.ObserverNodeId} received_via={response.ReceivedViaNodeId} endpoint={response.Ip}:{response.Port} live={(response.Live ? 1 : 0)} last_seen={response.LastSeen} source={response.Source}");
            }
            return;
        }
        if (!LookupReversePaths.TryGetValue(response.QueryId, out var reverse)) return;
        LookupForwardPaths[LookupProtocol.ForwardKey(response.QueryId, response.ObserverNodeId,
            response.Ip, response.Port, response.Source)] = new LookupForwardPath(
                packet.From, DateTimeOffset.UtcNow.AddMinutes(5).ToUnixTimeSeconds());
        var forwarded = BuildPacket(reverse.PreviousHopNodeId, "ROUTING", "LOOKUP_RESPONSE", response.Serialize(), 2);
        if (await ReplyPacketAsync(reverse.PreviousHopNodeId, forwarded, cancellationToken, forceWeak: true))
            NodeState.AppendEvent($"LOOKUP_RESPONSE_FORWARD query={response.QueryId} to={reverse.PreviousHopNodeId}");
    }

    private static async Task HandleResolveRequestAsync(NodePacket packet, CancellationToken cancellationToken)
    {
        var now = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
        if (!LookupProtocol.TryParseResolveRequest(packet.Payload, out var request) ||
            request.CreatedAt < now - 300 || request.CreatedAt > now + 60)
        {
            NodeState.AppendEvent($"RESOLVE_REJECT from={packet.From}");
            return;
        }
        ResolveReversePaths[request.ResolveId] = new ResolveReversePath(
            packet.From, request.OriginNodeId, now + 300);

        if (request.ObserverNodeId.Equals(nodeId, StringComparison.OrdinalIgnoreCase))
        {
            var evidenceRequest = new LookupRequest(request.QueryId, request.OriginNodeId,
                request.TargetNodeId, "resolve", 0, 0, request.CreatedAt);
            var stillKnown = SeenLookups.ContainsKey(request.QueryId) &&
                BuildLocalLookupResponses(evidenceRequest).Any(item => item.Found &&
                    item.Ip == request.Ip && item.Port == request.Port && item.Source == request.Source);
            if (!stillKnown)
            {
                await SendResolveResponseAsync(packet.From,
                    new ResolveResponse(request.ResolveId, request.OriginNodeId, request.TargetNodeId,
                        false, "candidate_no_longer_known"), cancellationToken);
                return;
            }
            var success = false;
            var reason = "target_unreachable";
            try
            {
                var targetSession = AndroidRouteManager.Find(request.TargetNodeId);
                if (targetSession is null || !targetSession.IsConnected || !targetSession.IsDirectPeer(request.TargetNodeId))
                    targetSession = await GetOrConnectSessionAsync(
                        new BootstrapEntry(request.TargetNodeId, request.Ip, request.Port), cancellationToken, requireDirect: true);
                AndroidRouteManager.Bind(request.TargetNodeId, targetSession);
                success = true;
                reason = "ok";
            }
            catch (Exception ex) when (ex is not OperationCanceledException)
            {
                reason = ex is SocketException ? "target_connect_failed" : "target_route_failed";
            }
            await SendResolveResponseAsync(packet.From,
                new ResolveResponse(request.ResolveId, request.OriginNodeId, request.TargetNodeId, success, reason),
                cancellationToken);
            NodeState.AppendEvent($"RESOLVE_EDGE id={request.ResolveId} target={request.TargetNodeId} success={(success ? 1 : 0)}");
            return;
        }

        if (!LookupForwardPaths.TryGetValue(request.ForwardKey, out var path) || path.ExpiresAt < now ||
            AndroidRouteManager.Find(path.NextHopNodeId) is not { IsConnected: true } next)
        {
            await SendResolveResponseAsync(packet.From,
                new ResolveResponse(request.ResolveId, request.OriginNodeId, request.TargetNodeId, false, "lookup_path_expired"),
                cancellationToken);
            return;
        }
        PendingResolveRoutes[request.ResolveId] = new PendingResolveRoute(
            request.TargetNodeId, path.NextHopNodeId, now + 300);
        await next.SendAsync(BuildPacket(path.NextHopNodeId, "ROUTING", "RESOLVE_REQUEST", request.Serialize(), 2),
            cancellationToken, forceWeak: true);
        NodeState.AppendEvent($"RESOLVE_FORWARD id={request.ResolveId} target={request.TargetNodeId} to={path.NextHopNodeId}");
    }

    private static async Task HandleResolveResponseAsync(
        NodeSession downstreamSession, NodePacket packet, CancellationToken cancellationToken)
    {
        if (!LookupProtocol.TryParseResolveResponse(packet.Payload, out var response))
        {
            NodeState.AppendEvent($"RESOLVE_RESPONSE_REJECT from={packet.From}");
            return;
        }
        if (!PendingResolveRoutes.TryGetValue(response.ResolveId, out var expected) ||
            !expected.TargetNodeId.Equals(response.TargetNodeId, StringComparison.OrdinalIgnoreCase) ||
            !expected.NextHopNodeId.Equals(packet.From, StringComparison.OrdinalIgnoreCase))
        {
            NodeState.AppendEvent($"RESOLVE_RESPONSE_REJECT unexpected id={response.ResolveId} from={packet.From}");
            return;
        }
        PendingResolveRoutes.TryRemove(response.ResolveId, out _);
        if (response.Success) AndroidRouteManager.Bind(response.TargetNodeId, downstreamSession);
        if (response.OriginNodeId.Equals(nodeId, StringComparison.OrdinalIgnoreCase))
        {
            if (!PendingResolves.TryGetValue(response.ResolveId, out var completion))
            {
                NodeState.AppendEvent($"RESOLVE_RESPONSE_REJECT unexpected id={response.ResolveId} from={packet.From}");
                return;
            }
            completion.TrySetResult(response);
            NodeState.AppendEvent($"RESOLVE_DONE id={response.ResolveId} target={response.TargetNodeId} success={(response.Success ? 1 : 0)} next_hop={packet.From} reason={response.Reason}");
            return;
        }
        if (!ResolveReversePaths.TryGetValue(response.ResolveId, out var reverse)) return;
        await SendResolveResponseAsync(reverse.PreviousHopNodeId, response, cancellationToken);
    }

    private static async Task SendResolveResponseAsync(
        string nextHopNodeId, ResolveResponse response, CancellationToken cancellationToken)
    {
        var packet = BuildPacket(nextHopNodeId, "ROUTING", "RESOLVE_RESPONSE", response.Serialize(), 2);
        await ReplyPacketAsync(nextHopNodeId, packet, cancellationToken, forceWeak: true);
    }

    private static async Task HandlePunchRequestAsync(
        NodeSession incoming, NodePacket packet, BootstrapEntry sender,
        CancellationToken cancellationToken)
    {
        var now = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
        if (!PunchProtocol.TryParseRequest(packet.Payload, out var request) ||
            request.CreatedAt < now - 30 || request.CreatedAt > now + 10)
        {
            NodeState.AppendEvent($"PUNCH_REJECT from={packet.From}");
            return;
        }
        if (packet.From.Equals(request.OriginNodeId, StringComparison.OrdinalIgnoreCase) &&
            !PunchTransport.ValidateTicket(request.OriginTicket, request.OriginNodeId,
                request.OriginIp, request.OriginPort))
        {
            NodeState.AppendEvent($"PUNCH_REJECT ticket id={request.PunchId} origin={request.OriginNodeId}");
            return;
        }
        PunchReversePaths[request.PunchId] = new PunchReversePath(packet.From, now + 30);
        if (request.TargetNodeId.Equals(nodeId, StringComparison.OrdinalIgnoreCase))
        {
            var observed = await PunchTransport.DiscoverAsync(sender, cancellationToken);
            if (observed is null)
            {
                NodeState.AppendEvent($"PUNCH_FAILED id={request.PunchId} reason=target_observation");
                return;
            }
            PunchTransport.PreparePunch(request.PunchId, request.OriginNodeId,
                request.OriginIp, request.OriginPort);
            var ready = new PunchReady(request.PunchId, request.OriginNodeId, nodeId,
                observed.Ip, observed.Port, observed.Ticket, now);
            await incoming.SendAsync(BuildPacket(packet.From, "ROUTING", "PUNCH_READY", ready.Serialize(), 2),
                cancellationToken, forceWeak: true);
            NodeState.AppendEvent($"PUNCH_READY id={request.PunchId} origin={request.OriginNodeId} observed={observed.Ip}:{observed.Port}");
            return;
        }
        var next = AndroidRouteManager.Find(request.TargetNodeId);
        if (next is null || !next.IsConnected || ReferenceEquals(next, incoming))
        {
            NodeState.AppendEvent($"PUNCH_FAILED id={request.PunchId} reason=no_forward_route");
            return;
        }
        await next.SendAsync(BuildPacket(request.TargetNodeId, "ROUTING", "PUNCH_REQUEST", request.Serialize(), 2),
            cancellationToken, forceWeak: true);
        NodeState.AppendEvent($"PUNCH_FORWARD id={request.PunchId} target={request.TargetNodeId}");
    }

    private static async Task HandlePunchReadyAsync(
        NodeSession incoming, NodePacket packet, CancellationToken cancellationToken)
    {
        var now = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
        if (!PunchProtocol.TryParseReady(packet.Payload, out var ready) ||
            ready.CreatedAt < now - 30 || ready.CreatedAt > now + 10)
        {
            NodeState.AppendEvent($"PUNCH_READY_REJECT from={packet.From}");
            return;
        }
        if (packet.From.Equals(ready.TargetNodeId, StringComparison.OrdinalIgnoreCase) &&
            !PunchTransport.ValidateTicket(ready.TargetTicket, ready.TargetNodeId,
                ready.TargetIp, ready.TargetPort))
        {
            NodeState.AppendEvent($"PUNCH_READY_REJECT ticket id={ready.PunchId}");
            return;
        }
        if (ready.OriginNodeId.Equals(nodeId, StringComparison.OrdinalIgnoreCase))
        {
            PunchTransport.PreparePunch(ready.PunchId, ready.TargetNodeId,
                ready.TargetIp, ready.TargetPort);
            NodeState.AppendEvent($"PUNCH_CANDIDATES_READY id={ready.PunchId} target={ready.TargetNodeId} endpoint={ready.TargetIp}:{ready.TargetPort}");
            return;
        }
        if (!PunchReversePaths.TryGetValue(ready.PunchId, out var reverse) || reverse.ExpiresAt < now)
        {
            NodeState.AppendEvent($"PUNCH_READY_REJECT path id={ready.PunchId}");
            return;
        }
        var previous = AndroidRouteManager.Find(reverse.PreviousHopNodeId);
        if (previous is null || !previous.IsConnected || ReferenceEquals(previous, incoming)) return;
        await previous.SendAsync(BuildPacket(reverse.PreviousHopNodeId, "ROUTING", "PUNCH_READY", ready.Serialize(), 2),
            cancellationToken, forceWeak: true);
    }

    private static async Task<NodeActionResult> OpenAutoRelayAsync(
        string targetNodeId, CancellationToken cancellationToken)
    {
        if (AutoRelayByPeer.TryGetValue(targetNodeId, out var existingId) &&
            AutoRelayCircuits.TryGetValue(existingId, out var existing) && existing.Active)
            return new NodeActionResult(true, $"relay circuit already active: {existingId}");

        var next = AndroidRouteManager.Find(targetNodeId);
        var nextHop = next?.DirectPeerNodeId;
        if (next is null || !next.IsConnected || string.IsNullOrWhiteSpace(nextHop))
            return new NodeActionResult(false, "resolved route is required for relay");

        var open = new AutoRelayOpen(GenerateMessageId(), nodeId, targetNodeId,
            DateTimeOffset.UtcNow.ToUnixTimeSeconds());
        var circuit = new AutoRelayCircuit(open.CircuitId, nodeId, targetNodeId, null, nextHop);
        AutoRelayCircuits[open.CircuitId] = circuit;
        var completion = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
        PendingAutoRelays[open.CircuitId] = completion;
        try
        {
            await SendAutoRelayHopAsync(nextHop, AutoRelayProtocol.Open, circuit,
                open.Serialize(), "forward", 0, cancellationToken);
            var active = await completion.Task.WaitAsync(TimeSpan.FromSeconds(10), cancellationToken);
            return active
                ? new NodeActionResult(true, $"relay circuit active: {open.CircuitId}")
                : new NodeActionResult(false, "relay circuit rejected");
        }
        catch (TimeoutException)
        {
            AutoRelayCircuits.TryRemove(open.CircuitId, out _);
            return new NodeActionResult(false, "relay circuit timed out");
        }
        finally
        {
            PendingAutoRelays.TryRemove(open.CircuitId, out _);
        }
    }

    private static async Task HandleAutoRelayAsync(
        NodeSession incoming, NodePacket packet, CancellationToken cancellationToken)
    {
        if (!AutoRelayProtocol.TryParse(packet.Reason, out var open))
        {
            NodeState.AppendEvent($"AUTO_RELAY_REJECT malformed from={packet.From}");
            return;
        }
        if (!packet.RelayId.Equals(open.CircuitId, StringComparison.Ordinal) ||
            !packet.ClientNodeId.Equals(open.OriginNodeId, StringComparison.OrdinalIgnoreCase) ||
            !packet.ExitNodeId.Equals(open.TargetNodeId, StringComparison.OrdinalIgnoreCase))
        {
            NodeState.AppendEvent($"AUTO_RELAY_REJECT metadata from={packet.From}");
            return;
        }
        var now = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
        if (open.CreatedAt < now - 600 || open.CreatedAt > now + 30 || packet.HopCount is < 0 or > 8)
        {
            NodeState.AppendEvent($"AUTO_RELAY_REJECT age_or_hops circuit={open.CircuitId}");
            return;
        }

        if (packet.Type == AutoRelayProtocol.Open)
        {
            if (open.TargetNodeId.Equals(nodeId, StringComparison.OrdinalIgnoreCase))
            {
                var edge = new AutoRelayCircuit(open.CircuitId, open.OriginNodeId,
                    open.TargetNodeId, packet.From, null) { Active = true };
                AutoRelayCircuits[open.CircuitId] = edge;
                AutoRelayByPeer[open.OriginNodeId] = open.CircuitId;
                await SendAutoRelayHopAsync(packet.From, AutoRelayProtocol.OpenOk, edge,
                    string.Empty, "reverse", packet.HopCount, cancellationToken);
                NodeState.AppendEvent($"AUTO_RELAY_EDGE circuit={open.CircuitId} origin={open.OriginNodeId}");
                return;
            }

            var next = AndroidRouteManager.Find(open.TargetNodeId);
            var nextHop = next?.DirectPeerNodeId;
            if (next is null || !next.IsConnected || string.IsNullOrWhiteSpace(nextHop) ||
                nextHop.Equals(packet.From, StringComparison.OrdinalIgnoreCase))
            {
                NodeState.AppendEvent($"AUTO_RELAY_OPEN_FAIL circuit={open.CircuitId} target={open.TargetNodeId}");
                return;
            }
            var transit = new AutoRelayCircuit(open.CircuitId, open.OriginNodeId,
                open.TargetNodeId, packet.From, nextHop);
            AutoRelayCircuits[open.CircuitId] = transit;
            await SendAutoRelayHopAsync(nextHop, AutoRelayProtocol.Open, transit,
                string.Empty, "forward", packet.HopCount + 1, cancellationToken);
            return;
        }

        if (!AutoRelayCircuits.TryGetValue(open.CircuitId, out var circuit)) return;
        circuit.LastUsed = now;

        if (packet.Type == AutoRelayProtocol.OpenOk)
        {
            if (!string.Equals(packet.From, circuit.NextHopNodeId, StringComparison.OrdinalIgnoreCase)) return;
            circuit.Active = true;
            if (circuit.OriginNodeId.Equals(nodeId, StringComparison.OrdinalIgnoreCase))
            {
                AutoRelayByPeer[circuit.TargetNodeId] = circuit.CircuitId;
                if (PendingAutoRelays.TryGetValue(circuit.CircuitId, out var pending)) pending.TrySetResult(true);
                NodeState.AppendEvent($"AUTO_RELAY_ACTIVE circuit={circuit.CircuitId} target={circuit.TargetNodeId}");
                _ = FlushQueuedDeliveryAsync(circuit.TargetNodeId);
            }
            else if (circuit.PreviousHopNodeId is { } previous)
            {
                await SendAutoRelayHopAsync(previous, AutoRelayProtocol.OpenOk, circuit,
                    string.Empty, "reverse", packet.HopCount + 1, cancellationToken);
            }
            return;
        }

        if (packet.Type == AutoRelayProtocol.Close)
        {
            var nextHop = packet.From.Equals(circuit.PreviousHopNodeId, StringComparison.OrdinalIgnoreCase)
                ? circuit.NextHopNodeId : circuit.PreviousHopNodeId;
            AutoRelayCircuits.TryRemove(circuit.CircuitId, out _);
            AutoRelayByPeer.TryRemove(circuit.OriginNodeId, out _);
            AutoRelayByPeer.TryRemove(circuit.TargetNodeId, out _);
            if (nextHop is not null)
                await SendAutoRelayHopAsync(nextHop, AutoRelayProtocol.Close, circuit,
                    string.Empty, packet.Direction, packet.HopCount + 1, cancellationToken);
            return;
        }

        if (packet.Type != AutoRelayProtocol.Data || !circuit.Active || string.IsNullOrEmpty(packet.Payload)) return;
        var forward = packet.Direction == "forward";
        var expected = forward ? circuit.PreviousHopNodeId : circuit.NextHopNodeId;
        if (!string.Equals(packet.From, expected, StringComparison.OrdinalIgnoreCase)) return;
        var terminal = forward ? circuit.TargetNodeId : circuit.OriginNodeId;
        if (terminal.Equals(nodeId, StringComparison.OrdinalIgnoreCase))
        {
            try
            {
                var wire = NodePacketSerializer.Deserialize(Convert.FromBase64String(packet.Payload));
                var unwrap = NodeCryptoEnvelope.UnwrapInboundResult(wire);
                var expectedFrom = forward ? circuit.OriginNodeId : circuit.TargetNodeId;
                if (unwrap.RecoveryRequired || !unwrap.Packet.From.Equals(expectedFrom, StringComparison.OrdinalIgnoreCase) ||
                    !unwrap.Packet.To.Equals(nodeId, StringComparison.OrdinalIgnoreCase)) return;
                await OnPacketCoreAsync(null, unwrap.Packet, null, cancellationToken, relayed: true);
            }
            catch (FormatException) { NodeState.AppendEvent($"AUTO_RELAY_REJECT payload circuit={circuit.CircuitId}"); }
            return;
        }

        var onward = forward ? circuit.NextHopNodeId : circuit.PreviousHopNodeId;
        if (onward is not null)
            await SendAutoRelayHopAsync(onward, AutoRelayProtocol.Data, circuit,
                packet.Payload, packet.Direction, packet.HopCount + 1, cancellationToken);
    }

    private static async Task SendAutoRelayHopAsync(
        string nextHopNodeId, string type, AutoRelayCircuit circuit, string data,
        string direction, int hopCount, CancellationToken cancellationToken)
    {
        var session = AndroidRouteManager.Find(nextHopNodeId);
        if (session is null || !session.IsConnected) throw new IOException("relay hop unavailable");
        var open = new AutoRelayOpen(circuit.CircuitId, circuit.OriginNodeId,
            circuit.TargetNodeId, DateTimeOffset.UtcNow.ToUnixTimeSeconds());
        var packet = BuildPacket(nextHopNodeId, "ROUTING", type, data, 2);
        packet.RelayId = circuit.CircuitId;
        packet.ClientNodeId = circuit.OriginNodeId;
        packet.ExitNodeId = circuit.TargetNodeId;
        packet.Direction = direction;
        packet.HopCount = hopCount;
        packet.Reason = open.Serialize();
        await session.SendAsync(packet, cancellationToken, forceWeak: true);
    }

    private static async Task<bool> TrySendAutoRelayAsync(
        string targetNodeId, NodePacket packet, bool forceWeak, CancellationToken cancellationToken)
    {
        if (!AutoRelayByPeer.TryGetValue(targetNodeId, out var circuitId) ||
            !AutoRelayCircuits.TryGetValue(circuitId, out var circuit) || !circuit.Active) return false;
        var forward = circuit.OriginNodeId.Equals(nodeId, StringComparison.OrdinalIgnoreCase);
        var nextHop = forward ? circuit.NextHopNodeId : circuit.PreviousHopNodeId;
        if (nextHop is null) return false;
        var wire = NodeCryptoEnvelope.WrapOutbound(packet, forceWeak);
        var data = Convert.ToBase64String(NodePacketSerializer.SerializeBytes(wire));
        try
        {
            await SendAutoRelayHopAsync(nextHop, AutoRelayProtocol.Data, circuit, data,
                forward ? "forward" : "reverse", 0, cancellationToken);
            circuit.LastUsed = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
            NodeState.AppendEvent($"AUTO_RELAY_DATA_TX circuit={circuit.CircuitId} peer={targetNodeId} id={packet.Id}");
            return true;
        }
        catch
        {
            circuit.Active = false;
            AutoRelayByPeer.TryRemove(targetNodeId, out _);
            return false;
        }
    }

    private static IEnumerable<LookupResponse> BuildLocalLookupResponses(LookupRequest request)
    {
        var stored = NodeState.LookupCandidates(request.TargetNodeId).ToList();
        var runtime = AndroidRouteManager.Find(request.TargetNodeId);
        if (runtime is { IsConnected: true })
        {
            var endpoint = runtime.IsDirectPeer(request.TargetNodeId)
                ? runtime.DirectContact ?? runtime.KnownContact
                : stored.FirstOrDefault()?.Endpoint;
            if (endpoint is not null && PeerKnowledge.IsValid(endpoint))
                yield return new LookupResponse(request.QueryId, request.OriginNodeId, request.TargetNodeId,
                    nodeId, true, endpoint.Ip, endpoint.Port, DateTimeOffset.UtcNow.ToUnixTimeSeconds(), true, "runtime");
        }
        foreach (var candidate in stored)
            yield return new LookupResponse(request.QueryId, request.OriginNodeId, request.TargetNodeId,
                nodeId, true, candidate.Endpoint.Ip, candidate.Endpoint.Port,
                candidate.LastSeen, false, candidate.Source);
    }

    private static async Task<bool> SendLookupRequestToContactAsync(
        BootstrapEntry contact, LookupRequest request, CancellationToken cancellationToken)
    {
        try
        {
            var session = await GetOrConnectSessionAsync(contact, cancellationToken);
            var packet = BuildPacket(contact.NodeId, "ROUTING", "LOOKUP_REQUEST", request.Serialize(), 2);
            await SendInitialPacketAsync(session, packet, cancellationToken, forceWeak: true);
            return true;
        }
        catch (Exception ex) when (ex is not OperationCanceledException)
        {
            NodeState.AppendEvent($"LOOKUP_SEND_FAIL query={request.QueryId} peer={contact.NodeId} {ex.GetType().Name}: {ex.Message}");
            return false;
        }
    }

    private static void CleanupLookupState()
    {
        var cutoff = DateTimeOffset.UtcNow.AddMinutes(-5).ToUnixTimeSeconds();
        foreach (var item in SeenLookups.Where(item => item.Value < cutoff).ToList())
        {
            SeenLookups.TryRemove(item.Key, out _);
            LookupResults.TryRemove(item.Key, out _);
        }
        var now = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
        foreach (var item in LookupReversePaths.Where(item => item.Value.ExpiresAt < now).ToList()) LookupReversePaths.TryRemove(item.Key, out _);
        foreach (var item in LookupForwardPaths.Where(item => item.Value.ExpiresAt < now).ToList()) LookupForwardPaths.TryRemove(item.Key, out _);
        foreach (var item in ResolveReversePaths.Where(item => item.Value.ExpiresAt < now).ToList()) ResolveReversePaths.TryRemove(item.Key, out _);
        foreach (var item in PendingResolveRoutes.Where(item => item.Value.ExpiresAt < now).ToList()) PendingResolveRoutes.TryRemove(item.Key, out _);
        foreach (var item in PunchReversePaths.Where(item => item.Value.ExpiresAt < now).ToList()) PunchReversePaths.TryRemove(item.Key, out _);
        foreach (var item in AutoRelayCircuits.Where(item => item.Value.LastUsed + 600 < now).ToList())
        {
            AutoRelayCircuits.TryRemove(item.Key, out _);
            AutoRelayByPeer.TryRemove(item.Value.OriginNodeId, out _);
            AutoRelayByPeer.TryRemove(item.Value.TargetNodeId, out _);
        }
    }

    private static bool NeedsAck(NodePacket packet)
    {
        return packet.Category is "DATA" or "PACKAGE" or "CONTROL" or "MAIL" ||
               packet.Category == "ROUTING" && packet.Type == "PEERS" ||
               packet.Category == "RELAY" && packet.Type is not ("RELAY_DATA" or "RELAY_UDP_DATA");
    }

    private static bool RememberInboundPacket(string packetId)
    {
        var now = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
        if (!SeenInboundPackets.TryAdd(packetId, now)) return true;

        if (SeenInboundPackets.Count > 10_000)
        {
            var cutoff = now - 24 * 60 * 60;
            foreach (var item in SeenInboundPackets)
            {
                if (item.Value < cutoff) SeenInboundPackets.TryRemove(item.Key, out _);
            }
        }

        return false;
    }

    private static bool IsDiscoveryControl(NodePacket packet) =>
        packet.Category == "CONTROL" &&
        packet.Type is "BOOTSTRAP_REQUEST" or "BOOTSTRAP_RESPONSE" or
            "SERVICE_LOOKUP_REQUEST" or "SERVICE_LOOKUP_RESPONSE" or "HELLO" or "ACK";

    private static bool IsSubstantivePacket(NodePacket packet) =>
        packet.Category is "DATA" or "MAIL" or "PACKAGE" or "RELAY";

    private static bool IsCryptoNegotiation(NodePacket packet) =>
        packet.Category == "CONTROL" &&
        packet.Type is "CRYPTO_OFFER" or "CRYPTO_ACCEPT" or "CRYPTO_REKEY" or
            "CRYPTO_BLOCK" or "CRYPTO_BLOCK_ACK" or "ACK_RECOVERY_REQUIRED";

    private static async Task<bool> EnsureTopsecureStrongAsync(
        string targetNodeId,
        NodePacket packet,
        CancellationToken cancellationToken,
        bool forceWeak)
    {
        _ = forceWeak;
        if (IsCryptoNegotiation(packet) ||
            !NodeCryptoState.EffectiveTopsecure(targetNodeId))
        {
            return true;
        }

        var state = NodeCryptoState.GetPeerState(targetNodeId);
        if (state.OutboundStrong && state.PendingWordHash.Length == 0)
        {
            return true;
        }

        if (state.PendingWordHash.Length == 0)
        {
            NodeCryptoState.SetSecret(targetNodeId, NodeCryptoState.CreateRandomSecretWord(), 0);
        }
        var payload = NodeCryptoState.BuildOfferPayload(targetNodeId);
        if (payload.Length == 0)
        {
            NodeState.AppendEvent($"CRYPTO_AUTO_STRONG_SKIP peer={targetNodeId}");
            return true;
        }

        var offer = BuildPacket(targetNodeId, "CONTROL", "CRYPTO_OFFER", payload, 2);
        if (await PunchTransport.TrySendPacketAsync(targetNodeId, offer, true, cancellationToken) ||
            await TrySendAutoRelayAsync(targetNodeId, offer, true, cancellationToken))
        {
            NodeState.AppendEvent($"CRYPTO_AUTO_STRONG_OFFER peer={targetNodeId}");
            return true;
        }
        var session = AndroidRouteManager.Find(targetNodeId);
        if (session is null || !session.IsConnected || !session.IsDirectPeer(targetNodeId))
        {
            NodeState.AppendEvent($"CRYPTO_AUTO_STRONG_PENDING peer={targetNodeId}");
            return true;
        }

        await session.SendAsync(offer, cancellationToken, forceWeak: true);
        NodeState.AppendEvent($"CRYPTO_AUTO_STRONG_OFFER peer={targetNodeId}");
        return true;
    }

    private static async Task<bool> ReplyPacketAsync(
        string targetNodeId,
        NodePacket packet,
        CancellationToken cancellationToken,
        bool forceWeak = false,
        int endpointAttempt = 0)
    {
        if (!await EnsureTopsecureStrongAsync(targetNodeId, packet, cancellationToken, forceWeak))
        {
            return false;
        }

        var session = AndroidRouteManager.Find(targetNodeId);
        var forceRelay = PunchTransport.ForceRelay && IsSubstantivePacket(packet);

        if (!forceRelay && session is { IsConnected: true } && session.IsDirectPeer(targetNodeId))
        {
            await session.SendAsync(packet, cancellationToken, forceWeak);
            if (endpointAttempt != 0)
                NodeState.AppendEvent(
                    $"RUNTIME_RETRY id={packet.Id} peer={targetNodeId} attempt={endpointAttempt}");
            return true;
        }

        if (!forceRelay && await PunchTransport.TrySendPacketAsync(targetNodeId, packet, forceWeak, cancellationToken))
        {
            NodeState.AppendEvent($"PUNCH_DATA_TX peer={targetNodeId} type={packet.Category}/{packet.Type}");
            return true;
        }

        if (!forceRelay && await TryKnownEndpointAsync(
                targetNodeId, packet, forceWeak, endpointAttempt, cancellationToken))
            return true;

        if (await TrySendAutoRelayAsync(targetNodeId, packet, forceWeak, cancellationToken)) return true;

        if (session is null || !session.IsConnected)
        {
            return false;
        }

        if (IsSubstantivePacket(packet)) return false;

        await session.SendAsync(packet, cancellationToken, forceWeak);
        return true;
    }

    private static bool TryBeginCryptoRecovery(string peerNodeId)
    {
        var now = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
        while (true)
        {
            if (!CryptoRecoveryLast.TryGetValue(peerNodeId, out var previous))
                return CryptoRecoveryLast.TryAdd(peerNodeId, now) ||
                       TryBeginCryptoRecovery(peerNodeId);
            if (now >= previous && now - previous < 10) return false;
            if (CryptoRecoveryLast.TryUpdate(peerNodeId, now, previous)) return true;
        }
    }

    private static async Task<bool> TryKnownEndpointAsync(
        string targetNodeId,
        NodePacket packet,
        bool forceWeak,
        int endpointAttempt,
        CancellationToken cancellationToken)
    {
        var candidates = NodeState.LoadDeliveryCandidates(targetNodeId);
        if (candidates.Count == 0) return false;
        var index = endpointAttempt % candidates.Count;
        var candidate = candidates[index];
        NodeState.AppendEvent(
            $"ENDPOINT_TRY id={packet.Id} peer={targetNodeId} " +
            $"candidate={index + 1}/{candidates.Count} endpoint={candidate.Ip}:{candidate.Port}");
        try
        {
            var candidateSession = await GetOrConnectSessionAsync(
                candidate, cancellationToken, requireDirect: true);
            await candidateSession.SendAsync(packet, cancellationToken, forceWeak);
            return true;
        }
        catch (Exception ex) when (ex is not OperationCanceledException ||
                                   !cancellationToken.IsCancellationRequested)
        {
            NodeState.AppendEvent(
                $"ENDPOINT_FAIL id={packet.Id} peer={targetNodeId} " +
                $"endpoint={candidate.Ip}:{candidate.Port} error={ex.GetType().Name}");
            return false;
        }
    }

    private static Task SendInitialPacketAsync(
        NodeSession session,
        NodePacket packet,
        CancellationToken cancellationToken,
        bool forceWeak = false)
    {
        return session.SendAsync(packet, cancellationToken, forceWeak);
    }

    private static NodePacket BuildBootstrapRequest(string peerNodeId)
    {
        return BuildPacket(peerNodeId, "CONTROL", "BOOTSTRAP_REQUEST", CapabilitiesString(), 2);
    }

    private static string CapabilitiesString()
    {
        var capabilities = Capabilities.Keys
            .Where(item => !item.Equals("bootstrap", StringComparison.OrdinalIgnoreCase))
            .OrderBy(item => item, StringComparer.Ordinal)
            .ToList();
        if (IsBootstrapMode) capabilities.Add("bootstrap");
        return string.Join(',', capabilities);
    }

    private static NodePacket BuildHello(string peerNodeId)
    {
        var artifact = SelfArtifactStore.Current
            ?? throw new InvalidOperationException("Self artifact is not registered");
        var role = IsBootstrapMode ? "bootstrap" : "slave";
        var payload = $"{artifact.Hash} {artifact.Name} {artifact.Size} {artifact.Platform} " +
                      $"{artifact.Architecture} {artifact.Timestamp} {artifact.SourceNodeId}\nROLE {role}";
        return BuildPacket(peerNodeId, "CONTROL", "HELLO", payload, 2);
    }

    private static NodePacket BuildAck(NodePacket original)
    {
        return BuildPacket(original.From, "CONTROL", "ACK", original.Id, 3);
    }

    private static string ParseControlField(string payload, string name)
    {
        var normalized = payload.Replace("\\n", "\n", StringComparison.Ordinal);
        var colonPrefix = name + ":";
        var equalsPrefix = name + "=";
        foreach (var line in normalized.Split('\n', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries))
        {
            if (line.StartsWith(colonPrefix, StringComparison.Ordinal))
                return line[colonPrefix.Length..].Trim();
            if (line.StartsWith(equalsPrefix, StringComparison.Ordinal))
                return line[equalsPrefix.Length..].Trim();
        }

        return string.Empty;
    }

    private static bool TryTakePendingProbe(
        NodeSession session,
        NodePacket packet,
        out PendingProbe pending,
        out string correlation)
    {
        pending = null!;
        correlation = "none";
        if (!session.IsDirectPeer(packet.From)) return false;

        var replyTo = ParseControlField(packet.Payload, "reply_to");
        KeyValuePair<string, PendingProbe> candidate;
        if (replyTo.Length > 0)
        {
            if (!PendingProbes.TryGetValue(replyTo, out var exact) ||
                !exact.Contact.NodeId.Equals(packet.From, StringComparison.OrdinalIgnoreCase))
                return false;
            candidate = new KeyValuePair<string, PendingProbe>(replyTo, exact);
            correlation = "reply_to";
        }
        else
        {
            var legacy = PendingProbes
                .Where(item => item.Value.Contact.NodeId.Equals(packet.From, StringComparison.OrdinalIgnoreCase))
                .Take(2)
                .ToArray();
            if (legacy.Length != 1) return false;
            candidate = legacy[0];
            correlation = "legacy_single_probe";
        }

        // An exact, unguessable reply_to may legitimately return over another
        // already authenticated direct session of the same node. Incoming
        // sessions do not have KnownContact, so endpoint matching is only a
        // fallback requirement for legacy responses without correlation.
        if ((correlation != "reply_to" && !session.MatchesKnownEndpoint(candidate.Value.Contact)) ||
            !PendingProbes.TryRemove(candidate.Key, out var removed) ||
            !ReferenceEquals(candidate.Value, removed))
            return false;

        pending = removed;
        return true;
    }

    private static NodePacket BuildPacket(
        string targetNodeId,
        string category,
        string type,
        string payload,
        int ttl)
    {
        return new NodePacket
        {
            Id = GenerateMessageId(),
            Version = 2,
            From = nodeId,
            To = targetNodeId,
            Category = category,
            Type = type,
            Timestamp = (ulong)DateTimeOffset.UtcNow.ToUnixTimeSeconds(),
            Ttl = ttl,
            Hops = 0,
            ListenPort = listenPort,
            Payload = payload
        };
    }

    private static string ParseHelloRole(string payload)
    {
        foreach (var line in payload.Replace("\r\n", "\n").Split('\n'))
        {
            if (line.StartsWith("ROLE ", StringComparison.Ordinal))
            {
                return line[5..].Trim();
            }
        }

        return "slave";
    }

    private static bool TryParseHelloArtifact(string payload, out ArtifactRecord artifact)
    {
        artifact = new ArtifactRecord(string.Empty, string.Empty, 0, string.Empty, string.Empty, 0, string.Empty, string.Empty);
        var firstLine = payload.Replace("\r\n", "\n", StringComparison.Ordinal).Split('\n')[0];
        var parts = firstLine.Split(' ', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
        if (parts.Length < 7 || !long.TryParse(parts[2], out var size) || size <= 0 ||
            !long.TryParse(parts[5], out var timestamp))
        {
            return false;
        }

        artifact = new ArtifactRecord(parts[0], parts[1], size, parts[3], parts[4], timestamp, parts[6], string.Empty);
        return true;
    }

    private static async Task<bool> IsPackageStreamAsync(TcpClient client, CancellationToken cancellationToken)
    {
        var prefix = new byte[4];
        var received = 0;
        while (received < prefix.Length)
        {
            received = await client.Client.ReceiveAsync(prefix, SocketFlags.Peek, cancellationToken);
            if (received == 0)
            {
                return false;
            }

            if (received < prefix.Length)
            {
                await Task.Delay(10, cancellationToken);
            }
        }

        return prefix.AsSpan().SequenceEqual("NOO/"u8);
    }

    private static async Task ReceiveArtifactStreamSafeAsync(
        TcpClient client,
        CancellationToken cancellationToken)
    {
        using (client)
        {
            try
            {
                var result = await SelfArtifactStore.ReceiveStreamAsync(client.GetStream(), cancellationToken);
                NodeState.AppendEvent(result.Success
                    ? $"PACKAGE_STREAM_RECEIVED hash={result.Artifact!.Hash} size={result.Artifact.Size}"
                    : $"STREAM_ERROR PACKAGE {result.Message}");
            }
            catch (Exception ex) when (ex is not OperationCanceledException || !cancellationToken.IsCancellationRequested)
            {
                NodeState.AppendEvent($"STREAM_ERROR PACKAGE {ex.GetType().Name}: {ex.Message}");
            }
        }
    }

    private static string GenerateMessageId()
    {
        return $"{nodeId}_{DateTimeOffset.UtcNow.ToUnixTimeMilliseconds()}_{Random.Shared.Next(100000, 999999)}";
    }

    private static string PreviewPayload(string payload)
    {
        if (string.IsNullOrWhiteSpace(payload))
        {
            return "<empty>";
        }

        var preview = payload.Replace("\\r\\n", " | ", StringComparison.Ordinal)
            .Replace("\\n", " | ", StringComparison.Ordinal)
            .Replace("\r\n", " | ", StringComparison.Ordinal)
            .Replace('\r', ' ').Replace('\n', ' ').Trim();
        return preview.Length <= 120 ? preview : preview[..120] + "...";
    }

    private static void OnSessionClosed(NodeSession session)
    {
        AndroidRouteManager.Remove(session);
        NodeState.AppendEvent($"CONNECTION_CLOSED {session.RemoteIp}:{session.RemotePort}");
    }
}

internal static class AndroidRouteManager
{
    private static readonly ConcurrentDictionary<string, NodeSession> Routes = new(StringComparer.OrdinalIgnoreCase);

    public static int Count => Routes.Count;
    public static IReadOnlyList<string> NodeIds => Routes
        .Where(route => route.Value.IsConnected)
        .Select(route => route.Key)
        .OrderBy(value => value, StringComparer.Ordinal)
        .ToList();

    public static void Bind(string nodeId, NodeSession session)
    {
        Routes[nodeId] = session;
    }

    public static NodeSession? Find(string nodeId)
    {
        return Routes.TryGetValue(nodeId, out var session) ? session : null;
    }

    public static void Remove(NodeSession session)
    {
        foreach (var route in Routes.Where(route => ReferenceEquals(route.Value, session)).ToList())
        {
            Routes.TryRemove(route.Key, out _);
        }
    }

    public static void Reset()
    {
        foreach (var session in Routes.Values.Distinct().ToList()) session.Close();
        Routes.Clear();
    }
}

internal sealed class NodeSession
{
    private readonly TcpClient client;
    private readonly NetworkStream stream;
    private readonly Func<NodeSession, NodePacket, CancellationToken, Task> onPacket;
    private readonly Action<NodeSession> onClosed;
    private readonly SemaphoreSlim sendGate = new(1, 1);
    private readonly object waiterLock = new();
    private readonly List<TaskCompletionSource<bool>> packetWaiters = new();
    private Task? readerTask;

    public NodeSession(
        TcpClient client,
        BootstrapEntry? knownContact,
        Func<NodeSession, NodePacket, CancellationToken, Task> onPacket,
        Action<NodeSession> onClosed)
    {
        this.client = client;
        stream = client.GetStream();
        KnownContact = knownContact;
        this.onPacket = onPacket;
        this.onClosed = onClosed;

        var endpoint = client.Client.RemoteEndPoint as IPEndPoint;
        RemoteIp = endpoint?.Address.ToString() ?? knownContact?.Ip ?? string.Empty;
        RemotePort = endpoint?.Port ?? knownContact?.Port ?? 0;
    }

    public BootstrapEntry? KnownContact { get; }
    public BootstrapEntry? DirectContact { get; private set; }
    public string RemoteIp { get; }
    public int RemotePort { get; }
    public bool IsConnected => client.Connected;

    public bool IsDirectPeer(string nodeId) =>
        string.Equals(DirectPeerNodeId, nodeId, StringComparison.OrdinalIgnoreCase);

    public bool MatchesKnownEndpoint(BootstrapEntry contact) =>
        KnownContact is not null && PeerKnowledge.SameEndpoint(KnownContact, contact);

    public string? DirectPeerNodeId { get; private set; }

    public bool TryClaimDirectPeer(string nodeId)
    {
        if (string.IsNullOrEmpty(DirectPeerNodeId)) DirectPeerNodeId = KnownContact?.NodeId ?? nodeId;
        return string.Equals(DirectPeerNodeId, nodeId, StringComparison.OrdinalIgnoreCase);
    }

    public void RememberDirectContact(BootstrapEntry contact)
    {
        if (IsDirectPeer(contact.NodeId) && PeerKnowledge.IsValid(contact)) DirectContact = contact;
    }

    public void Close() => client.Dispose();

    public void Start(CancellationToken cancellationToken)
    {
        readerTask ??= ReadLoopAsync(cancellationToken);
    }

    public Task<bool> WaitForNextPacket()
    {
        var waiter = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
        lock (waiterLock)
        {
            packetWaiters.Add(waiter);
        }

        return waiter.Task;
    }

    public async Task SendAsync(NodePacket packet, CancellationToken cancellationToken, bool forceWeak = false)
    {
        packet = NodeCryptoEnvelope.WrapOutbound(packet, forceWeak);
        var packetBytes = NodePacketSerializer.SerializeBytes(packet);
        var frame = new byte[4 + packetBytes.Length];
        BinaryPrimitives.WriteUInt32BigEndian(frame.AsSpan(0, 4), (uint)packetBytes.Length);
        packetBytes.CopyTo(frame.AsSpan(4));

        await sendGate.WaitAsync(cancellationToken);
        try
        {
            await stream.WriteAsync(frame, cancellationToken);
            await stream.FlushAsync(cancellationToken);
        }
        finally
        {
            sendGate.Release();
        }
    }

    private async Task ReadLoopAsync(CancellationToken cancellationToken)
    {
        try
        {
            while (!cancellationToken.IsCancellationRequested)
            {
                var lengthBytes = new byte[4];
                await stream.ReadExactlyAsync(lengthBytes, cancellationToken);
                var length = BinaryPrimitives.ReadUInt32BigEndian(lengthBytes);
                if (length == 0 || length > 64 * 1024 * 1024)
                {
                    throw new InvalidDataException($"Invalid packet length: {length}");
                }

                var data = new byte[length];
                await stream.ReadExactlyAsync(data, cancellationToken);
                var wirePacket = NodePacketSerializer.Deserialize(data);
                if (wirePacket.Category == "CRYPTO" &&
                    wirePacket.Type == "ENVELOPE" &&
                    !wirePacket.To.Equals(
                        AndroidNodeTransport.ActiveNodeId,
                        StringComparison.OrdinalIgnoreCase))
                {
                    NodeState.AppendEvent(
                        $"CRYPTO_MISDIRECTED_DROP from={wirePacket.From} " +
                        $"intended={wirePacket.To} local={AndroidNodeTransport.ActiveNodeId}");
                    SignalPacketWaiters(receivedPacket: true);
                    continue;
                }
                var unwrap = NodeCryptoEnvelope.UnwrapInboundResult(wirePacket);
                if (unwrap.RecoveryRequired)
                {
                    await SendRecoveryRequiredAsync(wirePacket, cancellationToken);
                    SignalPacketWaiters(receivedPacket: true);
                    continue;
                }
                if (unwrap.Packet.Category == "CRYPTO" && unwrap.Packet.Type == "ENVELOPE")
                {
                    NodeState.AppendEvent($"CRYPTO_ENVELOPE_DROP from={wirePacket.From}");
                    SignalPacketWaiters(receivedPacket: true);
                    continue;
                }

                await onPacket(this, unwrap.Packet, cancellationToken);
                SignalPacketWaiters(receivedPacket: true);
            }
        }
        catch (OperationCanceledException)
        {
        }
        catch (Exception ex)
        {
            NodeState.AppendEvent($"READER_STOP {RemoteIp}:{RemotePort} {ex.GetType().Name}: {ex.Message}");
        }
        finally
        {
            client.Dispose();
            SignalPacketWaiters(receivedPacket: false);
            onClosed(this);
        }
    }

    private void SignalPacketWaiters(bool receivedPacket)
    {
        List<TaskCompletionSource<bool>> waiters;
        lock (waiterLock)
        {
            waiters = packetWaiters.ToList();
            packetWaiters.Clear();
        }

        foreach (var waiter in waiters)
        {
            waiter.TrySetResult(receivedPacket);
        }
    }

    private async Task SendRecoveryRequiredAsync(NodePacket original, CancellationToken cancellationToken)
    {
        var weak = BuildRecoveryRequired(original);
        await SendAsync(weak, cancellationToken, forceWeak: true);
    }

    private static NodePacket BuildRecoveryRequired(NodePacket original) => new()
    {
        Id = $"{AndroidNodeTransport.ActiveNodeId}_{DateTimeOffset.UtcNow.ToUnixTimeMilliseconds()}_{Random.Shared.Next(100000, 999999)}",
        Version = 2,
        From = AndroidNodeTransport.ActiveNodeId,
        To = original.From,
        Category = "CONTROL",
        Type = "ACK_RECOVERY_REQUIRED",
        Timestamp = (ulong)DateTimeOffset.UtcNow.ToUnixTimeSeconds(),
        Ttl = 1,
        Hops = 0,
        ListenPort = AndroidNodeTransport.ListenPort,
        Payload = "weak_after_strong"
    };
}

internal sealed record NodeActionResult(bool Success, string Message);
internal sealed record ProbeResult(BootstrapEntry Contact, bool Connected, bool Responded);
internal sealed record ProbeResponse(bool AdvertisesBootstrap);
internal sealed record PendingProbe(
    BootstrapEntry Contact,
    string Tier,
    TaskCompletionSource<ProbeResponse> Completion);
internal sealed record LookupReversePath(string PreviousHopNodeId, string OriginNodeId, long ExpiresAt);
internal sealed record LookupForwardPath(string NextHopNodeId, long ExpiresAt);
internal sealed record ServiceProviderEntry(BootstrapEntry Provider, long LastSeen);
internal sealed record PendingServiceQuery(string Capability, long CreatedAt);
internal sealed record ResolveReversePath(string PreviousHopNodeId, string OriginNodeId, long ExpiresAt);
internal sealed record PendingResolveRoute(string TargetNodeId, string NextHopNodeId, long ExpiresAt);
