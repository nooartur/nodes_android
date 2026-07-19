#include "crypto_state.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <stdexcept>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>

#pragma comment(lib, "bcrypt.lib")
#else
#include <openssl/crypto.h>
#include <openssl/rand.h>
#include <openssl/sha.h>
#endif

#include "identity.h"

namespace {
    constexpr char state_file[] = "crypto_state.dat";
    std::mutex crypto_mutex;

    void secure_zero(void* data, std::size_t size)
    {
        if (!data || size == 0) return;
#ifdef _WIN32
        SecureZeroMemory(data, size);
#else
        OPENSSL_cleanse(data, size);
#endif
    }

    std::string trim(std::string value)
    {
        while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back()))) value.pop_back();
        auto first = std::find_if_not(value.begin(), value.end(), [](unsigned char c) {
            return std::isspace(c) != 0;
        });
        value.erase(value.begin(), first);
        return value;
    }

    std::string lower(std::string value)
    {
        std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        return value;
    }

    std::uint64_t parse_u64(const std::string& value)
    {
        if (value.empty()) return 0;
        try { return static_cast<std::uint64_t>(std::stoull(value)); }
        catch (...) { return 0; }
    }

    std::string optional_to_text(const std::optional<bool>& value)
    {
        if (!value.has_value()) return "default";
        return *value ? "on" : "off";
    }

    std::optional<bool> optional_from_text(const std::string& value)
    {
        if (value == "on" || value == "1" || value == "true") return true;
        if (value == "off" || value == "0" || value == "false") return false;
        return std::nullopt;
    }

    CryptoPeerState* find_peer(std::vector<CryptoPeerState>& peers, const std::string& peer_id)
    {
        for (auto& peer : peers) {
            if (peer.peer_id == peer_id) return &peer;
        }
        return nullptr;
    }

    const CryptoPeerState* find_peer(const std::vector<CryptoPeerState>& peers, const std::string& peer_id)
    {
        for (const auto& peer : peers) {
            if (peer.peer_id == peer_id) return &peer;
        }
        return nullptr;
    }

    CryptoPeerState& ensure_peer(std::vector<CryptoPeerState>& peers, const std::string& peer_id)
    {
        if (auto* peer = find_peer(peers, peer_id)) return *peer;
        peers.push_back(CryptoPeerState{ peer_id });
        return peers.back();
    }

    std::string random_hex_bytes(std::size_t bytes_count)
    {
        std::vector<unsigned char> bytes(bytes_count);
#ifdef _WIN32
        if (BCryptGenRandom(nullptr, bytes.data(), static_cast<ULONG>(bytes.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) {
            throw std::runtime_error("cannot generate crypto nonce");
        }
#else
        if (RAND_bytes(bytes.data(), static_cast<int>(bytes.size())) != 1) {
            throw std::runtime_error("cannot generate crypto nonce");
        }
#endif

        std::ostringstream out;
        out << std::hex << std::setfill('0');
        for (const auto byte : bytes) out << std::setw(2) << static_cast<unsigned>(byte);
        return out.str();
    }

    bool valid_nonce_hex(const std::string& value)
    {
        return value.size() >= 32 &&
            value.size() <= 128 &&
            value.size() % 2 == 0 &&
            std::all_of(value.begin(), value.end(), [](unsigned char c) {
                return std::isxdigit(c) != 0;
            });
    }

    std::string word_hash_from_word(const std::string& word)
    {
        std::string word_input = "nodes.crypto.v0.1.word.noo";
        word_input.push_back('\0');
        word_input += word;
        return crypto_sha256_hex(word_input);
    }

    std::string offer_hash_from_word(
        const std::string& word,
        const std::string& initiator_id,
        const std::string& responder_id)
    {
        std::string input = "nodes.crypto.v0.1.secret-offer.noo";
        input.push_back('\0');
        input += word_hash_from_word(word);
        input.push_back('\0');
        input += lower(initiator_id);
        input.push_back('\0');
        input += lower(responder_id);
        return crypto_sha256_hex(input);
    }

    std::string strong_material_from_offer(
        const std::string& initiator_id,
        const std::string& responder_id,
        const std::string& offer_hash,
        const std::string& responder_nonce)
    {
        std::string input = "nodes.crypto.v0.1.secret-accept.noo";
        input.push_back('\0');
        input += lower(offer_hash);
        input.push_back('\0');
        input += lower(initiator_id);
        input.push_back('\0');
        input += lower(responder_id);
        input.push_back('\0');
        input += lower(responder_nonce);
        return crypto_sha256_hex(input);
    }

    bool set_material(CryptoPeerState& peer, const std::string& material, bool outbound_strong, bool inbound_strong)
    {
        if (material.empty()) return false;
        const std::string previous = outbound_strong ? peer.outbound_word_hash : peer.inbound_word_hash;
        const bool repeated = !previous.empty() && previous == material;
        if (!repeated) {
            peer.last_word_hash = material;
            peer.secret_epoch += 1;
            if (outbound_strong) peer.outbound_epoch += 1;
            if (inbound_strong) peer.inbound_epoch += 1;
        }
        if (outbound_strong) peer.outbound_word_hash = material;
        if (inbound_strong) peer.inbound_word_hash = material;
        peer.current_secret_exists = true;
        peer.outbound_strong = peer.outbound_strong || outbound_strong;
        peer.inbound_strong = peer.inbound_strong || inbound_strong;
        peer.pending_word_hash.clear();
        peer.local_secret_nonce.clear();
        peer.remote_secret_nonce.clear();
        return true;
    }
}

std::uint64_t crypto_now_seconds()
{
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count());
}

