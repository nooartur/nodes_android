using System.Security.Cryptography;
using System.Text;

namespace nodes_android;

internal static class NodeCryptoEnvelope
{
    private const string EnvelopeCategory = "CRYPTO";
    private const string EnvelopeType = "ENVELOPE";
    private const string InitialSalt = "nodes.crypto.v0.1.initial.noo";
    private const string StrongInfo = "nodes.crypto.v0.1.strong";
    private const string SessionInfo = "nodes.crypto.v0.1.session";
    private const string TransportContext = "transport";
    private const int KeySize = 32;
    private const int NonceSize = 12;
    private const int TagSize = 16;

    public static NodePacket WrapOutbound(NodePacket packet, bool forceWeak = false)
    {
        if (!CanWrap(packet))
        {
            return packet;
        }

        var peerState = OutboundState(NodeCryptoState.GetPeerState(packet.To));
        if (forceWeak || !peerState.OutboundStrong)
        {
            peerState = WeakState(peerState);
        }
        var nonce = RandomNumberGenerator.GetBytes(NonceSize);
        var key = DeriveSessionKey(packet.From, packet.To, nonce, peerState);
        var plaintext = NodePacketSerializer.SerializeBytes(packet);
        var ciphertext = new byte[plaintext.Length];
        var tag = new byte[TagSize];

        var outer = BuildOuter(packet);
        var aad = AssociatedData(outer);
        using (var aes = new AesGcm(key, TagSize))
        {
            aes.Encrypt(nonce, plaintext, ciphertext, tag, aad);
        }

        outer.Payload = BuildEnvelopePayload(
            peerState.CurrentSecretExists ? "strong" : "weak",
            peerState.SecretEpoch,
            nonce,
            ciphertext,
            tag);
        return outer;
    }

    public static NodePacket UnwrapInbound(NodePacket packet) => UnwrapInboundResult(packet).Packet;

    public static NodeCryptoUnwrapResult UnwrapInboundResult(NodePacket packet)
    {
        if (!IsEnvelope(packet))
        {
            return new NodeCryptoUnwrapResult(packet, false);
        }

        try
        {
            var fields = ParseEnvelopePayload(packet.Payload);
            var nonce = Convert.FromBase64String(fields["nonce"]);
            var ciphertext = Convert.FromBase64String(fields["ciphertext"]);
            var tag = Convert.FromBase64String(fields["tag"]);
            var peerState = InboundState(NodeCryptoState.GetPeerState(packet.From));
            var decrypt = DecryptWithFallback(packet, nonce, ciphertext, tag, peerState);
            if (decrypt.Plaintext is null)
            {
                var level = fields.GetValueOrDefault("level", "unknown");
                var epoch = fields.GetValueOrDefault("epoch", "unknown");
                var recover = decrypt.RecoveryRequired || level == "strong";
                NodeState.AppendEvent($"CRYPTO_DECRYPT_FAIL from={packet.From} level={level} epoch={epoch} recovery={(recover ? 1 : 0)}");
                return new NodeCryptoUnwrapResult(packet, recover);
            }

            var inner = NodePacketSerializer.Deserialize(decrypt.Plaintext);
            inner.FromIpFallback(packet);
            return new NodeCryptoUnwrapResult(inner, decrypt.RecoveryRequired);
        }
        catch (Exception ex) when (ex is FormatException or CryptographicException or KeyNotFoundException)
        {
            NodeState.AppendEvent($"CRYPTO_DECRYPT_FAIL from={packet.From} {ex.GetType().Name}");
            return new NodeCryptoUnwrapResult(packet, false);
        }
    }

    private static bool CanWrap(NodePacket packet) =>
        !IsEnvelope(packet) &&
        IsValidNodeId(packet.From) &&
        IsValidNodeId(packet.To) &&
        !string.Equals(packet.From, packet.To, StringComparison.OrdinalIgnoreCase);

    private static bool IsEnvelope(NodePacket packet) =>
        packet.Category == EnvelopeCategory && packet.Type == EnvelopeType;

    private static NodePacket BuildOuter(NodePacket inner) => new()
    {
        Version = 3,
        Id = inner.Id,
        From = inner.From,
        To = inner.To,
        Category = EnvelopeCategory,
        Type = EnvelopeType,
        Timestamp = inner.Timestamp,
        Ttl = inner.Ttl,
        Hops = inner.Hops,
        ListenPort = inner.ListenPort,
        ReplyTo = inner.ReplyTo,
        Payload = string.Empty
    };

    private static byte[] DeriveSessionKey(
        string from,
        string to,
        byte[] nonce,
        NodeCryptoPeerState peerState)
    {
        var initial = Hkdf(
            Encoding.UTF8.GetBytes(InitialSalt),
            JoinUtf8(from, to),
            Encoding.UTF8.GetBytes($"direction:{from}->{to}"),
            KeySize);

        var directionSecret = initial;
        if (peerState.CurrentSecretExists && peerState.LastWordHash.Length > 0)
        {
            directionSecret = Hkdf(
                initial,
                Encoding.UTF8.GetBytes(peerState.LastWordHash),
                JoinUtf8(StrongInfo, from, to, peerState.SecretEpoch.ToString()),
                KeySize);
        }

        return Hkdf(
            directionSecret,
            nonce,
            JoinUtf8(SessionInfo, from, to, TransportContext),
            KeySize);
    }

