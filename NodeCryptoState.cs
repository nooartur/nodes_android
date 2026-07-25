using System.Security.Cryptography;
using System.Text;

namespace nodes_android;

internal sealed record NodeCryptoPeerState(
    string PeerId,
    bool? TopsecureOverride,
    ulong SecretEpoch,
    ulong OutboundEpoch,
    ulong InboundEpoch,
    ulong BlockedUntil,
    string LastWordHash,
    string OutboundWordHash,
    string InboundWordHash,
    string PendingWordHash,
    string LocalSecretNonce,
    string RemoteSecretNonce,
    string InboundOfferHash,
    string InboundOfferNonce,
    bool CurrentSecretExists,
    bool OutboundStrong,
    bool InboundStrong);

internal static class NodeCryptoState
{
    private static readonly object FileLock = new();
    private const string WordDomain = "nodes.crypto.v0.1.word.noo";
    private const string TranscriptDomain = "nodes.crypto.v0.1.secret-accept.noo";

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

    public static string CreateRandomSecretWord() => RandomHex(32);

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
        _ = blockSeconds;
        peerId = NormalizePeer(peerId);
        if (!IsValidNodeId(peerId) || word.Length == 0) return "usage: secret <node_id> <secret_word> <blocking_time>";

        lock (FileLock)
        {
            var state = Load();
            var peer = state.GetPeer(peerId);
            var localNodeId = NodeState.LoadOrCreate().NodeId;
            peer = peer with
            {
                PendingWordHash = OfferHashFromWord(word, localNodeId, peerId),
                LocalSecretNonce = string.Empty,
                RemoteSecretNonce = string.Empty
            };
            Save(state.Upsert(peer));
        }

