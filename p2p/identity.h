#pragma once

#include <string>
#include <fstream>
#include <filesystem>
#include <random>
#include <vector>
#include <sstream>
#include <cctype>
#include <ctime>
#include <mutex>
#include <unordered_map>

enum class NodeRole
{
    BOOTSTRAP,
    MASTER,
    SLAVE
};

struct Identity
{
    // stable identity
    std::string node_id;

    // platform
    std::string os;
    std::string arch;
    std::string artifact;

    // network diagnostics
    bool outbound_ok = false;
    bool inbound_possible = false;
    bool nat_detected = false;

    // observed by remote peer/bootstrap
    std::string public_ip;
    int observed_port = 0;

    // local environment
    std::vector<std::string> local_ips;

    // capabilities
    std::vector<std::string> capabilities;

    // role system
    bool bootstrap_enabled = false;

    std::string upstream_node_id;

    NodeRole role = NodeRole::SLAVE;
};

inline std::string random_hex(size_t len = 32)
{
    static const char* chars =
        "0123456789abcdef";

    std::random_device rd;

    std::string s;

    for (size_t i = 0; i < len; ++i)
    {
        s += chars[rd() % 16];
    }

    return s;
}

inline std::string detect_os()
{
#ifdef _WIN32
    return "windows";
#elif defined(__ANDROID__)
    return "android";
#elif __FreeBSD__
    return "freebsd";
#elif __linux__
    return "linux";
#elif __APPLE__
    return "macos";
#else
    return "unknown";
#endif
}

inline std::string detect_arch()
{
#if defined(__x86_64__) || defined(_M_X64)
    return "x64";
#elif defined(__i386) || defined(_M_IX86)
    return "x86";
#elif defined(__aarch64__)
    return "arm64";
#elif defined(__arm__)
    return "arm";
#else
    return "unknown";
#endif
}

inline std::string build_artifact_name()
{
#ifdef _WIN32
    return detect_os() + "_" +
        detect_arch() +
        "_nodes.exe";
#else
    return detect_os() + "_" +
        detect_arch() +
        "_nodes";
#endif
}

inline void detect_identity_environment(
    Identity& id)
{
    id.os = detect_os();

    id.arch = detect_arch();

    id.artifact = build_artifact_name();

    id.outbound_ok = true;

    id.inbound_possible = false;

    id.nat_detected = false;
}

inline void set_upstream(
    Identity& id,
    const std::string& node_id)
{
    id.upstream_node_id =
        node_id;
}

inline bool find_upstream_master(
    Identity& id)
{
    //
    // bootstrap.dat
    //

    {
        std::ifstream in("bootstrap.dat");

        std::string line;

        while (std::getline(in, line))
        {
            std::stringstream ss(line);

            std::string node_id;
            std::string endpoint;

            ss >> node_id >> endpoint;

            if (!node_id.empty())
            {
                id.upstream_node_id = node_id;
                return true;
            }
        }
    }

    //
    // peers.dat
    //

    {
        std::ifstream in("peers.dat");

        std::string line;

        while (std::getline(in, line))
        {
            std::stringstream ss(line);

            std::string node_id;
            std::string ip;
            int port = 0;

            ss >> node_id >> ip >> port;

            if (!node_id.empty())
            {
                id.upstream_node_id = node_id;
                return true;
            }
        }
    }

    id.upstream_node_id.clear();

    return false;
}

inline void detect_role(
    Identity& id)
{
    //
    // bootstrap всегда выигрывает
    //

    if (id.bootstrap_enabled)
    {
        id.role = NodeRole::BOOTSTRAP;
        return;
    }

    //
    // честный IP -> master
    //

    if (id.inbound_possible &&
        !id.nat_detected)
    {
        id.role = NodeRole::MASTER;
        id.upstream_node_id.clear();
        return;
    }

    //
    // иначе slave
    //

    id.role = NodeRole::SLAVE;

    find_upstream_master(id);
}

inline std::string role_to_string(
    const Identity& id)
{
    switch (id.role)
    {
    case NodeRole::BOOTSTRAP:

        return "bootstrap";

    case NodeRole::MASTER:

        return "master";

    case NodeRole::SLAVE:

        if (!id.upstream_node_id.empty())
        {
            return
                "slave+" +
                id.upstream_node_id;
        }

        return "slave";
    }

    return "slave";
}

inline std::string get_my_role(
    Identity& id)
{
    detect_role(id);

    return role_to_string(id);
}

inline Identity load_or_create_identity()
{
    std::ifstream in("identity.dat");

    Identity id;

    if (in.good())
    {
        std::getline(
            in,
            id.node_id);

        if (!id.node_id.empty())
        {
            detect_identity_environment(id);

            return id;
        }
    }

    id.node_id =
        random_hex();

    detect_identity_environment(id);

    std::ofstream out(
        "identity.dat");

    out << id.node_id;

    return id;
}

