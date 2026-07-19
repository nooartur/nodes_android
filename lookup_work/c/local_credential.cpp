#include "local_credential.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <vector>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>

#pragma comment(lib, "bcrypt.lib")
#else
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#endif

#include "identity.h"

namespace {
    constexpr char credential_file[] = "local_credential.json";
    constexpr char identity_file[] = "identity.dat";
    constexpr char credential_marker[] = "local_credential=v2";
    constexpr std::uint32_t iterations = 600000;
    constexpr std::size_t salt_size = 16;
    constexpr std::size_t verifier_size = 32;

    void secure_zero(void* data, std::size_t size)
    {
        if (!data || size == 0) return;
#ifdef _WIN32
        SecureZeroMemory(data, size);
#else
        OPENSSL_cleanse(data, size);
#endif
    }

    struct Record {
        std::string node_id;
        std::vector<unsigned char> salt;
        std::vector<unsigned char> verifier;
        std::uint32_t failed_attempts = 0;
        std::uint64_t retry_after = 0;
    };

    std::uint64_t now_seconds() {
        return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());
    }

    std::string read_text(const std::filesystem::path& path) {
        std::ifstream in(path, std::ios::binary);
        if (!in) return {};
        return { std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };
    }

    std::string trim(std::string value) {
        while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back()))) value.pop_back();
        auto first = std::find_if_not(value.begin(), value.end(), [](unsigned char c) { return std::isspace(c); });
        value.erase(value.begin(), first);
        return value;
    }

    std::string read_node_id() {
        std::istringstream input(read_text(identity_file));
        std::string node_id;
        input >> node_id;
        if (node_id.size() != 32 || !std::all_of(node_id.begin(), node_id.end(), [](unsigned char c) {
            return std::isxdigit(c) != 0;
        })) throw std::runtime_error("invalid node identity");
        std::transform(node_id.begin(), node_id.end(), node_id.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        return node_id;
    }

    bool identity_has_marker() {
        std::istringstream input(read_text(identity_file));
        std::string line;
        while (std::getline(input, line)) if (trim(line) == credential_marker) return true;
        return false;
    }

    void add_identity_marker() {
        if (identity_has_marker()) return;
        std::ofstream output(identity_file, std::ios::binary | std::ios::app);
        output << '\n' << credential_marker << '\n';
        if (!output) throw std::runtime_error("cannot mark protected identity");
    }

    const char b64_chars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

    std::string base64_encode(const std::vector<unsigned char>& data) {
        std::string out;
        for (std::size_t i = 0; i < data.size(); i += 3) {
            const unsigned value = (static_cast<unsigned>(data[i]) << 16) |
                (i + 1 < data.size() ? static_cast<unsigned>(data[i + 1]) << 8 : 0) |
                (i + 2 < data.size() ? data[i + 2] : 0);
            out.push_back(b64_chars[(value >> 18) & 63]);
            out.push_back(b64_chars[(value >> 12) & 63]);
            out.push_back(i + 1 < data.size() ? b64_chars[(value >> 6) & 63] : '=');
            out.push_back(i + 2 < data.size() ? b64_chars[value & 63] : '=');
        }
        return out;
    }

    std::vector<unsigned char> base64_decode(const std::string& text) {
        std::array<int, 256> map{};
        map.fill(-1);
        for (int i = 0; i < 64; ++i) map[static_cast<unsigned char>(b64_chars[i])] = i;
        std::vector<unsigned char> out;
        unsigned value = 0;
        int bits = -8;
        for (unsigned char c : text) {
            if (c == '=') break;
            if (map[c] < 0) throw std::runtime_error("invalid base64");
            value = (value << 6) | static_cast<unsigned>(map[c]);
            bits += 6;
            if (bits >= 0) { out.push_back(static_cast<unsigned char>((value >> bits) & 255)); bits -= 8; }
        }
        return out;
    }

    std::string json_string(const std::string& json, const std::string& name) {
        const std::string key = "\"" + name + "\":\"";
        const auto start = json.find(key);
        if (start == std::string::npos) throw std::runtime_error("missing json string");
        const auto value_start = start + key.size();
        const auto end = json.find('"', value_start);
        if (end == std::string::npos) throw std::runtime_error("invalid json string");
        return json.substr(value_start, end - value_start);
    }

    std::uint64_t json_number(const std::string& json, const std::string& name) {
        const std::string key = "\"" + name + "\":";
        const auto start = json.find(key);
        if (start == std::string::npos) throw std::runtime_error("missing json number");
        std::size_t used = 0;
        const auto value = std::stoull(json.substr(start + key.size()), &used);
        if (used == 0) throw std::runtime_error("invalid json number");
        return value;
    }

    Record read_record() {
        const auto json = read_text(credential_file);
        if (json.empty() || json_number(json, "version") != 2 ||
            json_string(json, "algorithm") != "PBKDF2-SHA256" ||
            json_number(json, "iterations") != iterations)
            throw std::runtime_error("invalid local credential record");
        Record record;
        record.node_id = json_string(json, "node_id");
        record.salt = base64_decode(json_string(json, "salt"));
        record.verifier = base64_decode(json_string(json, "verifier"));
        record.failed_attempts = static_cast<std::uint32_t>(json_number(json, "failed_attempts"));
        record.retry_after = json_number(json, "retry_after");
        if (record.node_id.size() != 32 || record.salt.size() != salt_size ||
            record.verifier.size() != verifier_size) throw std::runtime_error("invalid credential fields");
        return record;
    }

    void write_record(const Record& record) {
        std::ostringstream out;
        out << "{\"version\":2,\"algorithm\":\"PBKDF2-SHA256\",\"iterations\":" << iterations
            << ",\"node_id\":\"" << record.node_id << "\",\"salt\":\"" << base64_encode(record.salt)
            << "\",\"verifier\":\"" << base64_encode(record.verifier) << "\",\"failed_attempts\":"
            << record.failed_attempts << ",\"retry_after\":" << record.retry_after << '}';
        const std::filesystem::path temporary = std::string(credential_file) + ".tmp";
        { std::ofstream file(temporary, std::ios::binary | std::ios::trunc); file << out.str();
          if (!file) throw std::runtime_error("cannot write credential record"); }
        std::error_code ec;
        std::filesystem::remove(credential_file, ec);
        std::filesystem::rename(temporary, credential_file);
    }

    std::vector<unsigned char> derive(const std::string& node_id, const std::string& credential,
                                      const std::vector<unsigned char>& salt) {
        std::string input = "2p2-local-credential-v2";
        input.push_back('\0'); input += node_id; input.push_back('\0'); input += credential;
#ifdef _WIN32
        BCRYPT_ALG_HANDLE algorithm = nullptr;
        if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr,
                                        BCRYPT_ALG_HANDLE_HMAC_FLAG) < 0)
            throw std::runtime_error("cannot open SHA-256 provider");
        std::vector<unsigned char> output(verifier_size);
        const auto status = BCryptDeriveKeyPBKDF2(algorithm,
            reinterpret_cast<PUCHAR>(input.data()), static_cast<ULONG>(input.size()),
            const_cast<PUCHAR>(salt.data()), static_cast<ULONG>(salt.size()), iterations,
            output.data(), static_cast<ULONG>(output.size()), 0);
        BCryptCloseAlgorithmProvider(algorithm, 0);
        secure_zero(input.data(), input.size());
        if (status < 0) throw std::runtime_error("PBKDF2 failed");
