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
    private static readonly ConcurrentDictionary<string, byte> ActiveArtifactTransfers = new(StringComparer.Ordinal);
    private static readonly ConcurrentDictionary<string, byte> ActiveLanProbes = new(StringComparer.OrdinalIgnoreCase);
    private static CancellationTokenSource lifetime = new();
    private static TcpListener? listener;
    private static Task? acceptTask;
    private static int listenPort;
    private static string nodeId = string.Empty;
    private static long bootstrapModeUntil;

    public static int ListenPort => listenPort;
    public static string ActiveNodeId => nodeId;
    public static int RuntimeRouteCount => AndroidRouteManager.Count;
    public static IReadOnlyList<string> RuntimeNodeIds => AndroidRouteManager.NodeIds;
    public static bool IsBootstrapMode => DateTimeOffset.UtcNow.ToUnixTimeSeconds() <
                                          Interlocked.Read(ref bootstrapModeUntil);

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
        return new NodeActionResult(true, $"bootstrap enabled for {seconds} seconds");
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
            var result = await ProbeAsync(contact, "lan", lifetime.Token, requireDirect: true);
            NodeState.AppendEvent(result.Responded
                ? $"LAN_CONNECTED peer={contact.NodeId} {contact.Ip}:{contact.Port}"
                : $"LAN_NO_REPLY peer={contact.NodeId} {contact.Ip}:{contact.Port}");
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
        if (!await ReplyPacketAsync(targetNodeId, packet, cancellationToken))
        {
            return new NodeActionResult(false, "no runtime route to node");
        }

        PendingAcks[packet.Id] = packet;
        NodeState.AppendEvent($"SEND {packet.Id} -> {targetNodeId}");
        NodeState.AppendEvent($"MESSAGE_SENT to {targetNodeId} {message}");
        return new NodeActionResult(true, "message sent");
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
        if (!await ReplyPacketAsync(targetNodeId, packet, cancellationToken))
            return new NodeActionResult(false, "no runtime route to relay peer");
        PendingAcks[packet.Id] = packet;
        NodeState.AppendEvent($"RELAY_{type} to={targetNodeId} relay_id={relayId}");
        return new NodeActionResult(true, type.ToLowerInvariant());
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
        if (!await ReplyPacketAsync(mail.To, packet, cancellationToken))
        {
            NodeState.AppendEvent($"MAIL_QUEUED {mail.Id} -> {mail.To}");
            return new NodeActionResult(false, "mail queued: no runtime route");
        }

        PendingAcks[packet.Id] = packet;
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

            var bootstraps = NodeState.LoadBootstraps();
            NodeState.AppendEvent($"BOOTSTRAP_START count={bootstraps.Count}");
            var bootstrapResults = await ProbeAllAsync(bootstraps, "bootstrap", cancellationToken);
            var bootstrapReplies = bootstrapResults.Count(result => result.Responded);

            if (bootstrapReplies == 0 && bootstraps.Count > 0)
            {
                NodeState.AppendEvent("BOOTSTRAP_RETRY waiting_for_network");
                await Task.Delay(TimeSpan.FromSeconds(3), cancellationToken);
                bootstrapResults = await ProbeAllAsync(bootstraps, "bootstrap-retry", cancellationToken);
                bootstrapReplies = bootstrapResults.Count(result => result.Responded);
            }

            if (bootstrapReplies > 0)
            {
                NodeState.AppendEvent($"BOOTSTRAP_DONE replied={bootstrapReplies} total={bootstraps.Count}");
                return new NodeActionResult(true, $"online via bootstrap {bootstrapReplies}/{bootstraps.Count}");
            }

            var peers = NodeState.LoadPeers();
            NodeState.AppendEvent($"BOOTSTRAP_FALLBACK peers={peers.Count}");
            var peerResults = await ProbeAllAsync(peers, "peer", cancellationToken);
            var peerReplies = peerResults.Count(result => result.Responded);
            NodeState.AppendEvent($"PEER_FALLBACK_DONE replied={peerReplies} total={peers.Count}");

            return peerReplies > 0
                ? new NodeActionResult(true, $"online via peers {peerReplies}/{peers.Count}")
                : new NodeActionResult(false, "no bootstrap or peer replied");
        }
        finally
        {
            StartupGate.Release();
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
            AndroidRouteManager.Reset();
            PendingAcks.Clear();
            ActiveArtifactTransfers.Clear();
            ActiveLanProbes.Clear();
            nodeId = string.Empty;
            listenPort = 0;
            var stoppingAcceptTask = acceptTask;
            acceptTask = null;
            if (stoppingAcceptTask is not null)
            {
                try { await stoppingAcceptTask.WaitAsync(TimeSpan.FromSeconds(2), cancellationToken); }
                catch (OperationCanceledException) { }
                catch (TimeoutException) { }
            }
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
        NodeShutdownService.ResetAfterStart();
        var artifactResult = await SelfArtifactStore.RegisterInstalledAsync(nodeId, cancellationToken);
        if (!artifactResult.Success)
        {
            NodeState.AppendEvent("TRANSPORT_START artifact registration failed");
        }

        StartListener();
        LanDiscoveryService.Start(nodeId, listenPort);
        var seedResult = await SeedService.InitializeAsync(nodeId, listenPort, cancellationToken);
        if (!seedResult.Success)
        {
            NodeState.AppendEvent("SEED_START_FAIL " + seedResult.Message);
        }

        NodeState.AppendEvent($"TRANSPORT_STARTED port={listenPort} role=slave");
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
            .DistinctBy(contact => contact.NodeId, StringComparer.OrdinalIgnoreCase)
            .ToList();
        return await Task.WhenAll(distinct.Select(contact => ProbeAsync(contact, source, cancellationToken)));
    }

    private static async Task<ProbeResult> ProbeAsync(
        BootstrapEntry contact,
        string source,
        CancellationToken cancellationToken,
        bool requireDirect = false)
    {
        NodeSession? session = null;
        try
        {
            session = await GetOrConnectSessionAsync(contact, cancellationToken, requireDirect);
            var response = session.WaitForNextPacket();

            var request = BuildBootstrapRequest(contact.NodeId);
            await SendInitialPacketAsync(session, request, cancellationToken);
            PendingAcks[request.Id] = request;
            NodeState.AppendEvent($"BOOTSTRAP_REQUEST_SENT source={source} peer={contact.NodeId}");

            await Task.Delay(TimeSpan.FromSeconds(2), cancellationToken);
            var hello = BuildHello(contact.NodeId);
            if (!await ReplyPacketAsync(contact.NodeId, hello, cancellationToken))
            {
                await SendInitialPacketAsync(session, hello, cancellationToken);
            }

            PendingAcks[hello.Id] = hello;
            NodeState.AppendEvent($"HELLO_SENT peer={contact.NodeId}");

            var responded = await WaitForResponseAsync(response, cancellationToken);
            if (!responded)
            {
                NodeState.AppendEvent($"CONTACT_NO_REPLY source={source} peer={contact.NodeId}");
            }

            return new ProbeResult(contact, true, responded);
        }
        catch (OperationCanceledException) when (!cancellationToken.IsCancellationRequested)
        {
            NodeState.AppendEvent($"CONTACT_TIMEOUT source={source} {contact.Ip}:{contact.Port}");
            return new ProbeResult(contact, session is not null, false);
        }
        catch (Exception ex)
        {
            NodeState.AppendEvent($"CONTACT_FAIL source={source} {contact.Ip}:{contact.Port} {ex.GetType().Name}: {ex.Message}");
            return new ProbeResult(contact, false, false);
        }
    }

    private static async Task<NodeSession> GetOrConnectSessionAsync(
        BootstrapEntry contact,
        CancellationToken cancellationToken,
        bool requireDirect = false)
    {
        if (AndroidRouteManager.Find(contact.NodeId) is { IsConnected: true } known &&
            (!requireDirect || known.IsDirectPeer(contact.NodeId)))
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

    private static async Task OnPacketAsync(NodeSession session, NodePacket packet, CancellationToken cancellationToken)
    {
        if (string.IsNullOrWhiteSpace(packet.From) || string.IsNullOrWhiteSpace(packet.Id))
        {
            NodeState.AppendEvent("PACKET_REJECT missing from/id");
            return;
        }

        var direct = packet.Hops == 0 && session.TryClaimDirectPeer(packet.From);
        if (direct) AndroidRouteManager.Bind(packet.From, session);
        var sender = BuildSender(session, packet);
        if (direct) NodeState.ObserveDirectPeer(sender);
        NodeState.AppendEvent(
            $"RECV {packet.Category}/{packet.Type} from={packet.From} route={session.RemoteIp}:{session.RemotePort} payload={PreviewPayload(packet.Payload)}");

        if (packet.Category == "CONTROL" && packet.Type == "ACK")
        {
            var matched = PendingAcks.TryRemove(packet.Payload, out _);
            NodeState.AppendEvent($"ACK_RECV id={packet.Payload} matched={matched}");
            return;
        }

        if (packet.Category == "CONTROL" && packet.Type == "ACK_RECOVERY_REQUIRED")
        {
            var token = Convert.ToHexString(RandomNumberGenerator.GetBytes(16)).ToLowerInvariant();
            NodeCryptoState.SetRecoverySecret(packet.From, token);
            var rekey = BuildPacket(packet.From, "CONTROL", "CRYPTO_REKEY", token, 1);
            if (await ReplyPacketAsync(packet.From, rekey, cancellationToken, forceWeak: true))
            {
                NodeState.AppendEvent($"CRYPTO_REKEY_TX peer={packet.From}");
            }
            return;
        }

        if (packet.Category == "CONTROL" && packet.Type == "CRYPTO_REKEY")
        {
            var token = packet.Payload.Trim();
            if (token.Length > 0)
            {
                NodeCryptoState.SetRecoverySecret(packet.From, token);
                NodeState.AppendEvent($"CRYPTO_REKEY_RX peer={packet.From}");
            }
            return;
        }

        if (NeedsAck(packet))
        {
            if (await ReplyPacketAsync(packet.From, BuildAck(packet), cancellationToken))
            {
                NodeState.AppendEvent($"ACK_SEND id={packet.Id}");
            }
        }

        if (packet.Category == "CONTROL" && packet.Type == "BOOTSTRAP_RESPONSE")
        {
            var saved = NodeState.SaveSuggestedPeers(packet.Payload, packet.Hops + 1);
            NodeState.AppendEvent($"BOOTSTRAP_RESPONSE peers={saved.Parsed} added={saved.Added}");
            return;
        }

        if (packet.Category == "CONTROL" && packet.Type == "BOOTSTRAP_REQUEST")
        {
            if (IsBootstrapMode)
            {
                var contacts = NodeState.LoadPeers().Take(8).Select(peer => peer.ToString());
                var payload = "capabilities=chat,relay,artifact-store,bootstrap\\n" +
                              string.Join("\\n", contacts);
                var response = BuildPacket(packet.From, "CONTROL", "BOOTSTRAP_RESPONSE", payload, 2);
                if (await ReplyPacketAsync(packet.From, response, cancellationToken))
                {
                    NodeState.AppendEvent($"BOOTSTRAP_RESPONSE {packet.From}");
                }
            }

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
            var saved = NodeState.SaveSuggestedPeers(packet.Payload, packet.Hops + 1);
            NodeState.AppendEvent($"PEERS_RECV parsed={saved.Parsed} added={saved.Added}");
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
                if (await ReplyPacketAsync(mail.From, receiptPacket, cancellationToken))
                {
                    PendingAcks[receiptPacket.Id] = receiptPacket;
                    NodeState.AppendEvent($"MAIL_RECEIPT_TX mail_id={mail.Id} to={mail.From} status=received");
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

    private static bool NeedsAck(NodePacket packet)
    {
        return packet.Category is "DATA" or "PACKAGE" or "CONTROL" or "MAIL" ||
               packet.Category == "RELAY" && packet.Type is not ("RELAY_DATA" or "RELAY_UDP_DATA");
    }

    private static async Task<bool> ReplyPacketAsync(
        string targetNodeId,
        NodePacket packet,
        CancellationToken cancellationToken,
        bool forceWeak = false)
    {
        var session = AndroidRouteManager.Find(targetNodeId);
        if (session is null || !session.IsConnected)
        {
            return false;
        }

        await session.SendAsync(packet, cancellationToken, forceWeak);
        return true;
    }

    private static Task SendInitialPacketAsync(
        NodeSession session,
        NodePacket packet,
        CancellationToken cancellationToken)
    {
        return session.SendAsync(packet, cancellationToken);
    }

    private static NodePacket BuildBootstrapRequest(string peerNodeId)
    {
        return BuildPacket(peerNodeId, "CONTROL", "BOOTSTRAP_REQUEST", "android,maui", 2);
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
    public string RemoteIp { get; }
    public int RemotePort { get; }
    public bool IsConnected => client.Connected;

    public bool IsDirectPeer(string nodeId) =>
        string.Equals(DirectPeerNodeId, nodeId, StringComparison.OrdinalIgnoreCase);

    public string? DirectPeerNodeId { get; private set; }

    public bool TryClaimDirectPeer(string nodeId)
    {
        if (string.IsNullOrEmpty(DirectPeerNodeId)) DirectPeerNodeId = KnownContact?.NodeId ?? nodeId;
        return string.Equals(DirectPeerNodeId, nodeId, StringComparison.OrdinalIgnoreCase);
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
                var unwrap = NodeCryptoEnvelope.UnwrapInboundResult(wirePacket);
                if (unwrap.RecoveryRequired)
                {
                    await SendAsync(BuildRecoveryRequired(wirePacket), cancellationToken, forceWeak: true);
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
