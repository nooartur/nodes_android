#pragma once

#include <sstream>
#include <string>
#include <cstdlib>
#include <cctype>
#include <unordered_map>
#include <iostream>

#include "packet.h"

// =========================
// SAFE STOI
// =========================
inline int safe_stoi(const std::string& s) {

    if (s.empty()) return 0;

    size_t i = 0;

    while (i < s.size() &&
        (s[i] == ' ' || s[i] == '\r' || s[i] == '\n' || s[i] == '\t')) {
        i++;
    }

    if (i >= s.size()) return 0;

    bool negative = false;

    if (s[i] == '-') {
        negative = true;
        i++;
    }
    else if (s[i] == '+') {
        i++;
    }

    long result = 0;
    bool has_digit = false;

    while (i < s.size() &&
        std::isdigit(static_cast<unsigned char>(s[i]))) {

        result = result * 10 + (s[i] - '0');
        has_digit = true;
        i++;
    }

    if (!has_digit) return 0;

    return negative ? -result : result;
}

// =========================
// SAFE STOULL
// =========================
inline uint64_t safe_stoull(const std::string& s) {

    if (s.empty()) return 0;

    uint64_t result = 0;

    for (char c : s) {
        if (c >= '0' && c <= '9') {
            result = result * 10 + (c - '0');
        }
    }

    return result;
}

// =========================
// SERIALIZE
// =========================
inline std::string serialize(const Packet& p) {

    std::stringstream ss;

    ss << "version:" << p.version << "\n";
    ss << "id:" << p.id << "\n";
    ss << "from:" << p.from << "\n";
    ss << "to:" << p.to << "\n";

    ss << "category:" << p.category << "\n";
    ss << "type:" << p.type << "\n";

    ss << "timestamp:" << p.timestamp << "\n";

    ss << "ttl:" << p.ttl << "\n";
    ss << "hops:" << p.hops << "\n";

    ss << "listen_port:" << p.listen_port << "\n";
    ss << "reply_to:" << p.reply_to << "\n";
    ss << "relay_id:" << p.relay_id << "\n";
    ss << "client_node_id:" << p.client_node_id << "\n";
    ss << "exit_node_id:" << p.exit_node_id << "\n";
    ss << "hop_count:" << p.hop_count << "\n";
    ss << "direction:" << p.direction << "\n";
    ss << "session_id:" << p.session_id << "\n";
    ss << "destination_host:" << p.destination_host << "\n";
    ss << "destination_port:" << p.destination_port << "\n";
    ss << "reason:" << p.reason << "\n";

    ss << "payload_size:" << p.payload.size() << "\n";

    ss << "\n";

    ss << p.payload;

    return ss.str();
}

// =========================
// DESERIALIZE
// =========================
inline Packet deserialize(const std::string& data) {

    Packet p;

    if (data.empty()) {
        return p;
    }

    size_t header_end = data.find("\n\n");

    if (header_end == std::string::npos) {
        return p;
    }

    std::string header = data.substr(0, header_end);
    std::string body = data.substr(header_end + 2);

    std::stringstream hs(header);
    std::string line;

    std::unordered_map<std::string, std::string> kv;

    while (std::getline(hs, line)) {

        size_t pos = line.find(':');

        if (pos == std::string::npos)
            continue;

        std::string key = line.substr(0, pos);
        std::string value = line.substr(pos + 1);

        kv[key] = value;
    }

    p.version = safe_stoi(kv["version"]);

    p.id = kv["id"];

    p.from = kv["from"];
    p.to = kv["to"];

    p.category = kv["category"];
    p.type = kv["type"];

    p.timestamp = safe_stoull(kv["timestamp"]);

    p.ttl = safe_stoi(kv["ttl"]);
    p.hops = safe_stoi(kv["hops"]);

    p.listen_port = safe_stoi(kv["listen_port"]);
    p.reply_to = kv["reply_to"];
    p.relay_id = kv["relay_id"];
    p.client_node_id = kv["client_node_id"];
    p.exit_node_id = kv["exit_node_id"];
    p.hop_count = safe_stoi(kv["hop_count"]);
    p.direction = kv["direction"];
    p.session_id = kv["session_id"];
    p.destination_host = kv["destination_host"];
    p.destination_port = safe_stoi(kv["destination_port"]);
    p.reason = kv["reason"];

    p.payload_size = (size_t)safe_stoull(kv["payload_size"]);

    if (p.payload_size > body.size()) {
        p.payload = body;
    }
    else {
        p.payload = body.substr(0, p.payload_size);
    }

    return p;
}