#else
        std::vector<unsigned char> output(verifier_size);
        const auto status = PKCS5_PBKDF2_HMAC(
            input.data(), static_cast<int>(input.size()),
            salt.data(), static_cast<int>(salt.size()),
            static_cast<int>(iterations),
            EVP_sha256(),
            static_cast<int>(output.size()),
            output.data());
        secure_zero(input.data(), input.size());
        if (status != 1) throw std::runtime_error("PBKDF2 failed");
#endif
        return output;
    }

    bool fixed_equal(const std::vector<unsigned char>& a, const std::vector<unsigned char>& b) {
        if (a.size() != b.size()) return false;
        unsigned char difference = 0;
        for (std::size_t i = 0; i < a.size(); ++i) difference |= a[i] ^ b[i];
        return difference == 0;
    }

    std::vector<unsigned char> random_bytes(std::size_t size) {
        std::vector<unsigned char> bytes(size);
#ifdef _WIN32
        if (BCryptGenRandom(nullptr, bytes.data(), static_cast<ULONG>(bytes.size()),
                            BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0)
            throw std::runtime_error("secure random failed");
#else
        if (RAND_bytes(bytes.data(), static_cast<int>(bytes.size())) != 1)
            throw std::runtime_error("secure random failed");
#endif
        return bytes;
    }
}