inline std::string read_identity_node_id()
{
    std::ifstream in("identity.dat");
    std::string node_id;
    in >> node_id;
    return node_id;
}

inline std::string sanitize_log_identity(const std::string& node_id)
{
    std::string safe;

    for (unsigned char ch : node_id)
    {
        if (std::isalnum(ch) || ch == '_' || ch == '-' || ch == '.')
        {
            safe.push_back(static_cast<char>(ch));
        }
    }

    return safe;
}

inline std::string node_log_filename()
{
    std::string safe = sanitize_log_identity(read_identity_node_id());

    if (safe.empty())
    {
        Identity id = load_or_create_identity();
        safe = sanitize_log_identity(id.node_id);
    }

    return safe + ".log";
}

inline std::string node_debug_log_filename()
{
    std::string safe = sanitize_log_identity(read_identity_node_id());

    if (safe.empty())
    {
        Identity id = load_or_create_identity();
        safe = sanitize_log_identity(id.node_id);
    }

    return safe + ".debug.log";
}

inline uint64_t log_unix_time_now()
{
    return static_cast<uint64_t>(std::time(nullptr));
}

inline bool is_high_volume_log_action(const std::string& action)
{
    return
        action == "ACK_SEND" ||
        action == "ACK_RECV" ||
        action == "RETRY" ||
        action == "DROP" ||
        action == "SEND" ||
        action == "DELIVER" ||
        action == "RECV" ||
        action == "SEND_PEERS" ||
        action == "RELAY_RELAY_DATA" ||
        action == "RELAY_DATA_REJECT";
}

inline bool is_user_log_action(const std::string& action)
{
    return
        action == "START" ||
        action == "SHUTDOWN" ||
        action == "PORT" ||
        action == "ERROR" ||
        action == "BOOTSTRAP" ||
        action == "MESSAGE" ||
        action == "MESSAGE_SENT" ||
        action == "MAIL_QUEUED" ||
        action == "MAIL_INBOX" ||
        action == "MAIL_SENT" ||
        action == "MAIL_SENT_BY_RECEIPT" ||
        action == "MAIL_OUTBOX_FAIL" ||
        action == "MAIL_INBOX_FAIL" ||
        action == "MAIL_REJECT" ||
        action == "MAIL_RECEIPT_REJECT" ||
        action == "MAIL_RETRY_LIMIT" ||
        action == "MAIL_RETRY_SAVE_FAIL" ||
        action == "RELAY_RELAY_REQUEST" ||
        action == "RELAY_RELAY_APPROVE" ||
        action == "RELAY_RELAY_REJECT" ||
        action == "RELAY_RELAY_CANCEL" ||
        action == "RELAY_RELAY_CLOSE" ||
        action == "RELAY_RELAY_OPEN" ||
        action == "RELAY_RELAY_OPEN_OK" ||
        action == "RELAY_RELAY_OPEN_FAIL" ||
        action.find("GUI_") == 0 ||
        action.find("STREAM_ERROR") == 0 ||
        action.find("CONNECTION_") == 0;
}

inline void append_log_line(const std::string& filename, uint64_t ts, const std::string& action, const std::string& detail)
{
    std::error_code ec;
    const uintmax_t max_size =
        filename.find(".debug.") != std::string::npos
            ? 2ull * 1024ull * 1024ull
            : 10ull * 1024ull * 1024ull;

    if (std::filesystem::exists(filename, ec) &&
        std::filesystem::file_size(filename, ec) > max_size)
    {
        const std::string old_name = filename + ".old";
        std::filesystem::remove(old_name, ec);
        std::filesystem::rename(filename, old_name, ec);
    }

    std::ofstream out(filename, std::ios::app);
    out << ts << " " << action;

    if (!detail.empty())
    {
        out << " " << detail;
    }

    out << "\n";
}

inline void write_debug_log_throttled(const std::string& action, const std::string& detail)
{
    if (action == "RELAY_RELAY_DATA")
    {
        return;
    }

    static std::mutex debug_mutex;
    static std::unordered_map<std::string, uint64_t> last_debug_line;

    const uint64_t now = log_unix_time_now();
    const std::string key = is_high_volume_log_action(action)
        ? action
        : action + "|" + detail.substr(0, 96);

    {
        std::lock_guard<std::mutex> lock(debug_mutex);
        auto it = last_debug_line.find(key);
        if (it != last_debug_line.end() && now >= it->second && now - it->second < 60)
        {
            return;
        }
        last_debug_line[key] = now;
    }

    append_log_line(node_debug_log_filename(), now, action, detail);
}

inline void write_project_log(const std::string& action, const std::string& detail)
{
    const uint64_t now = log_unix_time_now();

    if (is_user_log_action(action))
    {
        append_log_line(node_log_filename(), now, action, detail);
        return;
    }

    if (is_high_volume_log_action(action))
    {
        write_debug_log_throttled(action, detail);
        return;
    }

    write_debug_log_throttled(action, detail);
}
