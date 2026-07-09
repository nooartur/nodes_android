using System.Security.Cryptography;
using System.Text;

namespace nodes_android;

internal sealed record NodeCryptoPeerState(
    string PeerId,
    bool? TopsecureOverride,
    ulong SecretEpoch,
    ulong BlockedUntil,
    string LastWordHash,
    bool CurrentSecretExists);

internal static class NodeCryptoState
{
    private static readonly object FileLock = new();
    private const string WordDomain = "nodes.crypto.v0.1.word.noo";

    public static bool GlobalTopsecure
    {
        get
        {
            lock (FileLock) return Load().GlobalTopsecure;
        }
    }

    public static string SetGlobalTopsecure(bool enabled)
    {
        lock (FileLock)
        {
            var state = Load();
            Save(state with { GlobalTopsecure = enabled });
        }

        NodeState.AppendEvent($"CRYPTO_TOPSECURE_ALL {(enabled ? "on" : "off")}");
        return $"topsecure-for-all {(enabled ? "on" : "off")}";
    }

    public static string SetPeerTopsecure(string peerId, bool? value)
    {
        peerId = NormalizePeer(peerId);
        if (!IsValidNodeId(peerId)) return "usage: topsecure <node_id> on|off|default";

        lock (FileLock)
        {
            var state = Load();
            var peer = state.GetPeer(peerId) with { TopsecureOverride = value };
            Save(state.Upsert(peer));
        }

        NodeState.AppendEvent($"CRYPTO_TOPSECURE peer={peerId} value={TopsecureText(value)}");
        return Status(peerId);
    }

    public static string SetSecret(string peerId, string word, ulong blockSeconds)
    {
        peerId = NormalizePeer(peerId);
        if (!IsValidNodeId(peerId) || word.Length == 0) return "usage: secret <node_id> <secret_word> <blocking_time>";

        lock (FileLock)
        {
            var state = Load();
            var peer = state.GetPeer(peerId);
            var wordHash = Sha256Hex(WordDomain + "\0" + word);
            var repeated = peer.LastWordHash.Length > 0 && string.Equals(peer.LastWordHash, wordHash, StringComparison.Ordinal);
            var blockedUntil = blockSeconds > 0
                ? (ulong)DateTimeOffset.UtcNow.AddSeconds(blockSeconds).ToUnixTimeSeconds()
                : peer.BlockedUntil;
            peer = peer with
            {
                SecretEpoch = repeated ? peer.SecretEpoch : peer.SecretEpoch + 1,
                CurrentSecretExists = true,
                LastWordHash = repeated ? peer.LastWordHash : wordHash,
                BlockedUntil = blockedUntil
            };
            Save(state.Upsert(peer));
        }

        NodeState.AppendEvent($"CRYPTO_SECRET peer={peerId} block={blockSeconds}");
        return Status(peerId);
    }

    public static string SetRecoverySecret(string peerId, string word)
    {
        peerId = NormalizePeer(peerId);
        if (!IsValidNodeId(peerId) || word.Length == 0) return "invalid recovery secret";

        lock (FileLock)
        {
            var state = Load();
            var peer = state.GetPeer(peerId) with
            {
                SecretEpoch = 1,
                CurrentSecretExists = true,
                LastWordHash = Sha256Hex(WordDomain + "\0" + word),
                BlockedUntil = 0
            };
            Save(state.Upsert(peer));
        }

        NodeState.AppendEvent($"CRYPTO_RECOVERY_SECRET peer={peerId}");
        return Status(peerId);
    }

    public static bool EffectiveTopsecure(string peerId)
    {
        peerId = NormalizePeer(peerId);
        lock (FileLock)
        {
            var state = Load();
            var peer = state.Peers.FirstOrDefault(item => item.PeerId.Equals(peerId, StringComparison.OrdinalIgnoreCase));
            return peer?.TopsecureOverride ?? state.GlobalTopsecure;
        }
    }

    public static string Status(string peerId)
    {
        peerId = NormalizePeer(peerId);
        lock (FileLock)
        {
            var state = Load();
            var peer = state.GetPeer(peerId);
            var effective = peer.TopsecureOverride ?? state.GlobalTopsecure;
            return $"crypto peer={peerId} topsecure={(effective ? "on" : "off")} " +
                   $"override={TopsecureText(peer.TopsecureOverride)} epoch={peer.SecretEpoch} " +
                   $"strong={(peer.CurrentSecretExists ? "yes" : "no")} blocked_until={peer.BlockedUntil}";
        }
    }

