#include "crypto_envelope.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>

#pragma comment(lib, "bcrypt.lib")
#else
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>
#endif

#include "base64.h"
#include "crypto_state.h"
#include "serializer.h"

namespace {
    constexpr char envelope_category[] = "CRYPTO";
    constexpr char envelope_type[] = "ENVELOPE";
    constexpr char initial_salt[] = "nodes.crypto.v0.1.initial.noo";
    constexpr char strong_info[] = "nodes.crypto.v0.1.strong";
    constexpr char session_info[] = "nodes.crypto.v0.1.session";
    constexpr char transport_context[] = "transport";
    constexpr std::size_t key_size = 32;
    constexpr std::size_t nonce_size = 12;
    constexpr std::size_t tag_size = 16;

    std::vector<unsigned char> bytes(const std::string& value)
    {
        return { value.begin(), value.end() };
    }

    std::string join0(std::initializer_list<std::string> parts)
    {
        std::string out;
        for (const auto& part : parts) {
            if (!out.empty()) out.push_back('\0');
            out += part;
        }
        return out;
    }

    std::vector<unsigned char> random_bytes(std::size_t size)
    {
        std::vector<unsigned char> out(size);
#ifdef _WIN32
        if (BCryptGenRandom(nullptr, out.data(), static_cast<ULONG>(out.size()),
            BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) {
            throw std::runtime_error("random failed");
        }
#else
        if (RAND_bytes(out.data(), static_cast<int>(out.size())) != 1) {
            throw std::runtime_error("random failed");
        }
#endif
        return out;
    }

    void secure_zero(void* data, std::size_t size)
    {
        if (!data || size == 0) return;
#ifdef _WIN32
        SecureZeroMemory(data, size);
#else
        OPENSSL_cleanse(data, size);
#endif
    }

    std::vector<unsigned char> hmac_sha256(
        const std::vector<unsigned char>& key,
        const std::vector<unsigned char>& data)
    {
#ifdef _WIN32
        BCRYPT_ALG_HANDLE algorithm = nullptr;
        if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr,
            BCRYPT_ALG_HANDLE_HMAC_FLAG) < 0) {
            throw std::runtime_error("cannot open HMAC-SHA256 provider");
        }

        DWORD object_size = 0;
        DWORD result_size = 0;
        if (BCryptGetProperty(algorithm, BCRYPT_OBJECT_LENGTH,
            reinterpret_cast<PUCHAR>(&object_size), sizeof(object_size), &result_size, 0) < 0) {
            BCryptCloseAlgorithmProvider(algorithm, 0);
            throw std::runtime_error("cannot read HMAC object size");
        }

        std::vector<unsigned char> object(object_size);
        BCRYPT_HASH_HANDLE hash = nullptr;
        if (BCryptCreateHash(algorithm, &hash, object.data(), static_cast<ULONG>(object.size()),
            const_cast<PUCHAR>(key.data()), static_cast<ULONG>(key.size()), 0) < 0) {
            BCryptCloseAlgorithmProvider(algorithm, 0);
            throw std::runtime_error("cannot create HMAC");
        }

        std::vector<unsigned char> out(32);
        auto status = BCryptHashData(hash, const_cast<PUCHAR>(data.data()), static_cast<ULONG>(data.size()), 0);
        if (status >= 0) {
            status = BCryptFinishHash(hash, out.data(), static_cast<ULONG>(out.size()), 0);
        }