        NodeState.AppendEvent($"CRYPTO_SECRET peer={peerId}");
        return Status(peerId);
    }

    public static string BlockSecretChanges(string peerId, ulong blockSeconds)
    {
        return ApplySecretBlock(peerId, blockSeconds, "CRYPTO_BLOCK");
    }

    public static string ApplySecretBlock(string peerId, ulong blockSeconds, string eventName)
    {
        peerId = NormalizePeer(peerId);
        if (!IsValidNodeId(peerId) || blockSeconds == 0) return "usage: secret-block <node_id> <blocking_time>";

        lock (FileLock)
        {
            var state = Load();
            var peer = state.GetPeer(peerId) with
            {
                BlockedUntil = (ulong)DateTimeOffset.UtcNow.AddSeconds(blockSeconds).ToUnixTimeSeconds()
            };
            Save(state.Upsert(peer));
        }

        NodeState.AppendEvent($"{eventName} peer={peerId} seconds={blockSeconds}");
        return Status(peerId);
    }

    public static (bool Success, bool Applied, string Nonce, string Status) AcceptSecretOffer(string peerId, string offerHash)
    {
        peerId = NormalizePeer(peerId);
        offerHash = offerHash.Trim().ToLowerInvariant();
        if (!IsValidNodeId(peerId) || !IsValidHash(offerHash)) return (false, false, string.Empty, "invalid crypto offer");

        lock (FileLock)
        {
            var state = Load();
            var peer = state.GetPeer(peerId);
            var localNodeId = NodeState.LoadOrCreate().NodeId;
            var repeatedOffer = string.Equals(peer.InboundOfferHash, offerHash, StringComparison.Ordinal) &&
                                IsValidNonce(peer.InboundOfferNonce);
            var nonce = repeatedOffer ? peer.InboundOfferNonce : RandomHex(16);
            var blocked = peer.BlockedUntil > (ulong)DateTimeOffset.UtcNow.ToUnixTimeSeconds();
            if (!blocked && !repeatedOffer)
            {
                peer = SetMaterial(peer, StrongMaterialFromOffer(peerId, localNodeId, offerHash, nonce), outboundStrong: false, inboundStrong: true);
                // Retain the accepted transcript so retransmission of the same
                // offer returns the same nonce and never advances the epoch.
                peer = peer with { InboundOfferHash = offerHash, InboundOfferNonce = nonce };
            }
            Save(state.Upsert(peer));
            NodeState.AppendEvent(blocked
                ? $"CRYPTO_OFFER_BLOCKED_FAKE_ACCEPT peer={peerId}"
                : repeatedOffer
                    ? $"CRYPTO_OFFER_REPEAT peer={peerId}"
                    : $"CRYPTO_OFFER_RX peer={peerId}");
            return (true, !blocked && !repeatedOffer, nonce, Status(peerId));
        }
    }

    public static string CompleteSecretAccept(string peerId, string nonce)
    {
        peerId = NormalizePeer(peerId);
        nonce = nonce.Trim().ToLowerInvariant();
        if (!IsValidNodeId(peerId) || !IsValidNonce(nonce)) return "invalid crypto accept";

        lock (FileLock)
        {
            var state = Load();
            var peer = state.GetPeer(peerId);
            if (peer.PendingWordHash.Length == 0) return "crypto offer is not pending";
            var localNodeId = NodeState.LoadOrCreate().NodeId;
            peer = peer with { RemoteSecretNonce = nonce };
            var blocked = peer.BlockedUntil > (ulong)DateTimeOffset.UtcNow.ToUnixTimeSeconds();
            if (blocked)
            {
                peer = peer with { PendingWordHash = string.Empty };
            }
            else
            {
                peer = SetMaterial(peer, StrongMaterialFromOffer(localNodeId, peerId, peer.PendingWordHash, nonce), outboundStrong: true, inboundStrong: false);
            }
            Save(state.Upsert(peer));
            if (blocked)
            {
                NodeState.AppendEvent($"CRYPTO_ACCEPT_BLOCKED_IGNORED peer={peerId}");
                return Status(peerId);
            }
        }

        NodeState.AppendEvent($"CRYPTO_ACCEPT_RX peer={peerId}");
        return Status(peerId);
    }

    public static string BuildOfferPayload(string peerId)
    {
        peerId = NormalizePeer(peerId);
        lock (FileLock)
        {
            var offer = Load().GetPeer(peerId).PendingWordHash;
            return offer.Length == 0 ? string.Empty : $"offer:{offer}\n";
        }
    }

    private static NodeCryptoPeerState SetMaterial(NodeCryptoPeerState peer, string material, bool outboundStrong, bool inboundStrong)
    {
        var repeated = peer.LastWordHash.Length > 0 &&
                       string.Equals(peer.LastWordHash, material, StringComparison.Ordinal);
        return peer with
        {
            SecretEpoch = repeated ? peer.SecretEpoch : peer.SecretEpoch + 1,
            OutboundEpoch = !repeated && outboundStrong ? peer.OutboundEpoch + 1 : peer.OutboundEpoch,
            InboundEpoch = !repeated && inboundStrong ? peer.InboundEpoch + 1 : peer.InboundEpoch,
            CurrentSecretExists = true,
            OutboundStrong = peer.OutboundStrong || outboundStrong,
            InboundStrong = peer.InboundStrong || inboundStrong,
            OutboundWordHash = outboundStrong ? material : peer.OutboundWordHash,
            InboundWordHash = inboundStrong ? material : peer.InboundWordHash,
            LastWordHash = material,
            PendingWordHash = string.Empty,
            LocalSecretNonce = string.Empty,
            RemoteSecretNonce = string.Empty
        };
    }

    private static string OfferHashFromWord(string word, string initiatorId, string responderId) =>
        Sha256Hex($"nodes.crypto.v0.1.secret-offer.noo\0{Sha256Hex(WordDomain + "\0" + word)}\0{NormalizePeer(initiatorId)}\0{NormalizePeer(responderId)}");

    private static string StrongMaterialFromOffer(
        string initiatorId,
        string responderId,
        string offerHash,
        string responderNonce)
    {
        return Sha256Hex($"{TranscriptDomain}\0{offerHash.ToLowerInvariant()}\0{NormalizePeer(initiatorId)}\0{NormalizePeer(responderId)}\0{responderNonce.ToLowerInvariant()}");
    }

    public static string SetRecoverySecret(string peerId, string word)
    {
        peerId = NormalizePeer(peerId);
        if (!IsValidNodeId(peerId) || word.Length == 0) return "invalid recovery secret";

        lock (FileLock)
        {
            var state = Load();
            var recoveryHash = Sha256Hex(WordDomain + "\0" + word);
            var current = state.GetPeer(peerId);
            if (current.SecretEpoch == 1 &&
                current.OutboundEpoch == 1 &&
                current.InboundEpoch == 1 &&
                current.OutboundStrong &&
                current.InboundStrong &&
                current.OutboundWordHash == recoveryHash &&
                current.InboundWordHash == recoveryHash)
                return Status(peerId);
            var peer = state.GetPeer(peerId) with
            {
                SecretEpoch = 1,
                OutboundEpoch = 1,
                InboundEpoch = 1,
                CurrentSecretExists = true,
                OutboundStrong = true,
                InboundStrong = true,
                LastWordHash = recoveryHash,
                OutboundWordHash = recoveryHash,
                InboundWordHash = recoveryHash,
                PendingWordHash = string.Empty,
                LocalSecretNonce = string.Empty,
                RemoteSecretNonce = string.Empty,
                InboundOfferHash = string.Empty,
                InboundOfferNonce = string.Empty,
                BlockedUntil = 0
            };
            Save(state.Upsert(peer));
        }

        NodeState.AppendEvent($"CRYPTO_RECOVERY_SECRET peer={peerId}");
        return Status(peerId);
    }

    public static bool EffectiveTopsecure(string peerId)
    {
        _ = peerId;
        lock (FileLock)
        {
            return Load().GlobalTopsecure;
        }
    }

    public static string Status(string peerId)
    {
        peerId = NormalizePeer(peerId);
        lock (FileLock)
        {
            var state = Load();
            var peer = state.GetPeer(peerId);
            var effective = state.GlobalTopsecure;
            var pending = peer.PendingWordHash.Length > 0;
            return $"crypto peer={peerId} topsecure={(effective ? "on" : "off")} " +
                   $"override={TopsecureText(peer.TopsecureOverride)} epoch={peer.SecretEpoch} " +
                   $"strong={(peer.CurrentSecretExists ? "yes" : "no")} " +
                   $"outbound_level={(peer.OutboundStrong ? "strong" : "weak")} " +
                   $"inbound_level={(peer.InboundStrong ? "strong" : "weak")} pending={(pending ? "yes" : "no")} " +
                   $"blocked_until={peer.BlockedUntil}";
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

    public static IReadOnlyList<NodeCryptoPeerState> GetPeerStates()
    {
        lock (FileLock)
        {
            return Load().Peers;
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
            ulong outboundEpoch = 0;
            ulong inboundEpoch = 0;
            ulong blockedUntil = 0;
            var wordHash = string.Empty;
            var outboundWordHash = string.Empty;
            var inboundWordHash = string.Empty;
            var pendingWordHash = string.Empty;
            var localNonce = string.Empty;
            var remoteNonce = string.Empty;
            var inboundOfferHash = string.Empty;
            var inboundOfferNonce = string.Empty;
            var strong = false;
            var outboundStrong = false;
            var inboundStrong = false;
            foreach (var part in parts.Skip(2))
            {
                var split = part.IndexOf('=');
                if (split <= 0) continue;
                var key = part[..split];
                var value = part[(split + 1)..];
                if (key == "topsecure") topsecure = ParseTopsecure(value);
                else if (key == "epoch") _ = ulong.TryParse(value, out epoch);
                else if (key == "outbound_epoch") _ = ulong.TryParse(value, out outboundEpoch);
                else if (key == "inbound_epoch") _ = ulong.TryParse(value, out inboundEpoch);
                else if (key == "blocked_until") _ = ulong.TryParse(value, out blockedUntil);
                else if (key == "word_hash") wordHash = value;
                else if (key == "outbound_word_hash") outboundWordHash = value;
                else if (key == "inbound_word_hash") inboundWordHash = value;
                else if (key == "pending_word_hash") pendingWordHash = value;
                else if (key == "local_nonce") localNonce = value.ToLowerInvariant();
                else if (key == "remote_nonce") remoteNonce = value.ToLowerInvariant();
                else if (key == "inbound_offer_hash") inboundOfferHash = value.ToLowerInvariant();
                else if (key == "inbound_offer_nonce") inboundOfferNonce = value.ToLowerInvariant();
                else if (key == "strong") strong = ParseTopsecure(value) ?? false;
                else if (key == "outbound_level") outboundStrong = value.Equals("strong", StringComparison.OrdinalIgnoreCase);
                else if (key == "inbound_level") inboundStrong = value.Equals("strong", StringComparison.OrdinalIgnoreCase);
            }

            if (outboundStrong && outboundWordHash.Length == 0) outboundStrong = false;
            if (inboundStrong && inboundWordHash.Length == 0) inboundStrong = false;
            if (outboundStrong && outboundEpoch == 0) outboundEpoch = epoch;
            if (inboundStrong && inboundEpoch == 0) inboundEpoch = epoch;
            strong = outboundStrong || inboundStrong;

            peers.Add(new NodeCryptoPeerState(peerId, topsecure, epoch, outboundEpoch, inboundEpoch, blockedUntil, wordHash,
                outboundWordHash, inboundWordHash, pendingWordHash, localNonce, remoteNonce,
                inboundOfferHash, inboundOfferNonce, strong, outboundStrong, inboundStrong));
        }

        return new CryptoFileState(global, peers);
    }

    private static void Save(CryptoFileState state)
    {
        var path = StatePath();
        var lines = new List<string>
        {
            "version=2",
            $"global_topsecure={(state.GlobalTopsecure ? "on" : "off")}"
        };
        lines.AddRange(state.Peers
            .OrderBy(item => item.PeerId, StringComparer.Ordinal)
            .Select(peer => $"peer {peer.PeerId} topsecure={TopsecureText(peer.TopsecureOverride)} " +
                            $"epoch={peer.SecretEpoch} outbound_epoch={peer.OutboundEpoch} inbound_epoch={peer.InboundEpoch} " +
                            $"blocked_until={peer.BlockedUntil} " +
                            $"strong={(peer.CurrentSecretExists ? "on" : "off")} " +
                            $"outbound_level={(peer.OutboundStrong ? "strong" : "weak")} " +
                            $"inbound_level={(peer.InboundStrong ? "strong" : "weak")} word_hash={peer.LastWordHash} " +
                            $"outbound_word_hash={peer.OutboundWordHash} inbound_word_hash={peer.InboundWordHash} " +
                            $"pending_word_hash={peer.PendingWordHash} local_nonce={peer.LocalSecretNonce} " +
                            $"remote_nonce={peer.RemoteSecretNonce} inbound_offer_hash={peer.InboundOfferHash} " +
                            $"inbound_offer_nonce={peer.InboundOfferNonce}"));
        File.WriteAllLines(path, lines);
    }

    private static string StatePath()
    {
        var root = FileSystem.AppDataDirectory;
        Directory.CreateDirectory(root);
        return Path.Combine(root, "crypto_state.dat");
    }

    private static bool IsValidNodeId(string value) => value.Length == 32 && value.All(Uri.IsHexDigit);
    private static bool IsValidHash(string value) => value.Length == 64 && value.All(Uri.IsHexDigit);
    private static bool IsValidNonce(string value) =>
        value.Length is >= 32 and <= 128 &&
        value.Length % 2 == 0 &&
        value.All(Uri.IsHexDigit);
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

    private static string RandomHex(int bytes) => Convert.ToHexString(RandomNumberGenerator.GetBytes(bytes)).ToLowerInvariant();

    private sealed record CryptoFileState(bool GlobalTopsecure, IReadOnlyList<NodeCryptoPeerState> Peers)
    {
        public NodeCryptoPeerState GetPeer(string peerId) =>
            Peers.FirstOrDefault(item => item.PeerId.Equals(peerId, StringComparison.OrdinalIgnoreCase)) ??
            new NodeCryptoPeerState(peerId, null, 0, 0, 0, 0, string.Empty, string.Empty, string.Empty,
                string.Empty, string.Empty, string.Empty, string.Empty, string.Empty, false, false, false);

        public CryptoFileState Upsert(NodeCryptoPeerState peer)
        {
            var next = Peers.Where(item => !item.PeerId.Equals(peer.PeerId, StringComparison.OrdinalIgnoreCase)).ToList();
            next.Add(peer);
            return this with { Peers = next };
        }
    }
}
