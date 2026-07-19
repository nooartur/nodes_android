#pragma once

#include <cstdint>
#include <sstream>
#include <string>
#include <unordered_map>

#include "peer_knowledge.h"

struct PunchRequest {
    std::string punch_id, origin_node_id, target_node_id, origin_ip, origin_ticket;
    int origin_port = 0;
    std::uint64_t created_at = 0;
    std::string serialize() const {
        std::ostringstream out;
        out << "punch_id=" << punch_id << '\n' << "origin=" << origin_node_id << '\n'
            << "target=" << target_node_id << '\n' << "origin_ip=" << origin_ip << '\n'
            << "origin_port=" << origin_port << '\n' << "origin_ticket=" << origin_ticket << '\n'
            << "created_at=" << created_at;
        return out.str();
    }
};

struct PunchReady {
    std::string punch_id, origin_node_id, target_node_id, target_ip, target_ticket;
    int target_port = 0;
    std::uint64_t created_at = 0;
    std::string serialize() const {
        std::ostringstream out;
        out << "punch_id=" << punch_id << '\n' << "origin=" << origin_node_id << '\n'
            << "target=" << target_node_id << '\n' << "target_ip=" << target_ip << '\n'
            << "target_port=" << target_port << '\n' << "target_ticket=" << target_ticket << '\n'
            << "created_at=" << created_at;
        return out.str();
    }
};

inline std::unordered_map<std::string, std::string> punch_fields(std::string payload) {
    std::size_t pos = 0;
    while ((pos = payload.find("\\n", pos)) != std::string::npos) payload.replace(pos, 2, "\n");
    std::unordered_map<std::string, std::string> result;
    std::stringstream input(payload); std::string line;
    while (std::getline(input, line)) {
        const auto split = line.find('=');
        if (split != std::string::npos && split != 0) result.emplace(line.substr(0, split), line.substr(split + 1));
    }
    return result;
}

inline bool punch_number(const std::string& text, std::uint64_t& value) {
    std::stringstream input(text); return static_cast<bool>(input >> value) && input.eof();
}
inline bool punch_port(const std::string& text, int& value) {
    std::stringstream input(text); return static_cast<bool>(input >> value) && input.eof() && value > 0 && value <= 65535;
}
inline bool punch_token(const std::string& value) { return value.size() >= 16 && value.size() <= 160; }

inline bool parse_punch_request(const std::string& payload, PunchRequest& request) {
    const auto fields = punch_fields(payload);
    const auto get = [&](const char* key) { const auto it = fields.find(key); return it == fields.end() ? std::string{} : it->second; };
    request.punch_id = get("punch_id"); request.origin_node_id = get("origin");
    request.target_node_id = get("target"); request.origin_ip = get("origin_ip");
    request.origin_ticket = get("origin_ticket");
    return punch_token(request.punch_id) && punch_token(request.origin_ticket) &&
        peer_node_id_valid(request.origin_node_id) && peer_node_id_valid(request.target_node_id) &&
        peer_ip_valid(request.origin_ip) && punch_port(get("origin_port"), request.origin_port) &&
        punch_number(get("created_at"), request.created_at) && request.created_at != 0;
}

inline bool parse_punch_ready(const std::string& payload, PunchReady& ready) {
    const auto fields = punch_fields(payload);
    const auto get = [&](const char* key) { const auto it = fields.find(key); return it == fields.end() ? std::string{} : it->second; };
    ready.punch_id = get("punch_id"); ready.origin_node_id = get("origin");
    ready.target_node_id = get("target"); ready.target_ip = get("target_ip");
    ready.target_ticket = get("target_ticket");
    return punch_token(ready.punch_id) && punch_token(ready.target_ticket) &&
        peer_node_id_valid(ready.origin_node_id) && peer_node_id_valid(ready.target_node_id) &&
        peer_ip_valid(ready.target_ip) && punch_port(get("target_port"), ready.target_port) &&
        punch_number(get("created_at"), ready.created_at) && ready.created_at != 0;
}

struct PunchReversePath { std::string previous_hop_node_id; std::uint64_t expires_at = 0; };