        BCryptDestroyHash(hash);
        secure_zero(object.data(), object.size());
        BCryptCloseAlgorithmProvider(algorithm, 0);
        if (status < 0) throw std::runtime_error("HMAC-SHA256 failed");
        return out;
#else
        unsigned int length = 0;
        std::vector<unsigned char> out(EVP_MAX_MD_SIZE);
        if (!HMAC(EVP_sha256(),
            key.data(), static_cast<int>(key.size()),
            data.data(), data.size(),
            out.data(), &length)) {
            throw std::runtime_error("HMAC-SHA256 failed");
        }
        out.resize(length);
        return out;
#endif
    }

    std::vector<unsigned char> hkdf(
        const std::vector<unsigned char>& salt,
        const std::vector<unsigned char>& ikm,
        const std::vector<unsigned char>& info,
        std::size_t length)
    {
        std::vector<unsigned char> prk = hmac_sha256(salt, ikm);
        std::vector<unsigned char> okm;
        std::vector<unsigned char> previous;
        unsigned char counter = 1;

        while (okm.size() < length) {
            std::vector<unsigned char> input;
            input.reserve(previous.size() + info.size() + 1);
            input.insert(input.end(), previous.begin(), previous.end());
            input.insert(input.end(), info.begin(), info.end());
            input.push_back(counter++);
            previous = hmac_sha256(prk, input);
            const auto take = std::min(previous.size(), length - okm.size());
            okm.insert(okm.end(), previous.begin(), previous.begin() + static_cast<std::ptrdiff_t>(take));
        }

        secure_zero(prk.data(), prk.size());
        okm.resize(length);
        return okm;
    }

    std::vector<unsigned char> derive_session_key(
        const std::string& from,
        const std::string& to,
        const std::vector<unsigned char>& nonce,
        const CryptoPeerState& peer)
    {
        const auto initial = hkdf(
            bytes(initial_salt),
            bytes(join0({ from, to })),
            bytes("direction:" + from + "->" + to),
            key_size);

        std::vector<unsigned char> direction_secret = initial;
        if (peer.current_secret_exists && !peer.last_word_hash.empty()) {
            direction_secret = hkdf(
                initial,
                bytes(peer.last_word_hash),
                bytes(join0({ strong_info, from, to, std::to_string(peer.secret_epoch) })),
                key_size);
        }

        return hkdf(
            direction_secret,
            nonce,
            bytes(join0({ session_info, from, to, transport_context })),
            key_size);
    }

    std::vector<unsigned char> associated_data(const Packet& packet)
    {
        return bytes(packet.from + "|" + packet.to + "|" + packet.id + "|" +
            std::to_string(packet.timestamp) + "|" + std::to_string(packet.ttl) + "|" +
            std::to_string(packet.hops) + "|nodes.crypto.v0.1");
    }

#ifdef _WIN32
    std::vector<unsigned char> aes_key_object(BCRYPT_ALG_HANDLE algorithm)
    {
        DWORD object_size = 0;
        DWORD result_size = 0;
        if (BCryptGetProperty(algorithm, BCRYPT_OBJECT_LENGTH,
            reinterpret_cast<PUCHAR>(&object_size), sizeof(object_size), &result_size, 0) < 0) {
            throw std::runtime_error("cannot read AES object size");
        }
        return std::vector<unsigned char>(object_size);
    }
#endif

    std::vector<unsigned char> aes_gcm_encrypt(
        const std::vector<unsigned char>& key,
        const std::vector<unsigned char>& nonce,
        const std::vector<unsigned char>& plaintext,
        const std::vector<unsigned char>& aad,
        std::vector<unsigned char>& tag)
    {
#ifdef _WIN32
        BCRYPT_ALG_HANDLE algorithm = nullptr;
        if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_AES_ALGORITHM, nullptr, 0) < 0) {
            throw std::runtime_error("cannot open AES provider");
        }
        const wchar_t chaining[] = BCRYPT_CHAIN_MODE_GCM;
        if (BCryptSetProperty(algorithm, BCRYPT_CHAINING_MODE,
            reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(chaining)),
            static_cast<ULONG>(sizeof(chaining)), 0) < 0) {
            BCryptCloseAlgorithmProvider(algorithm, 0);
            throw std::runtime_error("cannot set AES-GCM");
        }

        auto key_object = aes_key_object(algorithm);
        BCRYPT_KEY_HANDLE handle = nullptr;
        if (BCryptGenerateSymmetricKey(algorithm, &handle, key_object.data(), static_cast<ULONG>(key_object.size()),
            const_cast<PUCHAR>(key.data()), static_cast<ULONG>(key.size()), 0) < 0) {
            BCryptCloseAlgorithmProvider(algorithm, 0);
            throw std::runtime_error("cannot create AES key");
        }
        std::vector<unsigned char> ciphertext(plaintext.size());
        tag.assign(tag_size, 0);

        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO auth;
        BCRYPT_INIT_AUTH_MODE_INFO(auth);
        auth.pbNonce = const_cast<PUCHAR>(nonce.data());
        auth.cbNonce = static_cast<ULONG>(nonce.size());
        auth.pbAuthData = const_cast<PUCHAR>(aad.data());
        auth.cbAuthData = static_cast<ULONG>(aad.size());
        auth.pbTag = tag.data();
        auth.cbTag = static_cast<ULONG>(tag.size());

        ULONG done = 0;
        const auto status = BCryptEncrypt(
            handle,
            const_cast<PUCHAR>(plaintext.data()),
            static_cast<ULONG>(plaintext.size()),
            &auth,
            nullptr,
            0,
            ciphertext.data(),
            static_cast<ULONG>(ciphertext.size()),
            &done,
            0);

        BCryptDestroyKey(handle);
        secure_zero(key_object.data(), key_object.size());
        BCryptCloseAlgorithmProvider(algorithm, 0);
        if (status < 0) throw std::runtime_error("AES-GCM encrypt failed");
        ciphertext.resize(done);
        return ciphertext;
