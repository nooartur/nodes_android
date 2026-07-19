#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

struct CryptoPeerState {
    std::string peer_id;
    std::optional<bool> topsecure_override;
    std::uint64_t secret_epoch = 0;
    std::uint64_t outbound_epoch = 0;
    std::uint64_t inbound_epoch = 0;
    std::uint64_t blocked_until = 0;
    std::string last_word_hash;
    std::string outbound_word_hash;
    std::string inbound_word_hash;
    std::string pending_word_hash;
    std::string local_secret_nonce;
    std::string remote_secret_nonce;
    std::string inbound_offer_hash;
    std::string inbound_offer_nonce;
    bool current_secret_exists = false;
    bool outbound_strong = false;
    bool inbound_strong = false;
};

class CryptoState {
public:
    static CryptoState& instance();

    bool global_topsecure() const;
    bool set_global_topsecure(bool enabled);

    std::optional<bool> topsecure_override(const std::string& peer_id) const;
    bool set_topsecure_override(const std::string& peer_id, std::optional<bool> value);
    bool effective_topsecure(const std::string& peer_id) const;

    bool set_secret_word(const std::string& peer_id, const std::string& word, std::uint64_t block_seconds, const std::string& local_node_id = "");
    bool block_secret_changes(const std::string& peer_id, std::uint64_t block_seconds);
    bool block_secret_changes_until(const std::string& peer_id, std::uint64_t blocked_until);
    bool accept_secret_offer(const std::string& peer_id, const std::string& offer_hash, const std::string& local_node_id, std::string& nonce_out, bool& applied_out);
    bool complete_secret_accept(const std::string& peer_id, const std::string& nonce, const std::string& local_node_id, bool& applied_out);
    bool set_recovery_secret_word(const std::string& peer_id, const std::string& word);
    CryptoPeerState peer_state(const std::string& peer_id) const;
    std::string status_line(const std::string& peer_id) const;
    std::vector<CryptoPeerState> peers() const;

private:
    CryptoState();
    void load();
    bool save() const;

    bool global_topsecure_ = false;
    std::vector<CryptoPeerState> peers_;
};

std::uint64_t crypto_now_seconds();
std::string crypto_sha256_hex(const std::string& text);
bool crypto_valid_node_id(const std::string& node_id);