    private static NodeCryptoDecryptResult DecryptWithFallback(
        NodePacket packet,
        byte[] nonce,
        byte[] ciphertext,
        byte[] tag,
        NodeCryptoPeerState peerState)
    {
        if (TryDecrypt(packet, nonce, ciphertext, tag, peerState, out var plaintext))
        {
            return new NodeCryptoDecryptResult(plaintext, false);
        }

        if (!peerState.CurrentSecretExists)
        {
            return new NodeCryptoDecryptResult(null, false);
        }

        var weakState = WeakState(peerState);

        if (!TryDecrypt(packet, nonce, ciphertext, tag, weakState, out plaintext))
        {
            return new NodeCryptoDecryptResult(null, false);
        }

        NodeState.AppendEvent($"SECURITY_FALLBACK weak_after_strong from={packet.From}");
        if (NodeCryptoState.EffectiveTopsecure(packet.From))
        {
            NodeState.AppendEvent($"TOPSECURE_WEAK_ACCEPTED peer={packet.From} upgrade=scheduled");
            return new NodeCryptoDecryptResult(plaintext, false);
        }

        NodeState.AppendEvent($"TOPSECURE_OFF_ACCEPTED_WEAK peer={packet.From}");
        return new NodeCryptoDecryptResult(plaintext, false);
    }

    private static NodeCryptoPeerState WeakState(NodeCryptoPeerState peerState) => peerState with
    {
        CurrentSecretExists = false,
        OutboundStrong = false,
        InboundStrong = false,
        LastWordHash = string.Empty,
        SecretEpoch = 0
    };

    private static NodeCryptoPeerState OutboundState(NodeCryptoPeerState peerState) =>
        peerState.OutboundStrong && peerState.OutboundWordHash.Length > 0
            ? peerState with { CurrentSecretExists = true, LastWordHash = peerState.OutboundWordHash, SecretEpoch = peerState.OutboundEpoch }
            : WeakState(peerState);

    private static NodeCryptoPeerState InboundState(NodeCryptoPeerState peerState) =>
        peerState.InboundStrong && peerState.InboundWordHash.Length > 0
            ? peerState with { CurrentSecretExists = true, LastWordHash = peerState.InboundWordHash, SecretEpoch = peerState.InboundEpoch }
            : WeakState(peerState);

    private static bool TryDecrypt(
        NodePacket packet,
        byte[] nonce,
        byte[] ciphertext,
        byte[] tag,
        NodeCryptoPeerState peerState,
        out byte[] plaintext)
    {
        plaintext = new byte[ciphertext.Length];
        try
        {
            var key = DeriveSessionKey(packet.From, packet.To, nonce, peerState);
            using var aes = new AesGcm(key, TagSize);
            aes.Decrypt(nonce, ciphertext, tag, plaintext, AssociatedData(packet));
            return true;
        }
        catch (CryptographicException)
        {
            Array.Clear(plaintext);
            plaintext = Array.Empty<byte>();
            return false;
        }
    }

    private static string BuildEnvelopePayload(
        string level,
        ulong epoch,
        byte[] nonce,
        byte[] ciphertext,
        byte[] tag) =>
        "crypto:v0.1\n" +
        "alg:AES-256-GCM-HKDF-SHA256\n" +
        $"level:{level}\n" +
        $"epoch:{epoch}\n" +
        $"nonce:{Convert.ToBase64String(nonce)}\n" +
        $"ciphertext:{Convert.ToBase64String(ciphertext)}\n" +
        $"tag:{Convert.ToBase64String(tag)}\n";

    private static Dictionary<string, string> ParseEnvelopePayload(string payload)
    {
        var result = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (var line in payload.Replace("\r\n", "\n", StringComparison.Ordinal).Split('\n'))
        {
            var split = line.IndexOf(':');
            if (split <= 0) continue;
            result[line[..split]] = line[(split + 1)..];
        }

        return result;
    }

    private static byte[] AssociatedData(NodePacket packet) =>
        Encoding.UTF8.GetBytes(
            $"{packet.From}|{packet.To}|{packet.Id}|{packet.Timestamp}|{packet.Ttl}|{packet.Hops}|nodes.crypto.v0.1");

    private static byte[] Hkdf(byte[] salt, byte[] ikm, byte[] info, int length)
    {
        using var extract = new HMACSHA256(salt);
        var prk = extract.ComputeHash(ikm);
        var okm = new byte[length];
        var previous = Array.Empty<byte>();
        var offset = 0;
        byte counter = 1;

        while (offset < length)
        {
            using var expand = new HMACSHA256(prk);
            var input = new byte[previous.Length + info.Length + 1];
            previous.CopyTo(input, 0);
            info.CopyTo(input, previous.Length);
            input[^1] = counter++;
            previous = expand.ComputeHash(input);
            var take = Math.Min(previous.Length, length - offset);
            previous.AsSpan(0, take).CopyTo(okm.AsSpan(offset, take));
            offset += take;
        }

        CryptographicOperations.ZeroMemory(prk);
        return okm;
    }

    private static byte[] JoinUtf8(params string[] parts)
    {
        var text = string.Join('\0', parts);
        return Encoding.UTF8.GetBytes(text);
    }

    private static bool IsValidNodeId(string value) => value.Length == 32 && value.All(Uri.IsHexDigit);

    private static void FromIpFallback(this NodePacket inner, NodePacket outer)
    {
        if (string.IsNullOrEmpty(inner.Id)) inner.Id = outer.Id;
        if (inner.Timestamp == 0) inner.Timestamp = outer.Timestamp;
        if (inner.ListenPort == 0) inner.ListenPort = outer.ListenPort;
    }
}

internal sealed record NodeCryptoUnwrapResult(NodePacket Packet, bool RecoveryRequired);
internal sealed record NodeCryptoDecryptResult(byte[]? Plaintext, bool RecoveryRequired);
