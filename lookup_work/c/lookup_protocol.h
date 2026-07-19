#pragma once

#include <cstdint>
#include <sstream>
#include <string>
#include <unordered_map>

#include "peer_knowledge.h"

struct LookupRequest {
    std::string query_id;
    std::string origin_node_id;
    std::string target_node_id;
    std::string purpose;
    int forwarded = 0;
    int forward_limit = 5;
    std::uint64_t created_at = 0;

    std::string serialize() const {
        std::ostringstream out;
        out << "query_id=" << query_id << '\n'
            << "origin=" << origin_node_id << '\n'
            << "target=" << target_node_id << '\n'
            << "purpose=" << purpose << '\n'
            << "forwarded=" << forwarded << '\n'
            << "forward_limit=" << forward_limit << '\n'
            << "created_at=" << created_at;
        return out.str();
    }
};

struct LookupResponse {
    std::string query_id;
    std::string origin_node_id;
    std::string target_node_id;
    std::string observer_node_id;
    bool found = false;
    std::string ip;
    int port = 0;
    std::uint64_t last_seen = 0;
    bool live = false;
    std::string source;
    // Derived locally by the lookup origin from the immediate sender; never serialized.
    std::string received_via_node_id;

    std::string serialize() const {
        std::ostringstream out;
        out << "query_id=" << query_id << '\n'
            << "origin=" << origin_node_id << '\n'
            << "target=" << target_node_id << '\n'
            << "observer=" << observer_node_id << '\n'
            << "found=" << (found ? 1 : 0) << '\n'
            << "ip=" << (found ? ip : "-") << '\n'
            << "port=" << (found ? port : 0) << '\n'
            << "last_seen=" << last_seen << '\n'
            << "live=" << (live ? 1 : 0) << '\n'
            << "source=" << source;
        return out.str();
    }
};

inline std::string lookup_forward_key(const std::string& query_id, const std::string& observer,
    const std::string& ip, int port, const std::string& source) {
    return query_id + "\n" + observer + "\n" + ip + "\n" + std::to_string(port) + "\n" + source;
}

struct ResolveRequest {
    std::string resolve_id;
    std::string query_id;
    std::string origin_node_id;
    std::string target_node_id;
    std::string observer_node_id;
    std::string ip;
    int port = 0;
    std::string source;
    std::uint64_t created_at = 0;

    std::string serialize() const {
        std::ostringstream out;
        out << "resolve_id=" << resolve_id << '\n'
            << "query_id=" << query_id << '\n'
            << "origin=" << origin_node_id << '\n'
            << "target=" << target_node_id << '\n'
            << "observer=" << observer_node_id << '\n'
            << "ip=" << ip << '\n'
            << "port=" << port << '\n'
            << "source=" << source << '\n'
            << "created_at=" << created_at;
        return out.str();
    }

    std::string forward_key() const {
        return lookup_forward_key(query_id, observer_node_id, ip, port, source);
    }
};

struct ResolveResponse {
    std::string resolve_id;
    std::string origin_node_id;
    std::string target_node_id;
    bool success = false;
    std::string reason;

    std::string serialize() const {
        std::ostringstream out;
        out << "resolve_id=" << resolve_id << '\n'
            << "origin=" << origin_node_id << '\n'
            << "target=" << target_node_id << '\n'
            << "success=" << (success ? 1 : 0) << '\n'
            << "reason=" << reason;
        return out.str();
    }
};

inline std::unordered_map<std::string, std::string> lookup_fields(std::string payload) {
    std::size_t escaped = 0;
    while ((escaped = payload.find("\\n", escaped)) != std::string::npos)
        payload.replace(escaped, 2, "\n");
    std::unordered_map<std::string, std::string> result;
    std::stringstream input(payload);
    std::string line;
    while (std::getline(input, line)) {
        const auto split = line.find('=');
        if (split != std::string::npos && split != 0)
            result.emplace(line.substr(0, split), line.substr(split + 1));
    }
    return result;
}

inline bool lookup_uint64(const std::string& value, std::uint64_t& result) {
    std::stringstream input(value);
    return static_cast<bool>(input >> result) && input.eof();
}

inline bool lookup_int(const std::string& value, int& result) {
    std::stringstream input(value);
    return static_cast<bool>(input >> result) && input.eof();
}