bool crypto_valid_node_id(const std::string& node_id)
{
    return node_id.size() == 32 && std::all_of(node_id.begin(), node_id.end(), [](unsigned char c) {
        return std::isxdigit(c) != 0;
    });
}

std::string crypto_sha256_hex(const std::string& text)
{
#ifdef _WIN32
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) {
        throw std::runtime_error("cannot open SHA-256 provider");
    }

    DWORD object_size = 0;
    DWORD result_size = 0;
    if (BCryptGetProperty(
        algorithm,
        BCRYPT_OBJECT_LENGTH,
        reinterpret_cast<PUCHAR>(&object_size),
        sizeof(object_size),
        &result_size,
        0) < 0) {
        BCryptCloseAlgorithmProvider(algorithm, 0);
        throw std::runtime_error("cannot read SHA-256 object size");
    }

    std::vector<unsigned char> hash_object(object_size);
    std::array<unsigned char, 32> hash{};
    BCRYPT_HASH_HANDLE hash_handle = nullptr;
    if (BCryptCreateHash(
        algorithm,
        &hash_handle,
        hash_object.data(),
        static_cast<ULONG>(hash_object.size()),
        nullptr,
        0,
        0) < 0) {
        BCryptCloseAlgorithmProvider(algorithm, 0);
        throw std::runtime_error("cannot create SHA-256 hash");
    }

    auto status = BCryptHashData(
        hash_handle,
        reinterpret_cast<PUCHAR>(const_cast<char*>(text.data())),
        static_cast<ULONG>(text.size()),
        0);
    if (status >= 0) {
        status = BCryptFinishHash(
            hash_handle,
            hash.data(),
            static_cast<ULONG>(hash.size()),
            0);
    }

    BCryptDestroyHash(hash_handle);
    secure_zero(hash_object.data(), hash_object.size());
    BCryptCloseAlgorithmProvider(algorithm, 0);
    if (status < 0) throw std::runtime_error("SHA-256 failed");
#else
    std::array<unsigned char, SHA256_DIGEST_LENGTH> hash{};
    SHA256(reinterpret_cast<const unsigned char*>(text.data()), text.size(), hash.data());
#endif

    std::ostringstream out;
    out << std::hex << std::setfill('0');
    for (const auto byte : hash) out << std::setw(2) << static_cast<unsigned>(byte);
    return out.str();
}

CryptoState& CryptoState::instance()
{
    static CryptoState state;
    return state;
}

CryptoState::CryptoState()
{
    load();
}

bool CryptoState::global_topsecure() const
{
    std::lock_guard<std::mutex> lock(crypto_mutex);
    return global_topsecure_;
}

