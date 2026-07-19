#pragma once

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "net_platform.h"
#include "peer.h"

struct SoftPeerRecord {
    Peer peer;
    std::uint64_t first_seen_time = 0;
    std::uint64_t last_seen_time = 0;
    std::uint64_t mentions = 0;
    std::uint64_t failures = 0;
    std::vector<std::string> sources;
};

struct HardPeerRecord {
    Peer peer;
    std::uint64_t first_seen_time = 0;
    std::uint64_t last_seen_time = 0;
    std::uint64_t successes = 0;
    std::uint64_t failures = 0;
    std::uint64_t last_failure_time = 0;
    std::vector<std::string> sources;
};

inline bool peer_node_id_valid(const std::string& value)
{
    return value.size() == 32 &&
        std::all_of(value.begin(), value.end(), [](unsigned char ch) {
            return std::isxdigit(ch) != 0;
        });
}

inline bool peer_ip_valid(const std::string& value)
{
    in_addr ipv4{};
    in6_addr ipv6{};
    return inet_pton(AF_INET, value.c_str(), &ipv4) == 1 ||
        inet_pton(AF_INET6, value.c_str(), &ipv6) == 1;
}

inline bool peer_endpoint_valid(const Peer& peer)
{
    return peer_node_id_valid(peer.node_id) &&
        peer_ip_valid(peer.ip) &&
        peer.port > 0 && peer.port <= 65535;
}

inline bool same_peer_endpoint(const Peer& left, const Peer& right)
{
    return left.node_id == right.node_id &&
        left.ip == right.ip &&
        left.port == right.port;
}

inline std::vector<std::string> parse_peer_sources(const std::string& text)
{
    std::vector<std::string> result;
    if (text.empty() || text == "-") return result;

    std::stringstream input(text);
    std::string source;
    while (std::getline(input, source, ',')) {
        if (peer_node_id_valid(source) &&
            std::find(result.begin(), result.end(), source) == result.end()) {
            result.push_back(source);
        }
    }
    if (result.size() > 7) result.resize(7);
    return result;
}

inline std::string serialize_peer_sources(const std::vector<std::string>& sources)
{
    if (sources.empty()) return "-";
    std::ostringstream output;
    for (std::size_t index = 0; index < sources.size() && index < 7; ++index) {
        if (index != 0) output << ',';
        output << sources[index];
    }
    return output.str();
}

inline void remember_peer_source(
    std::vector<std::string>& sources,
    const std::string& source_node_id)
{
    if (!peer_node_id_valid(source_node_id)) return;
    sources.erase(
        std::remove(sources.begin(), sources.end(), source_node_id),
        sources.end());
    sources.insert(sources.begin(), source_node_id);
    if (sources.size() > 7) sources.resize(7);
}

inline bool parse_soft_peer_record(const std::string& line, SoftPeerRecord& record)
{
    std::string sources;
    std::stringstream input(line);
    if (!(input >> record.peer.node_id >> record.peer.ip >> record.peer.port
        >> record.first_seen_time >> record.last_seen_time
        >> record.mentions >> record.failures >> sources)) {
        return false;
    }
    std::string extra;
    if (input >> extra) return false;
    record.sources = parse_peer_sources(sources);
    return peer_endpoint_valid(record.peer) &&
        record.first_seen_time != 0 && record.last_seen_time != 0;
}

inline bool parse_hard_peer_record(const std::string& line, HardPeerRecord& record)
{
    std::string sources;
    std::stringstream input(line);
    if (!(input >> record.peer.node_id >> record.peer.ip >> record.peer.port
        >> record.first_seen_time >> record.last_seen_time
        >> record.successes >> record.failures >> record.last_failure_time >> sources)) {
        return false;
    }
    std::string extra;
    if (input >> extra) return false;
    record.sources = parse_peer_sources(sources);
    return peer_endpoint_valid(record.peer) &&
        record.first_seen_time != 0;
}

inline std::string serialize_soft_peer_record(const SoftPeerRecord& record)
{
    std::ostringstream output;
    output << record.peer.node_id << ' ' << record.peer.ip << ' ' << record.peer.port << ' '
        << record.first_seen_time << ' ' << record.last_seen_time << ' '
        << record.mentions << ' ' << record.failures << ' '
        << serialize_peer_sources(record.sources);
    return output.str();
}

inline std::string serialize_hard_peer_record(const HardPeerRecord& record)
{
    std::ostringstream output;
    output << record.peer.node_id << ' ' << record.peer.ip << ' ' << record.peer.port << ' '
        << record.first_seen_time << ' ' << record.last_seen_time << ' '
        << record.successes << ' ' << record.failures << ' '
        << record.last_failure_time << ' '
        << serialize_peer_sources(record.sources);
    return output.str();
}

inline std::vector<SoftPeerRecord> load_soft_peer_records(
    const std::string& path = "softpeers.dat")
{
    std::vector<SoftPeerRecord> records;
    std::ifstream input(path);
    std::string line;
    while (std::getline(input, line)) {
        SoftPeerRecord record;
        if (parse_soft_peer_record(line, record)) records.push_back(record);
    }
    return records;
}

inline std::vector<HardPeerRecord> load_hard_peer_records(
    const std::string& path = "peers.dat")
{
    std::vector<HardPeerRecord> records;
    std::ifstream input(path);
    std::string line;
    while (std::getline(input, line)) {
        HardPeerRecord record;
        if (parse_hard_peer_record(line, record)) records.push_back(record);
    }
    return records;
}

inline void save_soft_peer_records(
    std::vector<SoftPeerRecord> records,
    const std::string& path = "softpeers.dat")
{
    std::sort(records.begin(), records.end(), [](const auto& left, const auto& right) {
        if (left.peer.node_id != right.peer.node_id) return left.peer.node_id < right.peer.node_id;
        if (left.peer.ip != right.peer.ip) return left.peer.ip < right.peer.ip;
        return left.peer.port < right.peer.port;
    });
    const auto temp = path + ".tmp";
    std::ofstream output(temp, std::ios::trunc);
    for (const auto& record : records) output << serialize_soft_peer_record(record) << '\n';
    output.close();
    std::remove(path.c_str());
    std::rename(temp.c_str(), path.c_str());
}

inline void save_hard_peer_records(
    std::vector<HardPeerRecord> records,
    const std::string& path = "peers.dat")
{
    std::sort(records.begin(), records.end(), [](const auto& left, const auto& right) {
        return left.peer.node_id < right.peer.node_id;
    });
    const auto temp = path + ".tmp";
    std::ofstream output(temp, std::ios::trunc);
    for (const auto& record : records) output << serialize_hard_peer_record(record) << '\n';
    output.close();
    std::remove(path.c_str());
    std::rename(temp.c_str(), path.c_str());
}
