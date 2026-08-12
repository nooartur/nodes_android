namespace nodes_android;

internal static class NodeCommandProcessor
{
    public static async Task<string> ExecuteAsync(
        string commandLine,
        CancellationToken cancellationToken = default)
    {
        commandLine = commandLine.Trim();
        if (commandLine.Length == 0)
        {
            return string.Empty;
        }

        NodeState.AppendEvent($"GUI_COMMAND {commandLine}");
        var firstSpace = commandLine.IndexOf(' ');
        var command = (firstSpace < 0 ? commandLine : commandLine[..firstSpace]).ToLowerInvariant();
        var arguments = firstSpace < 0 ? string.Empty : commandLine[(firstSpace + 1)..].Trim();

        try
        {
            return command switch
            {
                "help" => "send, seed, bootstrap, status, routes, peers, lookup, service-lookup, service-results, program-bus, chess-core, capability, resolve, punch, secret, secret-block, topsecure",
                "send" => await SendAsync(arguments, cancellationToken),
                "seed" => await StartSeedAsync(),
                "bootstrap" => EnableBootstrap(arguments),
                "status" => Status(),
                "routes" => Routes(),
                "peers" => Peers(),
                "lookup" => await LookupAsync(arguments, cancellationToken),
                "service-lookup" => await ServiceLookupAsync(arguments, cancellationToken),
                "service-results" => ServiceResults(arguments),
                "program-bus" => ProgramBusStatus(),
                "chess-core" => NooChessNative.Status(AndroidNodeTransport.ProgramBusPath),
                "capability" => Capability(arguments),
                "resolve" => await ResolveAsync(arguments, cancellationToken),
                "punch" => await PunchAsync(arguments, cancellationToken),
                "secret" => await SecretAsync(arguments, cancellationToken),
                "secret-block" => await SecretBlockAsync(arguments, cancellationToken),
                "topsecure-for-all" or "topsecret-for-all" => TopsecureForAll(arguments),
                "topsecure" or "topsecret" => Topsecure(arguments),
                "start" => (await AndroidNodeTransport.StartBootstrapDiscoveryAsync(cancellationToken)).Message,
                "mail" => await MailAsync(arguments, cancellationToken),
                "relay" => await RelayAsync(arguments, cancellationToken),
                _ => $"unknown command: {command}"
            };
        }
        catch (Exception ex) when (ex is not OperationCanceledException)
        {
            NodeState.AppendEvent($"GUI_COMMAND_FAIL {command} {ex.GetType().Name}: {ex.Message}");
            return $"failed: {ex.Message}";
        }
    }

    private static async Task<string> SendAsync(string arguments, CancellationToken cancellationToken)
    {
        var separator = arguments.IndexOf(' ');
        if (separator <= 0)
        {
            return "usage: send <node_id> <message>";
        }

        var result = await AndroidNodeTransport.SendChatAsync(
            arguments[..separator], arguments[(separator + 1)..], cancellationToken);
        return result.Message;
    }

    private static async Task<string> StartSeedAsync()
    {
        var state = NodeState.LoadOrCreate();
        var result = await SeedService.EnableHttpAsync(state.NodeId, AndroidNodeTransport.ListenPort);
        return result.Message;
    }

    private static string EnableBootstrap(string arguments)
    {
        var seconds = 300;
        if (arguments.Length > 0 && (!int.TryParse(arguments, out seconds) || seconds <= 0))
        {
            return "usage: bootstrap [seconds]";
        }

        return AndroidNodeTransport.EnableBootstrapMode(seconds).Message;
    }

    private static string Status()
    {
        var state = NodeState.LoadOrCreate();
        return $"running node={state.NodeId} port={AndroidNodeTransport.ListenPort} " +
               $"bootstrap={(AndroidNodeTransport.IsBootstrapMode ? "ON" : "OFF")}";
    }

    private static string Routes()
    {
        return $"bootstrap={NodeState.LoadBootstraps().Count} hard={NodeState.LoadPeers().Count} " +
               $"soft={NodeState.SoftPeerCount} runtime={AndroidNodeTransport.RuntimeRouteCount}";
    }

    private static string Peers()
    {
        return $"hard={NodeState.LoadPeers().Count} runtime=" +
               string.Join(',', AndroidNodeTransport.RuntimeNodeIds);
    }

