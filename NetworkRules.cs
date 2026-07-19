namespace nodes_android;

internal sealed class NetworkRules
{
    public long SoftProbeLimit { get; set; } = 10;
    public long BootstrapSuccesses { get; set; } = 8;
    public long BootstrapStableHours { get; set; } = 48;
    public long PeerFailures { get; set; } = 8;
    public long PeerFailureHours { get; set; } = 48;
    public long LookupCyclesBeforeDemotion { get; set; } = 3;
    public long ProbeTimeoutSeconds { get; set; } = 6;
    public long LookupForwardLimit { get; set; } = 5;
    public long PunchAttemptSeconds { get; set; } = 30;
    public long PunchKeepaliveSeconds { get; set; } = 15;
    public bool ForceRelay { get; set; }

    public static NetworkRules Load()
    {
        var rules = new NetworkRules();
        var path = Path.Combine(NodeState.GetStorageRoot(), "network_rules.dat");
        if (!File.Exists(path))
        {
            rules.Save();
            return rules;
        }
        else
        {
            foreach (var line in File.ReadLines(path))
            {
                var split = line.IndexOf('=');
                if (split <= 0 || !long.TryParse(line[(split + 1)..], out var value)) continue;
                switch (line[..split])
                {
                    case "soft_probe_limit": rules.SoftProbeLimit = value; break;
                    case "bootstrap_successes": rules.BootstrapSuccesses = value; break;
                    case "bootstrap_stable_hours": rules.BootstrapStableHours = value; break;
                    case "peer_failures": rules.PeerFailures = value; break;
                    case "peer_failure_hours": rules.PeerFailureHours = value; break;
                    case "lookup_cycles_before_demotion": rules.LookupCyclesBeforeDemotion = value; break;
                    case "probe_timeout_seconds": rules.ProbeTimeoutSeconds = value; break;
                    case "lookup_forward_limit": rules.LookupForwardLimit = value; break;
                    case "punch_attempt_seconds": rules.PunchAttemptSeconds = value; break;
                    case "punch_keepalive_seconds": rules.PunchKeepaliveSeconds = value; break;
                    case "force_relay": rules.ForceRelay = value != 0; break;
                }
            }
        }
        rules.Normalize();
        return rules;
    }

    public void Save()
    {
        Normalize();
        var path = Path.Combine(NodeState.GetStorageRoot(), "network_rules.dat");
        var temp = path + ".tmp";
        File.WriteAllLines(temp, new[]
        {
            $"soft_probe_limit={SoftProbeLimit}",
            $"bootstrap_successes={BootstrapSuccesses}",
            $"bootstrap_stable_hours={BootstrapStableHours}",
            $"peer_failures={PeerFailures}",
            $"peer_failure_hours={PeerFailureHours}",
            $"lookup_cycles_before_demotion={LookupCyclesBeforeDemotion}",
            $"probe_timeout_seconds={ProbeTimeoutSeconds}",
            $"lookup_forward_limit={LookupForwardLimit}",
            $"punch_attempt_seconds={PunchAttemptSeconds}",
            $"punch_keepalive_seconds={PunchKeepaliveSeconds}",
            $"force_relay={(ForceRelay ? 1 : 0)}"
        });
        File.Move(temp, path, true);
    }

    private void Normalize()
    {
        SoftProbeLimit = Math.Max(0, SoftProbeLimit);
        BootstrapSuccesses = Math.Max(8, BootstrapSuccesses);
        BootstrapStableHours = Math.Max(48, BootstrapStableHours);
        PeerFailures = Math.Max(8, PeerFailures);
        PeerFailureHours = Math.Max(48, PeerFailureHours);
        LookupCyclesBeforeDemotion = Math.Max(3, LookupCyclesBeforeDemotion);
        ProbeTimeoutSeconds = Math.Max(1, ProbeTimeoutSeconds);
        LookupForwardLimit = Math.Clamp(LookupForwardLimit, 0, 8);
        PunchAttemptSeconds = Math.Clamp(PunchAttemptSeconds, 5, 120);
        PunchKeepaliveSeconds = Math.Clamp(PunchKeepaliveSeconds, 5, 60);
    }
}