inline bool parse_lookup_request(const std::string& payload, LookupRequest& request) {
    const auto fields = lookup_fields(payload);
    const auto get = [&](const char* key) -> std::string {
        const auto it = fields.find(key);
        return it == fields.end() ? std::string{} : it->second;
    };
    request.query_id = get("query_id");
    request.origin_node_id = get("origin");
    request.target_node_id = get("target");
    request.purpose = get("purpose");
    if (request.query_id.size() < 16 || request.query_id.size() > 160 ||
        !peer_node_id_valid(request.origin_node_id) || !peer_node_id_valid(request.target_node_id) ||
        request.purpose.empty() || request.purpose.size() > 64 ||
        !lookup_int(get("forwarded"), request.forwarded) || request.forwarded < 0 || request.forwarded > 8 ||
        !lookup_int(get("forward_limit"), request.forward_limit) || request.forward_limit < 0 || request.forward_limit > 8 ||
        !lookup_uint64(get("created_at"), request.created_at) || request.created_at == 0)
        return false;
    return true;
}

inline bool parse_lookup_response(const std::string& payload, LookupResponse& response) {
    const auto fields = lookup_fields(payload);
    const auto get = [&](const char* key) -> std::string {
        const auto it = fields.find(key);
        return it == fields.end() ? std::string{} : it->second;
    };
    response.query_id = get("query_id");
    response.origin_node_id = get("origin");
    response.target_node_id = get("target");
    response.observer_node_id = get("observer");
    int found = 0;
    int live = 0;
    if (response.query_id.size() < 16 || response.query_id.size() > 160 ||
        !peer_node_id_valid(response.origin_node_id) || !peer_node_id_valid(response.target_node_id) ||
        !peer_node_id_valid(response.observer_node_id) ||
        !lookup_int(get("found"), found) || found < 0 || found > 1 ||
        !lookup_int(get("live"), live) || live < 0 || live > 1 ||
        !lookup_uint64(get("last_seen"), response.last_seen))
        return false;
    response.found = found == 1;
    response.live = live == 1;
    response.source = get("source");
    if (response.source.empty() || response.source.size() > 32) return false;
    if (response.found) {
        response.ip = get("ip");
        if (!lookup_int(get("port"), response.port) ||
            !peer_ip_valid(response.ip) || response.port <= 0 || response.port > 65535)
            return false;
    }
    return true;
}

inline bool parse_resolve_request(const std::string& payload, ResolveRequest& request) {
    const auto fields = lookup_fields(payload);
    const auto get = [&](const char* key) -> std::string {
        const auto it = fields.find(key);
        return it == fields.end() ? std::string{} : it->second;
    };
    request.resolve_id = get("resolve_id");
    request.query_id = get("query_id");
    request.origin_node_id = get("origin");
    request.target_node_id = get("target");
    request.observer_node_id = get("observer");
    request.ip = get("ip");
    request.source = get("source");
    if (request.resolve_id.size() < 16 || request.resolve_id.size() > 160 ||
        request.query_id.size() < 16 || request.query_id.size() > 160 ||
        !peer_node_id_valid(request.origin_node_id) || !peer_node_id_valid(request.target_node_id) ||
        !peer_node_id_valid(request.observer_node_id) || !peer_ip_valid(request.ip) ||
        !lookup_int(get("port"), request.port) || request.port <= 0 || request.port > 65535 ||
        !lookup_uint64(get("created_at"), request.created_at) || request.created_at == 0 ||
        (request.source != "runtime" && request.source != "bootstrap" && request.source != "peer"))
        return false;
    return true;
}

inline bool parse_resolve_response(const std::string& payload, ResolveResponse& response) {
    const auto fields = lookup_fields(payload);
    const auto get = [&](const char* key) -> std::string {
        const auto it = fields.find(key);
        return it == fields.end() ? std::string{} : it->second;
    };
    response.resolve_id = get("resolve_id");
    response.origin_node_id = get("origin");
    response.target_node_id = get("target");
    response.reason = get("reason");
    int success = 0;
    if (response.resolve_id.size() < 16 || response.resolve_id.size() > 160 ||
        !peer_node_id_valid(response.origin_node_id) || !peer_node_id_valid(response.target_node_id) ||
        !lookup_int(get("success"), success) || success < 0 || success > 1 || response.reason.size() > 96)
        return false;
    response.success = success == 1;
    return true;
}