#else
        using CtxPtr = std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)>;
        CtxPtr ctx(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
        if (!ctx) throw std::runtime_error("cannot create AES context");

        std::vector<unsigned char> ciphertext(plaintext.size() + EVP_MAX_BLOCK_LENGTH);
        tag.assign(tag_size, 0);
        int out_len = 0;
        int total = 0;
        if (EVP_EncryptInit_ex(ctx.get(), EVP_aes_256_gcm(), nullptr, nullptr, nullptr) != 1 ||
            EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_SET_IVLEN, static_cast<int>(nonce.size()), nullptr) != 1 ||
            EVP_EncryptInit_ex(ctx.get(), nullptr, nullptr, key.data(), nonce.data()) != 1) {
            throw std::runtime_error("AES-GCM encrypt init failed");
        }
        if (!aad.empty() &&
            EVP_EncryptUpdate(ctx.get(), nullptr, &out_len, aad.data(), static_cast<int>(aad.size())) != 1) {
            throw std::runtime_error("AES-GCM aad failed");
        }
        if (!plaintext.empty() &&
            EVP_EncryptUpdate(ctx.get(), ciphertext.data(), &out_len, plaintext.data(), static_cast<int>(plaintext.size())) != 1) {
            throw std::runtime_error("AES-GCM encrypt failed");
        }
        total = out_len;
        if (EVP_EncryptFinal_ex(ctx.get(), ciphertext.data() + total, &out_len) != 1) {
            throw std::runtime_error("AES-GCM finish failed");
        }
        total += out_len;
        if (EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_GET_TAG, static_cast<int>(tag.size()), tag.data()) != 1) {
            throw std::runtime_error("AES-GCM tag failed");
        }
        ciphertext.resize(static_cast<std::size_t>(total));
        return ciphertext;
#endif
    }

    std::vector<unsigned char> aes_gcm_decrypt(
        const std::vector<unsigned char>& key,
        const std::vector<unsigned char>& nonce,
        const std::vector<unsigned char>& ciphertext,
        const std::vector<unsigned char>& aad,
        const std::vector<unsigned char>& tag)
    {
#ifdef _WIN32
        BCRYPT_ALG_HANDLE algorithm = nullptr;
        if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_AES_ALGORITHM, nullptr, 0) < 0) {
            throw std::runtime_error("cannot open AES provider");
        }
        const wchar_t chaining[] = BCRYPT_CHAIN_MODE_GCM;
        BCryptSetProperty(algorithm, BCRYPT_CHAINING_MODE,
            reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(chaining)),
            static_cast<ULONG>(sizeof(chaining)), 0);

        auto key_object = aes_key_object(algorithm);
        BCRYPT_KEY_HANDLE handle = nullptr;
        if (BCryptGenerateSymmetricKey(algorithm, &handle, key_object.data(), static_cast<ULONG>(key_object.size()),
            const_cast<PUCHAR>(key.data()), static_cast<ULONG>(key.size()), 0) < 0) {
            BCryptCloseAlgorithmProvider(algorithm, 0);
            throw std::runtime_error("cannot create AES key");
        }
        std::vector<unsigned char> plaintext(ciphertext.size());

        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO auth;
        BCRYPT_INIT_AUTH_MODE_INFO(auth);
        auth.pbNonce = const_cast<PUCHAR>(nonce.data());
        auth.cbNonce = static_cast<ULONG>(nonce.size());
        auth.pbAuthData = const_cast<PUCHAR>(aad.data());
        auth.cbAuthData = static_cast<ULONG>(aad.size());
        auth.pbTag = const_cast<PUCHAR>(tag.data());
        auth.cbTag = static_cast<ULONG>(tag.size());

        ULONG done = 0;
        const auto status = BCryptDecrypt(
            handle,
            const_cast<PUCHAR>(ciphertext.data()),
            static_cast<ULONG>(ciphertext.size()),
            &auth,
            nullptr,
            0,
            plaintext.data(),
            static_cast<ULONG>(plaintext.size()),
            &done,
            0);

        BCryptDestroyKey(handle);
        secure_zero(key_object.data(), key_object.size());
        BCryptCloseAlgorithmProvider(algorithm, 0);
        if (status < 0) throw std::runtime_error("AES-GCM decrypt failed");
        plaintext.resize(done);
        return plaintext;