bool CryptoState::set_global_topsecure(bool enabled)
{
    std::lock_guard<std::mutex> lock(crypto_mutex);
    global_topsecure_ = enabled;
    return save();
}

std::optional<bool> CryptoState::topsecure_override(const std::string& peer_id) const
{
    std::lock_guard<std::mutex> lock(crypto_mutex);
    if (const auto* peer = find_peer(peers_, lower(peer_id))) return peer->topsecure_override;
    return std::nullopt;
}

bool CryptoState::set_topsecure_override(const std::string& peer_id, std::optional<bool> value)
{
    if (!crypto_valid_node_id(peer_id)) return false;
    std::lock_guard<std::mutex> lock(crypto_mutex);
    auto& peer = ensure_peer(peers_, lower(peer_id));
    peer.topsecure_override = value;
    return save();
}

bool CryptoState::effective_topsecure(const std::string& peer_id) const
{
    (void)peer_id;
    std::lock_guard<std::mutex> lock(crypto_mutex);
    return global_topsecure_;
}

bool CryptoState::set_secret_word(const std::string& peer_id, const std::string& word, std::uint64_t block_seconds, const std::string& local_node_id)
{
    (void)block_seconds;
    if (!crypto_valid_node_id(peer_id) || word.empty()) return false;
    std::lock_guard<std::mutex> lock(crypto_mutex);
    auto& peer = ensure_peer(peers_, lower(peer_id));
    const auto local = lower(local_node_id.empty() ? read_identity_node_id() : local_node_id);
    if (!crypto_valid_node_id(local)) return false;
    peer.pending_word_hash = offer_hash_from_word(word, local, peer.peer_id);
    peer.local_secret_nonce.clear();
    peer.remote_secret_nonce.clear();

    return save();
}

bool CryptoState::block_secret_changes(const std::string& peer_id, std::uint64_t block_seconds)
{
    if (!crypto_valid_node_id(peer_id) || block_seconds == 0) return false;
    return block_secret_changes_until(peer_id, crypto_now_seconds() + block_seconds);
}

bool CryptoState::block_secret_changes_until(const std::string& peer_id, std::uint64_t blocked_until)
{
    if (!crypto_valid_node_id(peer_id) || blocked_until <= crypto_now_seconds()) return false;
    std::lock_guard<std::mutex> lock(crypto_mutex);
    auto& peer = ensure_peer(peers_, lower(peer_id));
    peer.blocked_until = blocked_until;
    return save();
}

bool CryptoState::accept_secret_offer(const std::string& peer_id, const std::string& offer_hash, const std::string& local_node_id, std::string& nonce_out, bool& applied_out)
{
    applied_out = false;
    const auto normalized_peer = lower(peer_id);
    const auto normalized_offer = lower(offer_hash);
    const auto local = lower(local_node_id.empty() ? read_identity_node_id() : local_node_id);
    if (!crypto_valid_node_id(normalized_peer) ||
        !crypto_valid_node_id(local) ||
        normalized_offer.size() != 64 ||
        !std::all_of(normalized_offer.begin(), normalized_offer.end(), [](unsigned char c) { return std::isxdigit(c) != 0; })) {
        return false;
    }
    std::lock_guard<std::mutex> lock(crypto_mutex);
    auto& peer = ensure_peer(peers_, normalized_peer);
    const bool repeated_offer = peer.inbound_offer_hash == normalized_offer &&
        valid_nonce_hex(peer.inbound_offer_nonce);
    nonce_out = repeated_offer ? peer.inbound_offer_nonce : random_hex_bytes(16);
    if (peer.blocked_until > crypto_now_seconds()) {
        return save();
    }

    if (repeated_offer) {
        return true;
    }

    const auto material = strong_material_from_offer(normalized_peer, local, normalized_offer, nonce_out);
    applied_out = set_material(peer, material, false, true);
    // Preserve the accepted transcript. Repeating the same offer must return
    // the same nonce/material and must not advance the inbound epoch.
    peer.inbound_offer_hash = normalized_offer;
    peer.inbound_offer_nonce = nonce_out;
    return save();
}

