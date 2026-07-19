#pragma once

#include <cstdint>
#include <string>

enum class LocalCredentialState { Disabled, Locked, Unlocked, Damaged };

struct LocalCredentialResult {
    bool success = false;
    std::string message;
    std::uint64_t retry_seconds = 0;
};

class LocalCredential {
public:
    static LocalCredential& instance();

    LocalCredentialState initialize();
    LocalCredentialState state() const;
    bool is_unlocked() const;
    LocalCredentialResult unlock(const std::string& credential);
    LocalCredentialResult change(const std::string& current_credential, const std::string& new_credential);
    std::uint64_t retry_seconds() const;
    static std::uint64_t delay_seconds(std::uint32_t failed_attempts);

private:
    LocalCredentialState state_ = LocalCredentialState::Damaged;
    std::string node_id_;
};