    public static NodeCryptoPeerState GetPeerState(string peerId)
    {
        peerId = NormalizePeer(peerId);
        lock (FileLock)
        {
            return Load().GetPeer(peerId);
        }
    }

    private static CryptoFileState Load()
    {
        var path = StatePath();
        if (!File.Exists(path)) return new CryptoFileState(false, []);

        var global = false;
        var peers = new List<NodeCryptoPeerState>();
        foreach (var line in File.ReadLines(path))
        {
            if (line.StartsWith("global_topsecure=", StringComparison.Ordinal))
            {
                global = ParseTopsecure(line["global_topsecure=".Length..]) ?? false;
                continue;
            }

            var parts = line.Split(' ', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
            if (parts.Length < 2 || parts[0] != "peer") continue;

            var peerId = NormalizePeer(parts[1]);
            if (!IsValidNodeId(peerId)) continue;

            bool? topsecure = null;
            ulong epoch = 0;
            ulong blockedUntil = 0;
            var wordHash = string.Empty;
            var strong = false;
            foreach (var part in parts.Skip(2))
            {
                var split = part.IndexOf('=');
                if (split <= 0) continue;
                var key = part[..split];
                var value = part[(split + 1)..];
                if (key == "topsecure") topsecure = ParseTopsecure(value);
                else if (key == "epoch") _ = ulong.TryParse(value, out epoch);
                else if (key == "blocked_until") _ = ulong.TryParse(value, out blockedUntil);
                else if (key == "word_hash") wordHash = value;
                else if (key == "strong") strong = ParseTopsecure(value) ?? false;
            }

            peers.Add(new NodeCryptoPeerState(peerId, topsecure, epoch, blockedUntil, wordHash, strong));
        }

        return new CryptoFileState(global, peers);
    }

    private static void Save(CryptoFileState state)
    {
        var path = StatePath();
        var lines = new List<string>
        {
            "version=1",
            $"global_topsecure={(state.GlobalTopsecure ? "on" : "off")}"
        };
        lines.AddRange(state.Peers
            .OrderBy(item => item.PeerId, StringComparer.Ordinal)
            .Select(peer => $"peer {peer.PeerId} topsecure={TopsecureText(peer.TopsecureOverride)} " +
                            $"epoch={peer.SecretEpoch} blocked_until={peer.BlockedUntil} " +
                            $"strong={(peer.CurrentSecretExists ? "on" : "off")} word_hash={peer.LastWordHash}"));
        File.WriteAllLines(path, lines);
    }

    private static string StatePath()
    {
        var root = FileSystem.AppDataDirectory;
        Directory.CreateDirectory(root);
        return Path.Combine(root, "crypto_state.dat");
    }

    private static bool IsValidNodeId(string value) => value.Length == 32 && value.All(Uri.IsHexDigit);
    private static string NormalizePeer(string value) => value.Trim().ToLowerInvariant();

    private static bool? ParseTopsecure(string value) => value.ToLowerInvariant() switch
    {
        "on" or "1" or "true" => true,
        "off" or "0" or "false" => false,
        _ => null
    };

    private static string TopsecureText(bool? value) => value.HasValue ? value.Value ? "on" : "off" : "default";

    private static string Sha256Hex(string text)
    {
        var bytes = SHA256.HashData(Encoding.UTF8.GetBytes(text));
        return Convert.ToHexString(bytes).ToLowerInvariant();
    }

    private sealed record CryptoFileState(bool GlobalTopsecure, IReadOnlyList<NodeCryptoPeerState> Peers)
    {
        public NodeCryptoPeerState GetPeer(string peerId) =>
            Peers.FirstOrDefault(item => item.PeerId.Equals(peerId, StringComparison.OrdinalIgnoreCase)) ??
            new NodeCryptoPeerState(peerId, null, 0, 0, string.Empty, false);

        public CryptoFileState Upsert(NodeCryptoPeerState peer)
        {
            var next = Peers.Where(item => !item.PeerId.Equals(peer.PeerId, StringComparison.OrdinalIgnoreCase)).ToList();
            next.Add(peer);
            return this with { Peers = next };
        }
    }
}