bool CryptoState::complete_secret_accept(const std::string& peer_id, const std::string& nonce, const std::string& local_node_id, bool& applied_out)
{
    applied_out = false;
    const auto normalized_peer = lower(peer_id);
    const auto normalized_nonce = lower(nonce);
    const auto local = lower(local_node_id.empty() ? read_identity_node_id() : local_node_id);
    if (!crypto_valid_node_id(normalized_peer) ||
        !crypto_valid_node_id(local) ||
        !valid_nonce_hex(normalized_nonce)) {
        return false;
    }
    std::lock_guard<std::mutex> lock(crypto_mutex);
    auto& peer = ensure_peer(peers_, normalized_peer);
    if (peer.pending_word_hash.empty()) return false;
    if (peer.blocked_until > crypto_now_seconds()) {
        peer.pending_word_hash.clear();
        peer.remote_secret_nonce = normalized_nonce;
        return save();
    }
    const auto material = strong_material_from_offer(local, normalized_peer, peer.pending_word_hash, normalized_nonce);
    peer.remote_secret_nonce = normalized_nonce;
    applied_out = set_material(peer, material, true, false);
    return save();
}

bool CryptoState::set_recovery_secret_word(const std::string& peer_id, const std::string& word)
{
    if (!crypto_valid_node_id(peer_id) || word.empty()) return false;
    std::lock_guard<std::mutex> lock(crypto_mutex);
    auto& peer = ensure_peer(peers_, lower(peer_id));
    std::string word_input = "nodes.crypto.v0.1.word.noo";
    word_input.push_back('\0');
    word_input += word;
    peer.last_word_hash = crypto_sha256_hex(word_input);
    peer.outbound_word_hash = peer.last_word_hash;
    peer.inbound_word_hash = peer.last_word_hash;
    peer.secret_epoch = 1;
    peer.outbound_epoch = 1;
    peer.inbound_epoch = 1;
    peer.current_secret_exists = true;
    peer.outbound_strong = true;
    peer.inbound_strong = true;
    peer.pending_word_hash.clear();
    peer.local_secret_nonce.clear();
    peer.remote_secret_nonce.clear();
    peer.inbound_offer_hash.clear();
    peer.inbound_offer_nonce.clear();
    peer.blocked_until = 0;
    return save();
}

CryptoPeerState CryptoState::peer_state(const std::string& peer_id) const
{
    std::lock_guard<std::mutex> lock(crypto_mutex);
    if (const auto* peer = find_peer(peers_, lower(peer_id))) return *peer;
    return CryptoPeerState{ lower(peer_id) };
}

std::vector<CryptoPeerState> CryptoState::peers() const
{
    std::lock_guard<std::mutex> lock(crypto_mutex);
    return peers_;
}

std::string CryptoState::status_line(const std::string& peer_id) const
{
    std::lock_guard<std::mutex> lock(crypto_mutex);
    const auto normalized = lower(peer_id);
    const auto* peer = find_peer(peers_, normalized);
    const bool effective = global_topsecure_;
    const bool pending = peer && !peer->pending_word_hash.empty();

    std::ostringstream out;
    out << "crypto peer=" << normalized
        << " topsecure=" << (effective ? "on" : "off")
        << " override=" << (peer ? optional_to_text(peer->topsecure_override) : "default")
        << " epoch=" << (peer ? peer->secret_epoch : 0)
        << " outbound_epoch=" << (peer ? peer->outbound_epoch : 0)
        << " inbound_epoch=" << (peer ? peer->inbound_epoch : 0)
        << " strong=" << (peer && peer->current_secret_exists ? "yes" : "no")
        << " outbound_level=" << (peer && peer->outbound_strong ? "strong" : "weak")
        << " inbound_level=" << (peer && peer->inbound_strong ? "strong" : "weak")
        << " pending=" << (pending ? "yes" : "no")
        << " blocked_until=" << (peer ? peer->blocked_until : 0);
    return out.str();
}