#else
        using CtxPtr = std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)>;
        CtxPtr ctx(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
        if (!ctx) throw std::runtime_error("cannot create AES context");

        std::vector<unsigned char> plaintext(ciphertext.size() + EVP_MAX_BLOCK_LENGTH);
        int out_len = 0;
        int total = 0;
        if (EVP_DecryptInit_ex(ctx.get(), EVP_aes_256_gcm(), nullptr, nullptr, nullptr) != 1 ||
            EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_SET_IVLEN, static_cast<int>(nonce.size()), nullptr) != 1 ||
            EVP_DecryptInit_ex(ctx.get(), nullptr, nullptr, key.data(), nonce.data()) != 1) {
            throw std::runtime_error("AES-GCM decrypt init failed");
        }
        if (!aad.empty() &&
            EVP_DecryptUpdate(ctx.get(), nullptr, &out_len, aad.data(), static_cast<int>(aad.size())) != 1) {
            throw std::runtime_error("AES-GCM aad failed");
        }
        if (!ciphertext.empty() &&
            EVP_DecryptUpdate(ctx.get(), plaintext.data(), &out_len, ciphertext.data(), static_cast<int>(ciphertext.size())) != 1) {
            throw std::runtime_error("AES-GCM decrypt failed");
        }
        total = out_len;
        if (EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_SET_TAG, static_cast<int>(tag.size()), const_cast<unsigned char*>(tag.data())) != 1 ||
            EVP_DecryptFinal_ex(ctx.get(), plaintext.data() + total, &out_len) != 1) {
            throw std::runtime_error("AES-GCM decrypt failed");
        }
        total += out_len;
        plaintext.resize(static_cast<std::size_t>(total));
        return plaintext;
#endif
    }

    bool try_decrypt_packet(
        const Packet& packet,
        const std::vector<unsigned char>& nonce,
        const std::vector<unsigned char>& cipher,
        const std::vector<unsigned char>& tag,
        const CryptoPeerState& peer,
        std::vector<unsigned char>& plain)
    {
        try {
            const auto key = derive_session_key(packet.from, packet.to, nonce, peer);
            plain = aes_gcm_decrypt(key, nonce, cipher, associated_data(packet), tag);
            return true;
        }
        catch (...) {
            plain.clear();
            return false;
        }
    }

    Packet outer_packet(const Packet& inner)
    {
        Packet outer;
        outer.version = 3;
        outer.id = inner.id;
        outer.from = inner.from;
        outer.to = inner.to;
        outer.category = envelope_category;
        outer.type = envelope_type;
        outer.timestamp = inner.timestamp;
        outer.ttl = inner.ttl;
        outer.hops = inner.hops;
        outer.listen_port = inner.listen_port;
        outer.reply_to = inner.reply_to;
        return outer;
    }

    std::string envelope_payload(
        const std::string& level,
        std::uint64_t epoch,
        const std::vector<unsigned char>& nonce,
        const std::vector<unsigned char>& ciphertext,
        const std::vector<unsigned char>& tag)
    {
        std::ostringstream out;
        out << "crypto:v0.1\n"
            << "alg:AES-256-GCM-HKDF-SHA256\n"
            << "level:" << level << "\n"
            << "epoch:" << epoch << "\n"
            << "nonce:" << base64_encode(nonce.data(), nonce.size()) << "\n"
            << "ciphertext:" << base64_encode(ciphertext.data(), ciphertext.size()) << "\n"
            << "tag:" << base64_encode(tag.data(), tag.size()) << "\n";
        return out.str();
    }

    std::string field(const std::string& payload, const std::string& name)
    {
        std::istringstream input(payload);
        std::string line;
        const std::string prefix = name + ":";
        while (std::getline(input, line)) {
            if (line.rfind(prefix, 0) == 0) return line.substr(prefix.size());
        }
        return {};
    }

    bool is_envelope(const Packet& packet)
    {
        return packet.category == envelope_category && packet.type == envelope_type;
    }

    CryptoPeerState weak_state(CryptoPeerState peer)
    {
        peer.current_secret_exists = false;
        peer.outbound_strong = false;
        peer.inbound_strong = false;
        peer.last_word_hash.clear();
        peer.secret_epoch = 0;
        return peer;
    }

    CryptoPeerState outbound_state(CryptoPeerState peer)
    {
        if (!peer.outbound_strong || peer.outbound_word_hash.empty()) {
            return weak_state(peer);
        }
        peer.current_secret_exists = true;
        peer.last_word_hash = peer.outbound_word_hash;
        peer.secret_epoch = peer.outbound_epoch;
        return peer;
    }

    CryptoPeerState inbound_state(CryptoPeerState peer)
    {
        if (!peer.inbound_strong || peer.inbound_word_hash.empty()) {
            return weak_state(peer);
        }
        peer.current_secret_exists = true;
        peer.last_word_hash = peer.inbound_word_hash;
        peer.secret_epoch = peer.inbound_epoch;
        return peer;
    }
}