    private static async Task<string> LookupAsync(string arguments, CancellationToken cancellationToken)
    {
        var parts = arguments.Split(' ', 2, StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
        if (parts.Length == 0) return "usage: lookup <node_id> [mail|chat|service:name]";
        return (await AndroidNodeTransport.StartLookupAsync(
            parts[0], parts.Length == 2 ? parts[1] : "mail", cancellationToken)).Message;
    }

    private static async Task<string> ServiceLookupAsync(
        string arguments,
        CancellationToken cancellationToken)
    {
        var capability = arguments.Split(' ', StringSplitOptions.RemoveEmptyEntries).FirstOrDefault() ?? string.Empty;
        if (capability.Length == 0) return "usage: service-lookup <capability>";
        return (await AndroidNodeTransport.StartServiceLookupAsync(capability, cancellationToken)).Message;
    }

    private static string ServiceResults(string arguments)
    {
        var queryId = arguments.Split(' ', StringSplitOptions.RemoveEmptyEntries).FirstOrDefault() ?? string.Empty;
        if (queryId.Length == 0) return "usage: service-results <query_id>";
        var results = AndroidNodeTransport.GetServiceResults(queryId);
        return results.Count == 0
            ? "no providers received"
            : string.Join(Environment.NewLine, results.Select(result =>
                $"{result.ProviderNodeId} {result.Ip}:{result.Port} capability={result.Capability}"));
    }

    private static string ProgramBusStatus() =>
        $"program-bus open={(AndroidNodeTransport.IsProgramBusOpen ? 1 : 0)} path={AndroidNodeTransport.ProgramBusPath}";

    private static string Capability(string arguments)
    {
        var parts = arguments.Split(' ', 2,
            StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
        if (parts.Length != 2 || !parts[0].Equals("add", StringComparison.OrdinalIgnoreCase))
            return "usage: capability add <name>";
        return AndroidNodeTransport.AddCapability(parts[1])
            ? $"capability added: {parts[1].ToLowerInvariant()}"
            : "invalid or already registered capability";
    }

    private static async Task<string> ResolveAsync(string arguments, CancellationToken cancellationToken)
    {
        var target = arguments.Split(' ', StringSplitOptions.RemoveEmptyEntries).FirstOrDefault() ?? string.Empty;
        if (target.Length == 0) return "usage: resolve <node_id>";
        return (await AndroidNodeTransport.StartResolveAsync(target, cancellationToken)).Message;
    }

    private static async Task<string> PunchAsync(string arguments, CancellationToken cancellationToken)
    {
        var target = arguments.Split(' ', StringSplitOptions.RemoveEmptyEntries).FirstOrDefault() ?? string.Empty;
        if (target.Length == 0) return "usage: punch <node_id>";
        return (await AndroidNodeTransport.StartPunchAsync(target, cancellationToken)).Message;
    }

    private static async Task<string> SecretAsync(string arguments, CancellationToken cancellationToken)
    {
        var parts = arguments.Split(' ', 3, StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
        if (parts.Length < 2)
        {
            return "usage: secret <node_id> <secret_word> <blocking_time>";
        }

        var blockSeconds = 0UL;
        if (parts.Length >= 3 && !ulong.TryParse(parts[2], out blockSeconds))
        {
            return "usage: secret <node_id> <secret_word> <blocking_time>";
        }

        var status = NodeCryptoState.SetSecret(parts[0], parts[1], blockSeconds);
        var offer = await AndroidNodeTransport.SendCryptoOfferAsync(parts[0], cancellationToken);
        if (blockSeconds > 0)
        {
            var block = await AndroidNodeTransport.SendCryptoBlockAsync(parts[0], blockSeconds, cancellationToken);
            status = $"{status}; {block.Message}";
        }
        return offer.Success ? status : $"{status}; {offer.Message}";
    }

    private static async Task<string> SecretBlockAsync(string arguments, CancellationToken cancellationToken)
    {
        var parts = arguments.Split(' ', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
        if (parts.Length != 2 || !ulong.TryParse(parts[1], out var blockSeconds))
        {
            return "usage: secret-block <node_id> <blocking_time>";
        }

        return (await AndroidNodeTransport.SendCryptoBlockAsync(parts[0], blockSeconds, cancellationToken)).Message;
    }

    private static string TopsecureForAll(string arguments)
    {
        var mode = arguments.Trim().ToLowerInvariant();
        return mode switch
        {
            "on" => NodeCryptoState.SetGlobalTopsecure(true),
            "off" => NodeCryptoState.SetGlobalTopsecure(false),
            _ => "usage: topsecure-for-all on|off"
        };
    }

    private static string Topsecure(string arguments)
    {
        var parts = arguments.Split(' ', 2, StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
        if (parts.Length == 0)
        {
            return "usage: topsecure <node_id> on|off|default";
        }

        if (parts.Length == 1 || parts[1].Equals("status", StringComparison.OrdinalIgnoreCase))
        {
            return NodeCryptoState.Status(parts[0]);
        }

        return parts[1].ToLowerInvariant() switch
        {
            "on" => NodeCryptoState.SetPeerTopsecure(parts[0], true),
            "off" => NodeCryptoState.SetPeerTopsecure(parts[0], false),
            "default" => NodeCryptoState.SetPeerTopsecure(parts[0], null),
            _ => "usage: topsecure <node_id> on|off|default"
        };
    }

    private static async Task<string> MailAsync(string arguments, CancellationToken cancellationToken)
    {
        var separator = arguments.IndexOf(' ');
        var mode = (separator < 0 ? arguments : arguments[..separator]).ToLowerInvariant();
        var rest = separator < 0 ? string.Empty : arguments[(separator + 1)..].Trim();
        if (mode == "status")
        {
            return string.Join(' ', new[] { "inbox", "outbox", "sent", "receipts", "relay" }
                .Select(folder => $"{folder}={MailStore.List(folder).Count}"));
        }
        if (mode is "inbox" or "outbox" or "sent" or "receipts" or "relay")
        {
            return $"{mode}={MailStore.List(mode).Count}";
        }
        if (mode == "read")
        {
            foreach (var folder in new[] { "inbox", "outbox", "sent", "receipts", "relay" })
            {
                if (MailStore.Read(folder, rest) is MailMessage mail) return $"{mail.Id} from={mail.From} to={mail.To} {mail.Body}";
                if (MailStore.Read(folder, rest) is MailReceipt receipt) return $"{receipt.Id} mail={receipt.MailId} {receipt.Status}";
            }
            return "not found";
        }
        if (mode == "retry")
        {
            return rest.Length == 0
                ? $"retry started: {await AndroidNodeTransport.RetryAllMailAsync(cancellationToken)}"
                : (await AndroidNodeTransport.RetryMailAsync(rest, cancellationToken)).Message;
        }
        if (mode == "delete") return MailStore.Delete(rest) ? "deleted" : "not found";
        if (mode.Length == 32 && mode.All(Uri.IsHexDigit) && rest.Length > 0)
        {
            return (await AndroidNodeTransport.SendMailAsync(mode, rest, cancellationToken: cancellationToken)).Message;
        }
        return "usage: mail status|inbox|outbox|sent|receipts|relay|read <id>|retry [id]|delete <id>|<node_id> <body>";
    }

    private static async Task<string> RelayAsync(string arguments, CancellationToken cancellationToken)
    {
        var parts = arguments.Split(' ', 2, StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
        var action = parts.FirstOrDefault()?.ToLowerInvariant() ?? "status";
        var peer = parts.Length > 1 ? parts[1] : string.Empty;
        switch (action)
        {
            case "start": RelayService.Start(); return "relay started";
            case "stop": RelayService.Stop(); return "relay stopped";
            case "status": return $"relay={(RelayService.IsRunning ? "running" : "stopped")} corridors={RelayService.Snapshot().Count} allowed={RelayService.PermittedClients().Count}";
            case "request": return (await RelayService.RequestAsync(peer, cancellationToken)).Message;
            case "approve": return (await RelayService.ApproveAsync(peer, cancellationToken)).Message;
            case "reject": return (await RelayService.RejectAsync(peer, cancellationToken)).Message;
            case "cancel": return (await RelayService.CancelAsync(peer, cancellationToken)).Message;
            case "close": return (await RelayService.CloseAsync(peer, cancellationToken)).Message;
            case "revoke": return (await RelayService.RevokeAsync(peer, cancellationToken)).Message;
            case "allow": return RelayService.Allow(peer) ? "peer allowed" : "invalid peer";
            case "socks": return (await RelayTrafficService.StartSocksAsync(peer)).Message;
            case "socks-stop": await RelayTrafficService.StopSocksAsync(); return "SOCKS stopped";
            default: return "usage: relay start|stop|status|request|approve|reject|cancel|close|allow|revoke|socks|socks-stop [node_id]";
        }
    }
}