void CryptoState::load()
{
    std::lock_guard<std::mutex> lock(crypto_mutex);
    peers_.clear();
    global_topsecure_ = false;

    std::ifstream input(state_file, std::ios::binary);
    if (!input) return;

    std::string line;
    while (std::getline(input, line)) {
        line = trim(line);
        if (line.empty()) continue;

        if (line.rfind("global_topsecure=", 0) == 0) {
            global_topsecure_ = optional_from_text(line.substr(17)).value_or(false);
            continue;
        }

        std::stringstream parts(line);
        std::string tag;
        parts >> tag;
        if (tag != "peer") continue;

        CryptoPeerState peer;
        parts >> peer.peer_id;
        peer.peer_id = lower(peer.peer_id);
        if (!crypto_valid_node_id(peer.peer_id)) continue;

        std::string item;
        while (parts >> item) {
            const auto pos = item.find('=');
            if (pos == std::string::npos) continue;
            const auto key = item.substr(0, pos);
            const auto value = item.substr(pos + 1);
            if (key == "topsecure") peer.topsecure_override = optional_from_text(value);
            else if (key == "epoch") peer.secret_epoch = parse_u64(value);
            else if (key == "outbound_epoch") peer.outbound_epoch = parse_u64(value);
            else if (key == "inbound_epoch") peer.inbound_epoch = parse_u64(value);
            else if (key == "blocked_until") peer.blocked_until = parse_u64(value);
            else if (key == "word_hash") peer.last_word_hash = value;
            else if (key == "outbound_word_hash") peer.outbound_word_hash = value;
            else if (key == "inbound_word_hash") peer.inbound_word_hash = value;
            else if (key == "pending_word_hash") peer.pending_word_hash = value;
            else if (key == "local_nonce") peer.local_secret_nonce = lower(value);
            else if (key == "remote_nonce") peer.remote_secret_nonce = lower(value);
            else if (key == "inbound_offer_hash") peer.inbound_offer_hash = lower(value);
            else if (key == "inbound_offer_nonce") peer.inbound_offer_nonce = lower(value);
            else if (key == "strong") peer.current_secret_exists = optional_from_text(value).value_or(false);
            else if (key == "outbound_level") peer.outbound_strong = lower(value) == "strong";
            else if (key == "inbound_level") peer.inbound_strong = lower(value) == "strong";
        }

        if (peer.outbound_strong && peer.outbound_word_hash.empty()) peer.outbound_strong = false;
        if (peer.inbound_strong && peer.inbound_word_hash.empty()) peer.inbound_strong = false;
        if (peer.outbound_strong && peer.outbound_epoch == 0) peer.outbound_epoch = peer.secret_epoch;
        if (peer.inbound_strong && peer.inbound_epoch == 0) peer.inbound_epoch = peer.secret_epoch;
        peer.current_secret_exists = peer.outbound_strong || peer.inbound_strong;

        peers_.push_back(peer);
    }
}

bool CryptoState::save() const
{
    const std::filesystem::path temporary = std::string(state_file) + ".tmp";
    {
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        if (!output) return false;
        output << "version=2\n";
        output << "global_topsecure=" << (global_topsecure_ ? "on" : "off") << "\n";
        for (const auto& peer : peers_) {
            output << "peer " << peer.peer_id
                << " topsecure=" << optional_to_text(peer.topsecure_override)
                << " epoch=" << peer.secret_epoch
                << " outbound_epoch=" << peer.outbound_epoch
                << " inbound_epoch=" << peer.inbound_epoch
                << " blocked_until=" << peer.blocked_until
                << " strong=" << (peer.current_secret_exists ? "on" : "off")
                << " outbound_level=" << (peer.outbound_strong ? "strong" : "weak")
                << " inbound_level=" << (peer.inbound_strong ? "strong" : "weak")
                << " word_hash=" << peer.last_word_hash
                << " outbound_word_hash=" << peer.outbound_word_hash
                << " inbound_word_hash=" << peer.inbound_word_hash
                << " pending_word_hash=" << peer.pending_word_hash
                << " local_nonce=" << peer.local_secret_nonce
                << " remote_nonce=" << peer.remote_secret_nonce
                << " inbound_offer_hash=" << peer.inbound_offer_hash
                << " inbound_offer_nonce=" << peer.inbound_offer_nonce
                << "\n";
        }
    }

    std::error_code ec;
    std::filesystem::remove(state_file, ec);
    std::filesystem::rename(temporary, state_file, ec);
    return !ec;
}