static Packet crypto_wrap_packet_impl(const Packet& packet, bool force_weak)
{
    if (is_envelope(packet) ||
        !crypto_valid_node_id(packet.from) ||
        !crypto_valid_node_id(packet.to) ||
        packet.from == packet.to) {
        return packet;
    }

    try {
        auto peer = CryptoState::instance().peer_state(packet.to);
        peer = outbound_state(peer);
        if (force_weak) {
            peer = weak_state(peer);
        }
        const auto nonce = random_bytes(nonce_size);
        auto outer = outer_packet(packet);
        const auto key = derive_session_key(packet.from, packet.to, nonce, peer);
        const auto plain_text = serialize(packet);
        const auto aad = associated_data(outer);
        std::vector<unsigned char> tag;
        const auto cipher = aes_gcm_encrypt(key, nonce, bytes(plain_text), aad, tag);
        outer.payload = envelope_payload(
            peer.current_secret_exists ? "strong" : "weak",
            peer.secret_epoch,
            nonce,
            cipher,
            tag);
        outer.payload_size = outer.payload.size();
        return outer;
    }
    catch (...) {
        return packet;
    }
}

Packet crypto_wrap_packet(const Packet& packet)
{
    return crypto_wrap_packet_impl(packet, false);
}

Packet crypto_wrap_packet_force_weak(const Packet& packet)
{
    return crypto_wrap_packet_impl(packet, true);
}

CryptoUnwrapResult crypto_unwrap_packet_ex(const Packet& packet)
{
    if (!is_envelope(packet) ||
        !crypto_valid_node_id(packet.from) ||
        !crypto_valid_node_id(packet.to)) {
        return { packet, false };
    }

    try {
        const auto nonce_text = base64_decode(field(packet.payload, "nonce"));
        const auto cipher_text = base64_decode(field(packet.payload, "ciphertext"));
        const auto tag_text = base64_decode(field(packet.payload, "tag"));
        const std::vector<unsigned char> nonce(nonce_text.begin(), nonce_text.end());
        const std::vector<unsigned char> cipher(cipher_text.begin(), cipher_text.end());
        const std::vector<unsigned char> tag(tag_text.begin(), tag_text.end());
        const auto stored_peer = CryptoState::instance().peer_state(packet.from);
        const auto peer = inbound_state(stored_peer);
        std::vector<unsigned char> plain;
        if (!try_decrypt_packet(packet, nonce, cipher, tag, peer, plain)) {
            if (!stored_peer.current_secret_exists && !peer.current_secret_exists) {
                return { packet, field(packet.payload, "level") == "strong" };
            }

            CryptoPeerState weak_peer = weak_state(stored_peer);

            if (!try_decrypt_packet(packet, nonce, cipher, tag, weak_peer, plain)) {
                // A strong envelope that cannot be opened with either the
                // current inbound material or the weak key means the peers
                // have diverged. Let Transport send the dual weak/strong
                // recovery request instead of silently dropping the packet.
                return { packet, field(packet.payload, "level") == "strong" };
            }

        }
        const std::string text(plain.begin(), plain.end());
        Packet inner = deserialize(text);
        if (inner.id.empty()) inner.id = packet.id;
        if (inner.timestamp == 0) inner.timestamp = packet.timestamp;
        if (inner.listen_port == 0) inner.listen_port = packet.listen_port;
        return { inner, false };
    }
    catch (...) {
        return { packet, false };
    }
}

Packet crypto_unwrap_packet(const Packet& packet)
{
    return crypto_unwrap_packet_ex(packet).packet;
}
