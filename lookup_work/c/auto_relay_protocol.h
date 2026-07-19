#pragma once

#include <cstdint>
#include <sstream>
#include <string>
#include <unordered_map>

#include "peer_knowledge.h"

struct AutoRelayOpen {
    std::string circuit_id, origin_node_id, target_node_id;
    std::uint64_t created_at = 0;
    std::string serialize() const {
        return "circuit_id=" + circuit_id + "\norigin=" + origin_node_id +
            "\ntarget=" + target_node_id + "\ncreated_at=" + std::to_string(created_at);
    }
};

inline bool parse_auto_relay_open(const std::string& payload, AutoRelayOpen& value) {
    std::unordered_map<std::string, std::string> fields;
    std::stringstream input(payload); std::string line;
    while (std::getline(input, line)) {
        const auto split = line.find('=');
        if (split != std::string::npos && split != 0) fields.emplace(line.substr(0, split), line.substr(split + 1));
    }
    const auto get = [&](const char* key) { const auto it = fields.find(key); return it == fields.end() ? std::string{} : it->second; };
    value.circuit_id = get("circuit_id"); value.origin_node_id = get("origin"); value.target_node_id = get("target");
    std::stringstream created(get("created_at"));
    return value.circuit_id.size() >= 16 && value.circuit_id.size() <= 160 &&
        peer_node_id_valid(value.origin_node_id) && peer_node_id_valid(value.target_node_id) &&
        static_cast<bool>(created >> value.created_at) && created.eof() && value.created_at != 0;
}

struct AutoRelayCircuit {
    std::string circuit_id, origin_node_id, target_node_id;
    std::string previous_hop_node_id, next_hop_node_id;
    bool active = false;
    std::uint64_t last_used = 0;
};

inline constexpr const char* auto_relay_open = "AUTO_RELAY_OPEN";
inline constexpr const char* auto_relay_open_ok = "AUTO_RELAY_OPEN_OK";
inline constexpr const char* auto_relay_data = "AUTO_RELAY_DATA";
inline constexpr const char* auto_relay_close = "AUTO_RELAY_CLOSE";