LocalCredential& LocalCredential::instance() { static LocalCredential value; return value; }

LocalCredentialState LocalCredential::initialize() {
    const bool identity_exists = std::filesystem::exists(identity_file);
    const bool credential_exists = std::filesystem::exists(credential_file);
    if (!identity_exists && credential_exists) return state_ = LocalCredentialState::Damaged;

    if (identity_exists && !credential_exists)
        return state_ = LocalCredentialState::Damaged;

    if (!identity_exists) {
        load_or_create_identity();
        node_id_ = read_node_id();
        Record record;
        record.node_id = node_id_;
        record.salt = random_bytes(salt_size);
        record.verifier = derive(node_id_, "", record.salt);
        write_record(record);
        add_identity_marker();
    }

    try {
        node_id_ = read_node_id();
        auto record = read_record();
        if (record.node_id != node_id_) return state_ = LocalCredentialState::Damaged;
        add_identity_marker();
        auto empty = derive(node_id_, "", record.salt);
        state_ = fixed_equal(empty, record.verifier) ? LocalCredentialState::Disabled : LocalCredentialState::Locked;
        secure_zero(empty.data(), empty.size());
        return state_;
    } catch (...) { return state_ = LocalCredentialState::Damaged; }
}

LocalCredentialState LocalCredential::state() const { return state_; }
bool LocalCredential::is_unlocked() const { return state_ == LocalCredentialState::Disabled || state_ == LocalCredentialState::Unlocked; }

LocalCredentialResult LocalCredential::unlock(const std::string& credential) {
    if (state_ == LocalCredentialState::Damaged) return { false, "local credential storage is damaged" };
    try {
        auto record = read_record();
        const auto now = now_seconds();
        if (record.retry_after > now) return { false, "try again later", record.retry_after - now };
        auto actual = derive(node_id_, credential, record.salt);
        const bool valid = fixed_equal(actual, record.verifier);
        secure_zero(actual.data(), actual.size());
        if (valid) {
            record.failed_attempts = 0; record.retry_after = 0; write_record(record);
            state_ = credential.empty() ? LocalCredentialState::Disabled : LocalCredentialState::Unlocked;
            return { true, "node unlocked" };
        }
        if (record.failed_attempts < std::numeric_limits<std::uint32_t>::max()) ++record.failed_attempts;
        const auto delay = delay_seconds(record.failed_attempts);
        record.retry_after = now + delay; write_record(record); state_ = LocalCredentialState::Locked;
        return { false, "invalid credential", delay };
    } catch (...) { state_ = LocalCredentialState::Damaged; return { false, "local credential storage is damaged" }; }
}

LocalCredentialResult LocalCredential::change(const std::string& current_credential,
                                               const std::string& new_credential) {
    if (!is_unlocked()) return { false, "node is locked" };
    try {
        auto current = read_record();
        const auto now = now_seconds();
        if (current.retry_after > now) return { false, "try again later", current.retry_after - now };
        auto supplied = derive(node_id_, current_credential, current.salt);
        const bool current_valid = fixed_equal(supplied, current.verifier);
        secure_zero(supplied.data(), supplied.size());
        if (!current_valid) {
            if (current.failed_attempts < std::numeric_limits<std::uint32_t>::max()) ++current.failed_attempts;
            const auto delay = delay_seconds(current.failed_attempts);
            current.retry_after = now + delay;
            write_record(current);
            return { false, "current credential is invalid", delay };
        }

        Record record;
        record.node_id = node_id_; record.salt = random_bytes(salt_size);
        record.verifier = derive(node_id_, new_credential, record.salt); write_record(record);
        secure_zero(record.verifier.data(), record.verifier.size());
        state_ = new_credential.empty() ? LocalCredentialState::Disabled : LocalCredentialState::Unlocked;
        return { true, new_credential.empty() ? "local protection disabled" : "local credential saved" };
    } catch (...) { return { false, "cannot save local credential" }; }
}

std::uint64_t LocalCredential::retry_seconds() const {
    try { const auto retry = read_record().retry_after; const auto now = now_seconds(); return retry > now ? retry - now : 0; }
    catch (...) { return 0; }
}

std::uint64_t LocalCredential::delay_seconds(std::uint32_t attempts) {
    if (attempts == 0) return 0;
    return std::uint64_t{1} << std::min<std::uint32_t>(attempts, 30);
}
