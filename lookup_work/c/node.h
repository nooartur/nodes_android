#pragma once

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#include <vector>
#include <iostream>
#include <fstream>
#include <sstream>
#include <unordered_set>
#include <unordered_map>
#include <chrono>
#include <thread>
#include <atomic>
#include <mutex>
#include <ctime>
#include "base64.h"
#include <cctype>

#include "packet.h"
#include "discovery.h"
#include "peer.h"
#include "peer_knowledge.h"
#include "network_rules.h"
#include "lookup_protocol.h"
#include "auto_relay_protocol.h"
#include "punch_protocol.h"
#include "punch_transport.h"
#include "transaction_queue.h"
#include "transport.h"
#include "identity.h"
#include "bootstrap.h"
#include "artifact.h"
#include "artifact_store.h"
#include "mail_service.h"
#include "routemanager.h"
#include "relay.h"
#include "crypto_state.h"
#include <algorithm>
#include <random>
#include <filesystem>
#include <cmath>

#ifdef __FreeBSD__
#include <sys/sysctl.h>
#endif

#ifndef _WIN32
#include <unistd.h>
#endif

class Node {
private:
    double my_lat = 0.0;
    double my_lon = 0.0;
    double PI = 3.14159265358979323846;

    double EE = 2.71599265358979323846;
    std::mt19937 rng{ std::random_device{}() };

    enum Evidence : int {
        E_SOFT = 1,
        E_MEDIUM = 2,
        E_HARD = 3
    };

    struct RouteEntry {
        Peer next_hop;
        int hops = 0;
        std::chrono::steady_clock::time_point last_seen;
    };

    struct PendingAck {
        Packet packet;
        int retries = 0;
        uint64_t last_attempt = 0;
    };

    struct PendingProbe {
        Peer peer;
        std::string tier;
        std::uint64_t started = 0;
    };

    struct LookupReversePath {
        std::string previous_hop_node_id;
        std::string origin_node_id;
        std::uint64_t expires_at = 0;
    };

    struct LookupForwardPath {
        Peer next_hop;
        std::uint64_t expires_at = 0;
    };

    struct ResolveReversePath {
        std::string previous_hop_node_id;
        std::string origin_node_id;
        std::uint64_t expires_at = 0;
    };

    struct PendingResolveRoute {
        std::string target_node_id;
        std::string next_hop_node_id;
        std::uint64_t expires_at = 0;
    };

    std::unordered_map<std::string, uint64_t> peer_event_log_last;
    std::mutex peer_event_log_mutex;
    std::unordered_map<std::string, std::uint64_t> direct_observation_last;
    std::mutex direct_observation_mutex;
    std::mutex knowledge_file_mutex;
    std::unordered_map<std::string, PendingProbe> pending_probes;
    std::mutex probe_mutex;
    std::unordered_map<std::string, std::pair<Peer, std::uint64_t>> runtime_bootstrap_candidates;
    std::mutex runtime_bootstrap_mutex;
    std::unordered_map<std::string, std::uint64_t> seen_lookups;
    std::unordered_map<std::string, LookupReversePath> lookup_reverse_paths;
    std::unordered_map<std::string, LookupForwardPath> lookup_forward_paths;
    std::unordered_map<std::string, std::vector<LookupResponse>> lookup_results;
    std::unordered_map<std::string, ResolveReversePath> resolve_reverse_paths;
    std::unordered_map<std::string, PendingResolveRoute> pending_resolve_routes;
    std::unordered_map<std::string, PunchReversePath> punch_reverse_paths;
    std::unordered_map<std::string, AutoRelayCircuit> auto_relay_circuits;
    std::unordered_map<std::string, std::string> auto_relay_by_peer;
    std::unordered_set<std::string> auto_route_recoveries;
    std::mutex auto_recovery_mutex;
    std::mutex lookup_mutex;

    // =========================
    // LOGGER
    // =========================
    std::string bytes_hex(const std::string& data) {
        static const char* hex = "0123456789ABCDEF";
        std::string out;
        out.reserve(data.size() * 3);

        for (unsigned char c : data) {
            if (!out.empty()) {
                out.push_back(' ');
            }
            out.push_back(hex[(c >> 4) & 0x0F]);
            out.push_back(hex[c & 0x0F]);
        }

        return out;
    }
    bool is_valid_utf8(const std::string& data) {
        const unsigned char* bytes = reinterpret_cast<const unsigned char*>(data.data());
        size_t i = 0;

        while (i < data.size()) {
            unsigned char c = bytes[i];
            size_t extra = 0;

            if (c <= 0x7F) {
                ++i;
                continue;
            }
            else if ((c & 0xE0) == 0xC0) {
                if (c < 0xC2) return false;
                extra = 1;
            }
            else if ((c & 0xF0) == 0xE0) {
                extra = 2;
            }
            else if ((c & 0xF8) == 0xF0) {
                if (c > 0xF4) return false;
                extra = 3;
            }
            else {
                return false;
            }

            if (i + extra >= data.size()) {
                return false;
            }

            for (size_t j = 1; j <= extra; ++j) {
                if ((bytes[i + j] & 0xC0) != 0x80) {
                    return false;
                }
            }

            i += extra + 1;
        }

        return true;
    }

#ifdef _WIN32
    std::wstring codepage_to_wide(const std::string& text, UINT codepage) {
        if (text.empty()) {
            return L"";
        }

        int wide_size = MultiByteToWideChar(
            codepage,
            0,
            text.data(),
            static_cast<int>(text.size()),
            nullptr,
            0);

        if (wide_size <= 0) {
            return L"";
        }

        std::wstring wide(static_cast<size_t>(wide_size), L'\0');
        MultiByteToWideChar(
            codepage,
            0,
            text.data(),
            static_cast<int>(text.size()),
            wide.data(),
            wide_size);

        return wide;
    }

    std::string wide_to_utf8(const std::wstring& wide) {
        if (wide.empty()) {
            return "";
        }

        int utf8_size = WideCharToMultiByte(
            CP_UTF8,
            0,
            wide.data(),
            static_cast<int>(wide.size()),
            nullptr,
            0,
            nullptr,
            nullptr);

        if (utf8_size <= 0) {
            return "";
        }

        std::string utf8(static_cast<size_t>(utf8_size), '\0');
        WideCharToMultiByte(
            CP_UTF8,
            0,
            wide.data(),
            static_cast<int>(wide.size()),
            utf8.data(),
            utf8_size,
            nullptr,
            nullptr);

        return utf8;
    }

    int legacy_text_score(const std::wstring& text) {
        int score = 0;

        for (wchar_t ch : text) {
            if ((ch >= L'а' && ch <= L'я') || (ch >= L'А' && ch <= L'Я') || ch == L'ё' || ch == L'Ё') {
                score += 4;
            }
            else if (ch >= 0x0400 && ch <= 0x052F) {
                score += 1;
            }
            else if ((ch >= L'a' && ch <= L'z') || (ch >= L'A' && ch <= L'Z') || ch == L' ' || ch == L'.' || ch == L',' || ch == L'!' || ch == L'?') {
                score += 2;
            }
            else if (ch < 32) {
                score -= 6;
            }
            else {
                score -= 1;
            }
        }

        return score;
    }
#endif

    std::string normalize_text_to_utf8(const std::string& text) {
        if (text.empty() || is_valid_utf8(text)) {
            return text;
        }

#ifdef _WIN32
        std::wstring cp866 = codepage_to_wide(text, 866);
        std::wstring cp1251 = codepage_to_wide(text, 1251);

        if (!cp866.empty() || !cp1251.empty()) {
            const std::wstring& best =
                legacy_text_score(cp866) >= legacy_text_score(cp1251)
                ? cp866
                : cp1251;

            std::string utf8 = wide_to_utf8(best);

            if (!utf8.empty()) {
                return utf8;
            }
        }
#endif

        return text;
    }
    void log(const std::string& action, const std::string& detail) {
        write_project_log(action, detail);
    }

    void log_peer_event(const std::string& node_id,
        const std::string& ip,
        int port,
        int evidence) {

        auto now_tp = std::chrono::system_clock::now();
        uint64_t ts = (uint64_t)std::chrono::duration_cast<std::chrono::seconds>(
            now_tp.time_since_epoch()).count();

        bool skip_peer_event_log = false;

        if (evidence == E_SOFT) {
            std::stringstream key;
            key << node_id << "|" << ip << "|" << port << "|" << evidence;

            {
                std::lock_guard<std::mutex> lock(peer_event_log_mutex);
                auto it = peer_event_log_last.find(key.str());

                if (it != peer_event_log_last.end() &&
                    ts >= it->second &&
                    ts - it->second < 60)
                {
                    skip_peer_event_log = true;
                }
                else {
                    peer_event_log_last[key.str()] = ts;
                }
            }

            if (skip_peer_event_log) {
                return;
            }
        }

        write_debug_log_throttled(
            "PEER_EVENT",
            node_id + " " + ip + " " + std::to_string(port) + " " + std::to_string(evidence));

    }

    void send_bootstrap_request(const Peer& p, const std::string& tier) {

        Packet pkt;

        pkt.id = generate_message_id();

        pkt.version = 2;

        pkt.from = identity.node_id;
        pkt.to = p.node_id;

        pkt.category = "CONTROL";
        pkt.type = "BOOTSTRAP_REQUEST";

        pkt.timestamp = (uint64_t)std::time(nullptr);

        pkt.ttl = 2;
        pkt.hops = 0;

        pkt.listen_port = transport.port;

        pkt.payload = capabilities_string();
        pkt.payload_size = pkt.payload.size();

        {
            std::lock_guard<std::mutex> lock(probe_mutex);
            pending_probes[pkt.id] = { p, tier, pkt.timestamp };
        }

        std::cout << "[BOOTSTRAP_REQUEST] " << p.node_id << std::endl;
        log("BOOTSTRAP_REQUEST", p.node_id);

        transport.send_packet(p.ip, p.port, identity.node_id, pkt, true);

        const auto request_id = pkt.id;
        const auto timeout = NetworkRules::load().probe_timeout_seconds;
        std::thread([this, request_id, timeout]() {
            std::this_thread::sleep_for(std::chrono::seconds(timeout));
            PendingProbe expired;
            bool found = false;
            {
                std::lock_guard<std::mutex> lock(probe_mutex);
                const auto it = pending_probes.find(request_id);
                if (it != pending_probes.end()) {
                    expired = it->second;
                    pending_probes.erase(it);
                    found = true;
                }
            }
            if (found && node_running) record_probe_failure(expired.peer, expired.tier);
        }).detach();

  std::this_thread::sleep_for(std::chrono::seconds(2));

        send_hello(p);

     
    }

    void send_bootstrap_response(const Peer& target, const std::string& reply_to) {

        std::stringstream ss;

        ss << "reply_to=" << reply_to << "\\n";
        ss << "capabilities=" << capabilities_string() << "\\n";

        auto sample = get_peer_sample(static_cast<std::size_t>(-1));

        for (auto& p : sample) {

            ss << p.node_id << " "
                << p.ip << " "
                << p.port << "\\n";
        }

        Packet pkt;

        pkt.id = generate_message_id();

        pkt.version = 2;

        pkt.from = identity.node_id;
        pkt.to = target.node_id;

        pkt.category = "CONTROL";
        pkt.type = "BOOTSTRAP_RESPONSE";

        pkt.timestamp = (uint64_t)std::time(nullptr);

        pkt.ttl = 2;
        pkt.hops = 0;

        pkt.listen_port = transport.port;

        pkt.payload = ss.str();
        pkt.payload_size = pkt.payload.size();

        log("BOOTSTRAP_RESPONSE", target.node_id);
          transport.reply_packet(target.node_id, pkt, true);
     //  transport.send_packet(target.ip, target.port, identity.node_id, pkt);
    }

    void handle_bootstrap_response(
        const std::string& payload,
        const std::string& source_node_id)
    {
        handle_peers_payload(payload, source_node_id);
    }

    void send_refresh_presence(const Peer& target) {
        if (!peer_endpoint_valid(target) || target.node_id == identity.node_id) return;
        Packet packet;
        packet.id = generate_message_id();
        packet.version = 2;
        packet.from = identity.node_id;
        packet.to = target.node_id;
        packet.category = "CONTROL";
        packet.type = "REFRESH_REQUEST";
        packet.timestamp = static_cast<std::uint64_t>(std::time(nullptr));
        packet.ttl = 1;
        packet.hops = 0;
        packet.listen_port = transport.port;
        packet.payload = "sent_at=" + std::to_string(packet.timestamp);
        packet.payload_size = packet.payload.size();
        if (!transport.reply_packet(target.node_id, packet, true))
            transport.send_packet(target.ip, target.port, identity.node_id, packet, true);
    }

    void send_refresh_response(const Peer& target, const std::string& reply_to) {
        Packet packet;
        packet.id = generate_message_id();
        packet.version = 2;
        packet.from = identity.node_id;
        packet.to = target.node_id;
        packet.category = "CONTROL";
        packet.type = "REFRESH_RESPONSE";
        packet.timestamp = static_cast<std::uint64_t>(std::time(nullptr));
        packet.ttl = 1;
        packet.hops = 0;
        packet.listen_port = transport.port;
        packet.payload = "reply_to=" + reply_to + "\nreceived_at=" + std::to_string(packet.timestamp);
        packet.payload_size = packet.payload.size();
        transport.reply_packet(target.node_id, packet, true);
    }

    std::string control_field(const std::string& payload, const std::string& name) const {
        std::string normalized = payload;
        std::size_t pos = 0;
        while ((pos = normalized.find("\\n", pos)) != std::string::npos) normalized.replace(pos, 2, "\n");
        std::stringstream input(normalized);
        std::string line;
        const std::string prefix = name + "=";
        while (std::getline(input, line)) {
            if (line.rfind(prefix, 0) == 0) return line.substr(prefix.size());
        }
        return {};
    }

    std::string capabilities_string() {
        std::vector<std::string> advertised;
        for (const auto& capability : capabilities)
            if (capability != "bootstrap") advertised.push_back(capability);
        if (bootstrap_mode) advertised.push_back("bootstrap");
        std::stringstream ss;

        for (size_t i = 0; i < advertised.size(); ++i) {

            ss << advertised[i];

            if (i + 1 < advertised.size())
                ss << ",";
        }

        return ss.str();
    }

    std::vector<Peer> get_peer_sample(size_t max_count = 8) {

        std::vector<Peer> sample;

        for (const auto& stored : load_hard_peer_records()) {
            const auto& p = stored.peer;

            if (p.node_id == identity.node_id)
                continue;

            sample.push_back(p);
        }

        std::shuffle(sample.begin(), sample.end(), rng);

        if (sample.size() > max_count) {
            sample.resize(max_count);
        }

        return sample;
    }

    void register_self_artifact() {

        Artifact a;

        a.platform = identity.os;
        a.architecture = identity.arch;

#ifdef _WIN32

        char path[MAX_PATH];

        GetModuleFileNameA(
            NULL,
            path,
            MAX_PATH);

        a.local_path = path;

#elif defined(__FreeBSD__)

        char path[4096];
        size_t size = sizeof(path);

        int mib[4] = {
            CTL_KERN,
            KERN_PROC,
            KERN_PROC_PATHNAME,
            -1
        };



        if (sysctl(mib, 4, path, &size, NULL, 0) != 0) {

            log("ARTIFACT", "sysctl_path_failed");

            return;
        }

        a.local_path = path;

#elif defined(__linux__)

        char path[4096];

        ssize_t len = readlink(
            "/proc/self/exe",
            path,
            sizeof(path) - 1);

        if (len == -1) {

            log("ARTIFACT", "readlink_failed");

            return;
        }

        path[len] = '\0';

        a.local_path = path;

#endif

        a.name =
            std::filesystem::path(
                a.local_path).filename().string();

        std::ifstream in(a.local_path,
            std::ios::binary | std::ios::ate);

        if (!in.good()) {

            log("ARTIFACT", "binary_not_found");

            return;
        }

        a.size = (uint64_t)in.tellg();



        a.hash =
            a.platform + "_" +
            a.architecture + "_" +
            a.name + "_" +
            std::to_string(a.size);

        a.timestamp = (uint64_t)std::time(nullptr);
        a.source_node_id = identity.node_id;



        copy_to_museum(a);



        log("SELF_ARTIFACT", a.hash);
    }

    bool build_self_artifact(Artifact& a) {

        a = Artifact{};

        a.platform = identity.os;
        a.architecture = identity.arch;

#ifdef _WIN32

        char path[MAX_PATH];

        GetModuleFileNameA(
            NULL,
            path,
            MAX_PATH);

        a.local_path = path;

#elif defined(__FreeBSD__)

        char path[4096];
        size_t size = sizeof(path);

        int mib[4] = {
            CTL_KERN,
            KERN_PROC,
            KERN_PROC_PATHNAME,
            -1
        };

        if (sysctl(mib, 4, path, &size, NULL, 0) != 0) {

            log("ARTIFACT", "sysctl_path_failed");

            return false;
        }

        a.local_path = path;

#elif defined(__linux__)

        char path[4096];

        ssize_t len = readlink(
            "/proc/self/exe",
            path,
            sizeof(path) - 1);

        if (len == -1) {

            log("ARTIFACT", "readlink_failed");

            return false;
        }

        path[len] = '\0';

        a.local_path = path;

#else

        log("ARTIFACT", "unsupported_platform");

        return false;

#endif

        a.name =
            std::filesystem::path(
                a.local_path).filename().string();

        std::ifstream in(a.local_path,
            std::ios::binary | std::ios::ate);

        if (!in.good()) {

            log("ARTIFACT", "binary_not_found");

            return false;
        }

        a.size = (uint64_t)in.tellg();

        a.hash =
            a.platform + "_" +
            a.architecture + "_" +
            a.name + "_" +
            std::to_string(a.size);

        a.timestamp = (uint64_t)std::time(nullptr);
        a.source_node_id = identity.node_id;

        return copy_to_museum(a);
    }

    std::string fake_hash_file(const std::string& path) {

        std::ifstream in(path, std::ios::binary | std::ios::ate);

        if (!in.good())
            return "";

        uint64_t size = (uint64_t)in.tellg();

        return std::filesystem::path(path).filename().string()
            + "_"
            + std::to_string(size);
    }

    bool copy_to_museum(Artifact& a)
    {
        std::filesystem::create_directories("./museum");

        std::filesystem::path museum_path =
            std::filesystem::path("museum") / a.hash;

        // РЈР¶Рµ СЃСѓС‰РµСЃС‚РІСѓРµС‚ в†’ РЅРёС‡РµРіРѕ РЅРµ РґРµР»Р°РµРј
        if (std::filesystem::exists(museum_path)) {

            log("MUSEUM_EXISTS", a.hash);

            a.local_path = museum_path.string();
            save_artifact(a);

            return true;
        }

        std::ifstream src(
            a.local_path,
            std::ios::binary);

        if (!src.good()) {

            log("MUSEUM_COPY_FAIL", a.local_path);

            return false;
        }

        std::ofstream dst(
            museum_path,
            std::ios::binary);

        if (!dst.good()) {

            log("MUSEUM_CREATE_FAIL", museum_path.string());

            return false;
        }

        dst << src.rdbuf();

        dst.close();
        src.close();

        // РџСЂРѕРІРµСЂРєР° СѓСЃРїРµС€РЅРѕР№ Р·Р°РїРёСЃРё
        if (!std::filesystem::exists(museum_path)) {

            log("MUSEUM_VERIFY_FAIL", a.hash);

            return false;
        }

        // РњРµРЅСЏРµРј local_path РўРћР›Р¬РљРћ РїРѕСЃР»Рµ СѓСЃРїРµС€РЅРѕРіРѕ РєРѕРїРёСЂРѕРІР°РЅРёСЏ
        a.local_path = museum_path.string();

        // Append-only metadata
        save_artifact(a);

        log("MUSEUM_COPY", a.hash);

        return true;
    }

    void send_package_fetch_request(
        const Peer& p,
        const std::string& hash) {

        Packet pkt;

        pkt.id = generate_message_id();

        pkt.version = 2;

        pkt.from = identity.node_id;
        pkt.to = p.node_id;

        pkt.category = "PACKAGE";
        pkt.type = "PACKAGE_FETCH_REQUEST";

        pkt.payload = hash;
        pkt.payload_size = pkt.payload.size();

        pkt.timestamp = (uint64_t)std::time(nullptr);

        pkt.ttl = 2;

        pkt.listen_port = transport.port;

        submit_transaction(pkt);

     //   transport.send_packet(p.ip,p.port,identity.node_id,pkt);

        log("PACKAGE_FETCH_REQUEST", hash);
    }

    void send_package_fetch_response(
        const Peer& target,
        const std::string& hash) {

        auto list = load_artifacts();

        for (auto& a : list) {

            if (a.hash != hash)
                continue;

            if (target.ip.empty() || target.port == 0) {
                log("PACKAGE_FETCH_RESPONSE_FAIL", hash + " no_target_route");
                return;
            }

            if (!transport.send_file_stream(
                target.ip,
                target.port,
                a.local_path,
                a,
                identity.node_id,
                transport.port))
            {
                log("PACKAGE_FETCH_RESPONSE_FAIL", hash);
                return;
            }

            log("PACKAGE_FETCH_STREAM", hash);

            return;
        }
    }

    void handle_package_fetch_response(
        const Packet& p) {

        size_t split =
            p.payload.find("\n\n");

        if (split == std::string::npos)
            return;

        std::string header =
            p.payload.substr(0, split);

        std::string encoded =
            p.payload.substr(split + 2);

        Artifact a;

        std::stringstream hs(header);

        std::string line;

        while (std::getline(hs, line)) {

            size_t pos = line.find('=');

            if (pos == std::string::npos)
                continue;

            std::string key =
                line.substr(0, pos);

            std::string value =
                line.substr(pos + 1);

            if (key == "hash")
                a.hash = value;

            else if (key == "name")
                a.name = value;

            else if (key == "size")
                a.size =
                std::strtoull(
                    value.c_str(),
                    nullptr,
                    10);

            else if (key == "platform")
                a.platform = value;

            else if (key == "arch")
                a.architecture = value;

            else if (key == "timestamp")
                a.timestamp =
                std::strtoull(
                    value.c_str(),
                    nullptr,
                    10);

            else if (key == "source")
                a.source_node_id = value;
        }



        if (a.hash.empty())
            return;

        std::string binary =
            base64_decode(encoded);

        std::filesystem::create_directories(
            "./museum");

        a.local_path =
            (std::filesystem::path("museum") / a.hash)
            .string();

        if (museum_has(a.hash)) {

            log("PACKAGE_ALREADY_EXISTS",
                a.hash);

            return;
        }

        std::ofstream out(
            a.local_path,
            std::ios::binary);

        if (!out.good()) {

            log("PACKAGE_SAVE_FAIL", a.hash);

            return;
        }

        out.write(
            binary.data(),
            binary.size());

        out.close();

        save_artifact(a);

        log("PACKAGE_SAVED", a.hash);
    }

    bool parse_hello_artifact(
        const std::string& payload,
        Artifact& a)
    {
        std::stringstream ss(payload);

        ss
            >> a.hash
            >> a.name
            >> a.size
            >> a.platform
            >> a.architecture
            >> a.timestamp
            >> a.source_node_id;

        return !a.hash.empty();
    }

    bool parse_hello_role(
        const std::string& payload,
        std::string& role)
    {
        std::stringstream ss(payload);

        std::string line;

        while (std::getline(ss, line))
        {
            if (line.rfind("ROLE ", 0) == 0)
            {
                role = line.substr(5);
                return true;
            }
        }

        return false;
    }

    std::unordered_map<
        std::string,
        std::chrono::steady_clock::time_point
    > hello_sent;
    std::unordered_map<std::string, std::string> hello_ack_targets;
    std::unordered_set<std::string> hello_acknowledged;
    std::mutex hello_sent_mutex;

    void send_artifact_interest(
        const Peer& p,
        const std::string& hash)
    {
        Packet pkt;

        pkt.id = generate_message_id();
        pkt.version = 2;

        pkt.from = identity.node_id;
        pkt.to = p.node_id;

        pkt.category = "CONTROL";
        pkt.type = "ARTIFACT_INTEREST";

        pkt.payload = hash;
        pkt.payload_size = pkt.payload.size();

        pkt.timestamp = (uint64_t)std::time(nullptr);

        pkt.ttl = 2;
        pkt.hops = 0;

        pkt.listen_port = transport.port;

        log("ARTIFACT_INTEREST node:", p.node_id +"hash:"+ hash);

  transport.reply_packet(p.node_id,pkt);

    //    transport.send_packet(p.ip,p.port,identity.node_id,pkt);

      
    }

    void alien_role_analyse(
        const Peer& peer,
        const std::string& role)
    {
        // A declared role is evidence, not proof. Promotion to peers.dat or
        // bootstrap.dat belongs to the active verification stage. A direct,
        // live declaration is nevertheless sufficient for choosing the
        // distributor URL placed into a seed card.
        remember_runtime_bootstrap(peer, role == "bootstrap");
    }

    void remember_runtime_bootstrap(const Peer& peer, bool advertises_bootstrap)
    {
        if (!peer_endpoint_valid(peer) || peer.node_id == identity.node_id) return;
        std::lock_guard<std::mutex> lock(runtime_bootstrap_mutex);
        if (!advertises_bootstrap) {
            runtime_bootstrap_candidates.erase(peer.node_id);
            return;
        }
        runtime_bootstrap_candidates[peer.node_id] = {
            peer,
            static_cast<std::uint64_t>(std::time(nullptr))
        };
    }

    bool is_honest_ip(const std::string& ip)
    {
        if (ip.rfind("10.", 0) == 0)
            return false;

        if (ip.rfind("192.168.", 0) == 0)
            return false;

        if (ip.rfind("127.", 0) == 0)
            return false;

        if (ip.rfind("169.254.", 0) == 0)
            return false;

        if (ip.rfind("172.", 0) == 0)
        {
            std::stringstream ss(ip);

            std::string a, b;

            std::getline(ss, a, '.');
            std::getline(ss, b, '.');

            int second = std::stoi(b);

            if (second >= 16 &&
                second <= 31)
            {
                return false;
            }
        }

        return true;
    }

    void write_slave_reject(
        const Peer& peer)
    {
        Peer fake = peer;

        fake.node_id =
            peer.node_id;

        update_soft_peer(
            fake,
            E_MEDIUM,
            13,
            peer.node_id);
        // 13 - РјР°СЂРєРµСЂ РѕС‚РєР°Р·Р° СЂРѕР»Рё РєРѕРЅС‚СЂР°РіРµРЅС‚РЅРѕР№ РЅРѕРґС‹ 
    }


public:

    void send_artifact_announce(const Artifact& a) {
        //    announce_artifact(a);
    }

    std::unordered_map<
        std::string,
        std::vector<std::string>
    > artifact_providers;

    std::vector<std::string> capabilities = {
    "chat",
    "relay",
    "artifact-store"
    };
    std::string node_id;
    Identity identity;
    RelayService relay;
    PunchTransport punch_transport;
    std::vector<Peer> peers;
    Transport transport;
    Discovery discovery{ 40150 };


    std::unordered_map<std::string, std::chrono::steady_clock::time_point> seen_messages;
    std::mutex seen_mutex;
    std::mutex route_mutex;

    std::unordered_map<std::string, PendingAck> pending_acks;
    TransactionQueue transaction_queue;
    std::unordered_set<std::string> pending_mail_acks;
    std::mutex ack_mutex;

    std::unordered_map<std::string, RouteEntry> routing_table;

    std::atomic<bool> bootstrap_mode{ false };
    std::atomic<bool> node_running{ false };
    std::atomic<bool> shutdown_done{ false };
    std::atomic<bool> force_auto_relay{ false };
    std::atomic<int> income{ 0 };
    std::thread retry_thread;
    std::thread refresh_thread;
    std::size_t refresh_bootstrap_cursor = 0;

    std::vector<Peer> runtime_bootstraps()
    {
        const auto now = static_cast<std::uint64_t>(std::time(nullptr));
        std::vector<std::pair<Peer, std::uint64_t>> fresh;
        {
            std::lock_guard<std::mutex> lock(runtime_bootstrap_mutex);
            for (auto it = runtime_bootstrap_candidates.begin();
                it != runtime_bootstrap_candidates.end();) {
                if (now >= it->second.second && now - it->second.second > 600) {
                    it = runtime_bootstrap_candidates.erase(it);
                }
                else {
                    fresh.push_back(it->second);
                    ++it;
                }
            }
        }
        std::sort(fresh.begin(), fresh.end(), [](const auto& left, const auto& right) {
            return left.second > right.second;
            });
        std::vector<Peer> result;
        result.reserve(fresh.size());
        for (const auto& item : fresh) result.push_back(item.first);
        return result;
    }

    std::unordered_map<std::string, std::pair<double, double>> geo_cache;
    std::mutex geo_mutex;

    uint64_t retry_delay_seconds(int retry_number) const
    {
        if (retry_number < 1) {
            retry_number = 1;
        }

        uint64_t delay = 10ull * (uint64_t)retry_number * (uint64_t)retry_number;
        return std::min<uint64_t>(delay, 3600);
    }

    Node(bool bootstrap_flag) : transport(0) {

        identity = load_or_create_identity();

        node_id = identity.node_id;
        relay.set_local_node_id(node_id);
        relay.set_packet_sender([this](Packet packet) {
            packet.id = generate_message_id();
            packet.from = identity.node_id;
            const bool relay_transport =
                packet.category == "RELAY" &&
                (packet.type == "RELAY_OPEN" ||
                 packet.type == "RELAY_OPEN_OK" ||
                 packet.type == "RELAY_OPEN_FAIL" ||
                 packet.type == "RELAY_DATA" ||
                 packet.type == "RELAY_UDP_DATA" ||
                 (packet.type == "RELAY_CLOSE" && !packet.session_id.empty()));
            // Consent uses normal routed TTL. Raw relay transport is strictly
            // one hop and RelayService has already assigned ttl=1.
            if (!relay_transport) {
                packet.ttl = 3;
            }
            packet.hops = 0;
            packet.listen_port = transport.port;
            if (relay_transport) route(packet, {});
            else submit_transaction(packet);
        });
        routes.set_self_node_id(node_id);

        bootstrap_mode = bootstrap_flag;

        identity.bootstrap_enabled = bootstrap_flag;

    }

    void start() {

        node_running = true;
        log("START", identity.node_id);

        std::vector<int> range = { 40127, 40128, 40129, 40130 };

        bool started = false;

        for (int p : range) {
            transport.port = p;

            if (transport.try_start_listener([this](Packet p) {
                on_receive(p);
                })) {
                std::cout << "[PORT] using " << p << std::endl;
                log("PORT", std::to_string(p));
                started = true;
                break;
            }
        }

        if (!started) {
            log("ERROR", "no_free_ports");
            std::cout << "No free ports!\n";
            exit(1);
        }

        const auto punch_rules = NetworkRules::load();
        force_auto_relay = punch_rules.force_relay;
        punch_transport.configure(punch_rules.punch_attempt_seconds, punch_rules.punch_keepalive_seconds);
        if (!punch_transport.start(identity.node_id, transport.port,
            [this](Packet packet) {
                if (node_running) on_receive(std::move(packet));
            },
            [this](const std::string& action, const std::string& detail) {
                log(action, detail);
            })) {
            log("PUNCH_UDP_FAILED", "port=" + std::to_string(transport.port));
        }

        load_peers();
        try_bootstrap();
        register_self_artifact();

        discovery.start_listener([this](Peer p) {
            if (p.node_id != this->node_id) {
                add_peer(p); // FIX
                send_hello(p);
            }
            });

        discovery.start_broadcast(identity.node_id, transport.port);


        retry_thread = std::thread([this]() {

            while (node_running) {

                for (int i = 0; i < 10 && node_running; ++i) {
                    std::this_thread::sleep_for(
                        std::chrono::milliseconds(100));
                }

                if (!node_running) {
                    break;
                }

                std::vector<std::pair<std::string, Packet>> retry_list;
                std::vector<std::string> drop_list;

                {
                    std::lock_guard<std::mutex> lock(ack_mutex);

                    const uint64_t now = (uint64_t)std::time(nullptr);

                    for (auto& [id, entry] : pending_acks) {

                        auto& pkt = entry.packet;
                        int& retries = entry.retries;

                        if (retries >= 20) {
                            drop_list.push_back(id);
                            continue;
                        }

                        const int next_retry = retries + 1;
                        const uint64_t delay = retry_delay_seconds(next_retry);

                        if (entry.last_attempt != 0 &&
                            now > entry.last_attempt &&
                            now - entry.last_attempt < delay)
                        {
                            continue;
                        }

                        retries = next_retry;
                        entry.last_attempt = now;

                        const bool durable_transaction = pkt.category == "DATA" || pkt.category == "MAIL" ||
                            pkt.category == "PACKAGE" || pkt.category == "RELAY";
                        if (!durable_transaction) {
                            retry_list.push_back({ id, pkt });
                        }
                    }

                    for (auto& id : drop_list) {
                        log("DROP", id);

                        auto pending_it = pending_acks.find(id);

                        if (pending_it != pending_acks.end() &&
                            pending_it->second.packet.category == "MAIL" &&
                            pending_it->second.packet.type == "MAIL_SEND")
                        {
                            MailMessage dropped_mail =
                                mail_from_json(
                                    pending_it->second.packet.payload);

                            if (!dropped_mail.id.empty()) {
                                pending_mail_acks.erase(dropped_mail.id);
                            }
                        }

                        pending_acks.erase(id);
                        hello_ack_targets.erase(id);
                    }
                }

                for (auto& r : retry_list) {

                    auto& id = r.first;
                    auto& pkt = r.second;

                    log("RETRY",
                        id);

                    if (!pkt.to.empty()) {
                        transport.deliver_to_node(pkt.to, pkt);
                    }
                    else {
                        route(pkt);
                    }
                }

                const auto transaction_now = static_cast<std::uint64_t>(std::time(nullptr));
                for (const auto& queued : transaction_queue.due(transaction_now)) {
                    {
                        std::lock_guard<std::mutex> lock(ack_mutex);
                        pending_acks[queued.packet.id] = { queued.packet, queued.attempts, transaction_now };
                    }
                    const bool delivered = reply_packet(queued.packet.to, queued.packet, queued.force_weak);
                    transaction_queue.mark_attempt(queued.packet.id);
                    if (!delivered) start_auto_route_recovery(queued.packet.to);
                }

            }

            });

        refresh_bootstrap_cursor = 0;
        refresh_thread = std::thread([this]() {
            auto next_bootstrap = static_cast<std::uint64_t>(std::time(nullptr));
            auto next_peers = next_bootstrap + 30;
            auto next_soft = next_bootstrap + 60;
            while (node_running) {
                std::this_thread::sleep_for(std::chrono::seconds(1));
                if (!node_running) break;
                const auto now = static_cast<std::uint64_t>(std::time(nullptr));
                if (bootstrap_mode) {
                    next_bootstrap = now + refresh_jitter(10);
                    next_peers = now + refresh_jitter(300);
                    next_soft = now + refresh_jitter(1800);
                    continue;
                }
                if (now >= next_bootstrap) {
                    refresh_bootstrap_presence();
                    next_bootstrap = static_cast<std::uint64_t>(std::time(nullptr)) + refresh_jitter(10);
                }
                if (!bootstrap_mode && now >= next_peers) {
                    refresh_hard_peers();
                    next_peers = static_cast<std::uint64_t>(std::time(nullptr)) + refresh_jitter(300);
                }
                if (!bootstrap_mode && now >= next_soft) {
                    refresh_soft_peers();
                    next_soft = static_cast<std::uint64_t>(std::time(nullptr)) + refresh_jitter(1800);
                }
            }
        });

    }

    bool submit_transaction(const Packet& packet, bool force_weak = false)
    {
        transaction_queue.enqueue(packet, force_weak);
        {
            std::lock_guard<std::mutex> lock(ack_mutex);
            pending_acks[packet.id] = { packet, 0, static_cast<std::uint64_t>(std::time(nullptr)) };
        }
        const bool delivered = reply_packet(packet.to, packet, force_weak);
        transaction_queue.mark_attempt(packet.id);
        if (!delivered) {
            log("AUTO_ROUTE_QUEUE", "id=" + packet.id + " target=" + packet.to);
            start_auto_route_recovery(packet.to);
        }
        return delivered;
    }

    void shutdown() {

        bool expected = false;

        if (!shutdown_done.compare_exchange_strong(expected, true)) {
            return;
        }

        node_running = false;
        bootstrap_mode = false;

        punch_transport.stop();
        transport.stop();
        relay.stop_socks5();
        relay.stop();
        discovery.stop();

        if (retry_thread.joinable()) {
            retry_thread.join();
        }
        if (refresh_thread.joinable()) {
            refresh_thread.join();
        }

        {
            std::lock_guard<std::mutex> lock(ack_mutex);
            pending_acks.clear();
            pending_mail_acks.clear();
            hello_ack_targets.clear();
        }

        {
            std::lock_guard<std::mutex> lock(probe_mutex);
            pending_probes.clear();
        }
        {
            std::lock_guard<std::mutex> lock(lookup_mutex);
            seen_lookups.clear();
            lookup_reverse_paths.clear();
            lookup_forward_paths.clear();
            lookup_results.clear();
            resolve_reverse_paths.clear();
            pending_resolve_routes.clear();
            punch_reverse_paths.clear();
            auto_relay_circuits.clear();
            auto_relay_by_peer.clear();
        }
        {
            std::lock_guard<std::mutex> lock(auto_recovery_mutex);
            auto_route_recoveries.clear();
        }

        save_all_peers();
        log("SHUTDOWN", "clean exit");
        std::cout << "[SHUTDOWN] clean exit\n";
    }

    void enable_bootstrap(int seconds) {

        bootstrap_mode = true;

        std::filesystem::create_directories("./museum");

        std::cout << "[BOOTSTRAP] ENABLED\n";

        log("BOOTSTRAP", "enabled");


        auto list = load_artifacts();

        for (auto& a : list) {

            // СѓР¶Рµ РІ museum
            if (a.local_path.find("museum/") == 0)
                continue;

            // СѓР¶Рµ СЃСѓС‰РµСЃС‚РІСѓРµС‚ РІ museum
            if (museum_has(a.hash)) {

                a.local_path = (std::filesystem::path("museum") / a.hash).string();

                save_artifact(a);

                continue;
            }

            // РєРѕРїРёСЂСѓРµРј
            if (copy_to_museum(a)) {

                a.local_path = (std::filesystem::path("museum") / a.hash).string();

                save_artifact(a);
            }
        }



        std::thread([this, seconds]() {

            std::this_thread::sleep_for(
                std::chrono::seconds(seconds));

            if (!node_running) {
                return;
            }

            bootstrap_mode = false;

            std::cout << "[BOOTSTRAP] DISABLED\n";

            log("BOOTSTRAP", "disabled");

            }).detach();
    }

    std::string start_lookup(const std::string& target_node_id, const std::string& purpose = "mail") {
        if (!peer_node_id_valid(target_node_id) || purpose.empty() || purpose.size() > 64)
            return {};
        cleanup_lookup_state();
        LookupRequest request;
        request.query_id = generate_message_id();
        request.origin_node_id = identity.node_id;
        request.target_node_id = target_node_id;
        request.purpose = purpose;
        request.forward_limit = static_cast<int>(NetworkRules::load().lookup_forward_limit);
        request.created_at = static_cast<std::uint64_t>(std::time(nullptr));
        {
            std::lock_guard<std::mutex> lock(lookup_mutex);
            seen_lookups[request.query_id] = request.created_at;
            lookup_results[request.query_id].clear();
        }
        auto local = local_lookup_responses(request);
        for (auto& response : local)
            response.received_via_node_id = identity.node_id;
        {
            std::lock_guard<std::mutex> lock(lookup_mutex);
            lookup_results[request.query_id] = local;
        }
        for (const auto& response : local) {
            log("LOOKUP_RESULT", "query=" + response.query_id + " target=" + response.target_node_id +
                " observer=" + response.observer_node_id + " received_via=" + response.received_via_node_id +
                " endpoint=" + response.ip + ":" +
                std::to_string(response.port) + " live=" + (response.live ? "1" : "0") +
                " last_seen=" + std::to_string(response.last_seen) + " source=" + response.source);
        }
        int sent = 0;
        for (const auto& entry : load_bootstrap()) {
            if (entry.node_id == identity.node_id) continue;
            if (send_lookup_request_to_peer({ entry.node_id, entry.ip, entry.port }, request)) ++sent;
        }
        log("LOOKUP_START", "query=" + request.query_id + " target=" + target_node_id +
            " purpose=" + purpose + " sent=" + std::to_string(sent) +
            " limit=" + std::to_string(request.forward_limit));
        return request.query_id;
    }

    std::string start_resolve(const std::string& target_node_id) {
        if (!peer_node_id_valid(target_node_id)) return {};
        cleanup_lookup_state();
        socket_t direct_socket = INVALID_SOCKET_FD;
        if (routes.find_runtime_socket(target_node_id, direct_socket)) {
            log("RESOLVE_DONE", "target=" + target_node_id + " level=runtime next_hop=" + target_node_id);
            if (NetworkRules::load().force_relay) start_auto_relay(target_node_id);
            return "resolved direct runtime route";
        }

        std::vector<LookupResponse> candidates;
        std::uint64_t newest = 0;
        {
            std::lock_guard<std::mutex> lock(lookup_mutex);
            for (const auto& item : lookup_results) {
                const auto seen = seen_lookups.find(item.first);
                if (seen == seen_lookups.end() || seen->second < newest) continue;
                const bool matches = std::any_of(item.second.begin(), item.second.end(), [&](const auto& response) {
                    return response.found && response.target_node_id == target_node_id;
                });
                if (matches) {
                    newest = seen->second;
                    candidates = item.second;
                }
            }
        }
        if (candidates.empty()) return "no fresh lookup; run lookup first";

        const auto rank = [](const LookupResponse& response) {
            if (response.live) return 1;
            if (response.source == "bootstrap") return 2;
            if (response.source == "peer") return 3;
            return 99;
        };
        std::vector<LookupResponse> usable;
        for (const auto& response : candidates) {
            if (!response.found || response.target_node_id != target_node_id || rank(response) == 99) continue;
            RouteRecord known_via;
            if (response.received_via_node_id == identity.node_id ||
                routes.find_node(response.received_via_node_id, known_via))
                usable.push_back(response);
        }
        std::sort(usable.begin(), usable.end(), [&](const auto& left, const auto& right) {
            const int left_rank = rank(left);
            const int right_rank = rank(right);
            return left_rank != right_rank ? left_rank < right_rank : left.last_seen > right.last_seen;
        });
        if (usable.empty()) {
            const LookupResponse* soft = nullptr;
            for (const auto& candidate : candidates)
                if (candidate.source == "soft" && (!soft || candidate.last_seen > soft->last_seen)) soft = &candidate;
            if (soft && peer_ip_valid(soft->ip) && soft->port > 0 && soft->port <= 65535) {
                Peer peer{ target_node_id, soft->ip, static_cast<std::uint16_t>(soft->port) };
                add_peer(peer);
                send_bootstrap_request(peer, "soft");
                log("RESOLVE_SOFT_CHECK", "target=" + target_node_id + " endpoint=" + soft->ip + ":" + std::to_string(soft->port));
                return "soft candidate check started; repeat lookup and resolve";
            }
            return "lookup has no usable route";
        }

        const auto selected = usable.front();
        const std::string level = selected.live ? "live-via" : selected.source;
        if (selected.received_via_node_id == identity.node_id) {
            update_route(target_node_id,
                { target_node_id, selected.ip, static_cast<std::uint16_t>(selected.port) }, 1);
            log("RESOLVE_DONE", "target=" + target_node_id + " level=" + level + " next_hop=" + target_node_id);
            if (NetworkRules::load().force_relay) start_auto_relay(target_node_id);
            return "resolved local " + level + " route";
        }

        ResolveRequest request;
        request.resolve_id = generate_message_id();
        request.query_id = selected.query_id;
        request.origin_node_id = identity.node_id;
        request.target_node_id = target_node_id;
        request.observer_node_id = selected.observer_node_id;
        request.ip = selected.ip;
        request.port = selected.port;
        request.source = selected.source;
        request.created_at = static_cast<std::uint64_t>(std::time(nullptr));
        RouteRecord via;
        if (!routes.find_node(selected.received_via_node_id, via)) return "selected next hop is no longer known";
        {
            std::lock_guard<std::mutex> lock(lookup_mutex);
            pending_resolve_routes[request.resolve_id] = { target_node_id, via.node_id, request.created_at + 300 };
        }
        if (!send_resolve_request({ via.node_id, via.ip, via.port }, request)) {
            std::lock_guard<std::mutex> lock(lookup_mutex);
            pending_resolve_routes.erase(request.resolve_id);
            return "resolve request send failed";
        }
        log("RESOLVE_START", "id=" + request.resolve_id + " query=" + request.query_id +
            " target=" + target_node_id + " level=" + level + " next_hop=" + via.node_id +
            " observer=" + selected.observer_node_id);
        return "resolve started: " + request.resolve_id;
    }

    std::string start_punch(const std::string& target_node_id) {
        if (!peer_node_id_valid(target_node_id) || target_node_id == identity.node_id) return {};
        cleanup_lookup_state();
        const auto punch_rules = NetworkRules::load();
        force_auto_relay = punch_rules.force_relay;
        punch_transport.configure(punch_rules.punch_attempt_seconds, punch_rules.punch_keepalive_seconds);
        if (punch_rules.force_relay) return start_auto_relay(target_node_id);
        if (punch_transport.has_direct(target_node_id)) return "punch already direct";

        RouteEntry selected;
        {
            std::lock_guard<std::mutex> lock(route_mutex);
            const auto found = routing_table.find(target_node_id);
            if (found == routing_table.end()) return "no resolved route; run lookup and resolve first";
            selected = found->second;
        }
        if (selected.next_hop.node_id == target_node_id)
            return "target already has a direct runtime route";

        PunchObservation observed;
        if (!punch_transport.discover(selected.next_hop, observed)) {
            log("PUNCH_DISCOVER_FAILED", "target=" + target_node_id + " representative=" + selected.next_hop.node_id);
            return start_auto_relay(target_node_id);
        }

        PunchRequest request;
        request.punch_id = generate_message_id();
        request.origin_node_id = identity.node_id;
        request.target_node_id = target_node_id;
        request.origin_ip = observed.ip;
        request.origin_port = observed.port;
        request.origin_ticket = observed.ticket;
        request.created_at = static_cast<std::uint64_t>(std::time(nullptr));
        if (!send_punch_control(selected.next_hop, target_node_id, "PUNCH_REQUEST", request.serialize()))
            return "punch request send failed";
        log("PUNCH_START", "id=" + request.punch_id + " target=" + target_node_id +
            " representative=" + selected.next_hop.node_id + " endpoint=" + observed.ip + ":" + std::to_string(observed.port));
        std::thread([this, target_node_id, seconds = punch_rules.punch_attempt_seconds]() {
            std::this_thread::sleep_for(std::chrono::seconds(seconds + 1));
            if (node_running && !punch_transport.has_direct(target_node_id)) {
                const auto result = start_auto_relay(target_node_id);
                log("PUNCH_FALLBACK_RELAY", "target=" + target_node_id + " " + result);
            }
            else if (node_running) flush_auto_relay_queue(target_node_id);
        }).detach();
        return "punch started: " + request.punch_id;
    }

    std::string start_auto_relay(const std::string& target_node_id) {
        if (!peer_node_id_valid(target_node_id) || target_node_id == identity.node_id) return {};
        force_auto_relay = NetworkRules::load().force_relay;
        {
            std::lock_guard<std::mutex> lock(lookup_mutex);
            const auto known = auto_relay_by_peer.find(target_node_id);
            if (known != auto_relay_by_peer.end()) {
                const auto circuit = auto_relay_circuits.find(known->second);
                if (circuit != auto_relay_circuits.end() && circuit->second.active)
                    return "relay circuit already active: " + circuit->second.circuit_id;
            }
        }
        Peer next;
        if (!find_punch_next_hop(target_node_id, {}, next)) return "resolved route is required for relay";
        AutoRelayOpen open{ generate_message_id(), identity.node_id, target_node_id,
            static_cast<std::uint64_t>(std::time(nullptr)) };
        AutoRelayCircuit circuit{ open.circuit_id, open.origin_node_id, open.target_node_id,
            {}, next.node_id, false, open.created_at };
        {
            std::lock_guard<std::mutex> lock(lookup_mutex);
            auto_relay_circuits[circuit.circuit_id] = circuit;
        }
        if (!send_auto_relay_hop(next.node_id, auto_relay_open, circuit, {}, "forward", 0)) {
            std::lock_guard<std::mutex> lock(lookup_mutex);
            auto_relay_circuits.erase(circuit.circuit_id);
            return "relay open send failed";
        }
        log("AUTO_RELAY_OPEN", "circuit=" + circuit.circuit_id + " target=" + target_node_id + " via=" + next.node_id);
        return "relay circuit opening: " + circuit.circuit_id;
    }

    void send(const std::string& to, const std::string& message) {



        Packet p;

        p.id = generate_message_id();
        p.version = 2;

        p.ttl = 5;
        p.hops = 0;

        p.from = identity.node_id;
        p.to = to;

        p.category = "DATA";
        p.type = "CHAT";

        std::string safe_payload(normalize_text_to_utf8(message));
        p.payload = safe_payload;

        p.payload_size = p.payload.size();

        p.listen_port = transport.port;

        p.timestamp = (uint64_t)std::time(nullptr);

        log("SEND", p.id + " -> " + to);
        log("MESSAGE_SENT", "to " + to + " " + safe_payload);

        submit_transaction(p);
    }

    bool send_mail(
        const std::string& to,
        const std::string& body,
        const std::vector<MailObject>& objects = {},
        const std::string& subject = "")
    {
        std::vector<MailObject> prepared_objects =
            prepare_mail_objects(objects);

        MailMessage mail = create_mail(
            identity.node_id,
            to,
            subject,
            normalize_text_to_utf8(body),
            prepared_objects,
            20);

        if (!save_to_outbox(mail)) {
            log("MAIL_OUTBOX_FAIL", mail.id + " -> " + to);
            return false;
        }

        mail.attempts++;
        mail.last_attempt = (uint64_t)std::time(nullptr);
        save_to_outbox(mail);

        Packet p = build_mail_send_packet(mail);

        log(
            "MAIL_TX",
            "mail_id=" + mail.id +
            " packet_id=" + p.id +
            " from=" + identity.node_id +
            " to=" + to +
            " attempts=" + std::to_string(mail.attempts));

        // Mail is durable by design. Never perform a potentially blocking
        // socket write on the GUI caller; the transaction worker sends it.
        if (!transaction_queue.enqueue(p)) {
            log("MAIL_QUEUE_FAIL", mail.id + " -> " + to);
            return false;
        }
        log("MAIL_QUEUED", mail.id + " -> " + to);

        {
            std::lock_guard<std::mutex> lock(ack_mutex);
            pending_mail_acks.insert(mail.id);
        }

        return true;
    }

    bool retry_mail(const std::string& id)
    {
        return retry_mail_by_id(id, true);
    }

    int retry_all_mail()
    {
        return retry_mail_outbox(true);
    }

    bool send_crypto_offer(const std::string& peer_id)
    {
        return send_crypto_offer_internal(peer_id);
    }

    bool send_crypto_block(const std::string& peer_id, std::uint64_t block_seconds)
    {
        return send_crypto_block_internal(peer_id, block_seconds);
    }


private:

    std::string safe_mail_filename(const std::string& name) const
    {
        std::string safe;

        for (unsigned char ch : name) {
            if (std::isalnum(ch) || ch == '.' || ch == '-' || ch == '_') {
                safe.push_back(static_cast<char>(ch));
            }
            else {
                safe.push_back('_');
            }
        }

        if (safe.empty()) {
            return "attachment.bin";
        }

        return safe;
    }

    std::vector<MailObject> prepare_mail_objects(
        const std::vector<MailObject>& objects)
    {
        std::vector<MailObject> prepared = objects;

        for (MailObject& object : prepared) {
            if (object.kind != "file" ||
                object.value.empty() ||
                object.encoding == "base64")
            {
                continue;
            }

            std::ifstream in(
                object.value,
                std::ios::binary | std::ios::ate);

            if (!in.good()) {
                continue;
            }

            const std::streamsize size = in.tellg();
            in.seekg(0, std::ios::beg);

            if (size < 0) {
                continue;
            }

            std::string bytes(static_cast<std::size_t>(size), '\0');

            if (!bytes.empty()) {
                in.read(bytes.data(), size);
            }

            object.size = static_cast<uint64_t>(bytes.size());

            if (object.name.empty()) {
                object.name =
                    std::filesystem::path(object.value).filename().string();
            }

            if (object.hash.empty()) {
                object.hash =
                    object.name + "_" + std::to_string(object.size);
            }

            object.value =
                base64_encode(
                    reinterpret_cast<const unsigned char*>(bytes.data()),
                    bytes.size());

            object.encoding = "base64";
        }

        return prepared;
    }

    bool materialize_mail_files(MailMessage& mail)
    {
        bool ok = true;
        std::filesystem::create_directories(
            std::filesystem::path("mail") / "files");

        for (MailObject& object : mail.attachments) {
            if (object.kind != "file" ||
                object.encoding != "base64" ||
                object.value.empty())
            {
                continue;
            }

            std::string bytes = base64_decode(object.value);
            std::string filename =
                safe_mail_filename(
                    object.name.empty()
                    ? object.hash
                    : object.name);

            std::filesystem::path target =
                std::filesystem::path("mail") /
                "files" /
                filename;

            if (std::filesystem::exists(target)) {
                target =
                    std::filesystem::path("mail") /
                    "files" /
                    (mail.id + "_" + filename);
            }

            std::ofstream out(
                target,
                std::ios::binary | std::ios::trunc);

            if (!out.good()) {
                ok = false;
                continue;
            }

            if (!bytes.empty()) {
                out.write(bytes.data(), bytes.size());
            }

            object.value = target.string();
            object.encoding = "local_path";
            object.size = static_cast<uint64_t>(bytes.size());
        }

        return ok;
    }

    Packet build_mail_send_packet(const MailMessage& mail) {
        Packet p;
        p.id = generate_message_id();
        p.version = 2;
        p.ttl = mail.ttl;
        p.hops = 0;
        p.from = identity.node_id;
        p.to = mail.to;
        p.category = "MAIL";
        p.type = "MAIL_SEND";
        p.payload = mail_to_json(mail);
        p.payload_size = p.payload.size();
        p.listen_port = transport.port;
        p.timestamp = (uint64_t)std::time(nullptr);

        return p;
    }

    bool retry_mail_by_id(const std::string& id, bool force) {
        constexpr int MAIL_MAX_ATTEMPTS = 20;

        const uint64_t now = (uint64_t)std::time(nullptr);
        std::vector<MailMessage> outbox = load_outbox();

        for (MailMessage& mail : outbox) {
            if (mail.id != id || mail.to.empty()) {
                continue;
            }

            {
                std::lock_guard<std::mutex> lock(ack_mutex);

                if (pending_mail_acks.count(mail.id)) {
                    continue;
                }
            }

            if (mail.attempts >= MAIL_MAX_ATTEMPTS) {
                log("MAIL_RETRY_LIMIT", mail.id + " attempts=" + std::to_string(mail.attempts));
                return false;
            }

            if (!force &&
                mail.last_attempt != 0 &&
                now > mail.last_attempt &&
                now - mail.last_attempt < retry_delay_seconds(mail.attempts + 1))
            {
                return false;
            }

            mail.attempts++;
            mail.last_attempt = now;

            if (!save_to_outbox(mail)) {
                log("MAIL_RETRY_SAVE_FAIL", mail.id);
                return false;
            }

            Packet p = build_mail_send_packet(mail);

            log(
                "MAIL_TX",
                "mail_id=" + mail.id +
                " packet_id=" + p.id +
                " from=" + identity.node_id +
                " to=" + mail.to +
                " attempts=" + std::to_string(mail.attempts));

            const bool delivered = submit_transaction(p);
            if (!delivered) {
                log("MAIL_RETRY_QUEUED", mail.id + " -> " + mail.to);
            }

            {
                std::lock_guard<std::mutex> lock(ack_mutex);
                pending_mail_acks.insert(mail.id);
            }

            return true;
        }

        return false;
    }

    int retry_mail_outbox(bool force = false) {
        int started = 0;
        std::vector<MailMessage> outbox = load_outbox();

        for (const MailMessage& mail : outbox) {
            if (retry_mail_by_id(mail.id, force)) {
                ++started;
            }
        }

        return started;
    }

    // =========================
    // KNOWLEDGE LAYER
    // =========================

    bool is_valid_peer_record(const Peer& p) const {
        return p.node_id != node_id && peer_endpoint_valid(p);
    }

    void observe_direct_peer(const Peer& p) {
        if (!is_valid_peer_record(p)) return;
        const auto now = static_cast<std::uint64_t>(std::time(nullptr));
        const std::string key = p.node_id + "|" + p.ip + "|" + std::to_string(p.port);
        {
            std::lock_guard<std::mutex> lock(direct_observation_mutex);
            const auto found = direct_observation_last.find(key);
            if (found != direct_observation_last.end() && found->second + 60 > now) return;
            direct_observation_last[key] = now;
        }
        {
            std::lock_guard<std::mutex> lock(knowledge_file_mutex);
            for (const auto& bootstrap : load_bootstrap())
                if (same_peer_endpoint({ bootstrap.node_id, bootstrap.ip, bootstrap.port }, p)) return;
            auto hard = load_hard_peer_records();
            const auto found = std::find_if(hard.begin(), hard.end(), [&](const auto& item) {
                return same_peer_endpoint(item.peer, p);
            });
            if (found != hard.end()) {
                found->last_seen_time = now;
                remember_peer_source(found->sources, p.node_id);
                save_hard_peer_records(std::move(hard));
                return;
            }
        }
        update_soft_peer(p, E_MEDIUM, 1, p.node_id);
    }

    void update_hard_peer(const Peer& p) {
        if (!is_valid_peer_record(p)) {
            return;
        }
        // Until stage 2, a direct observation keeps the peer operational but
        // does not promote it into persistent peers.dat.
        for (auto& peer : peers) {
            if (peer.node_id == p.node_id) {
                if (!same_peer_endpoint(peer, p)) {
                    update_soft_peer(p, E_MEDIUM, 1, p.node_id);
                }
                return;
            }
        }

        peers.push_back(p);
        update_soft_peer(p, E_MEDIUM, 1, p.node_id);
    }

    void update_soft_peer(
        const Peer& p,
        int evidence,
        int hops,
        const std::string& source_node_id = {},
        bool count_mention = false)
    {
        if (!is_valid_peer_record(p)) {
            return;
        }
        (void)hops;

        const auto now = static_cast<std::uint64_t>(std::time(nullptr));
        bool changed = false;

        {
            std::lock_guard<std::mutex> lock(knowledge_file_mutex);

            for (const auto& bootstrap : load_bootstrap()) {
                const Peer known{ bootstrap.node_id, bootstrap.ip, bootstrap.port };
                if (same_peer_endpoint(known, p)) return;
            }

            for (const auto& hard : load_hard_peer_records()) {
                if (same_peer_endpoint(hard.peer, p)) return;
            }

            auto records = load_soft_peer_records();
            auto existing = std::find_if(records.begin(), records.end(), [&](const SoftPeerRecord& record) {
                return same_peer_endpoint(record.peer, p);
            });

            if (existing == records.end()) {
                SoftPeerRecord record;
                record.peer = p;
                record.first_seen_time = now;
                record.last_seen_time = now;
                record.mentions = count_mention ? 1 : 0;
                remember_peer_source(record.sources, source_node_id);
                records.push_back(std::move(record));
            }
            else {
                existing->last_seen_time = now;
                if (count_mention) ++existing->mentions;
                remember_peer_source(existing->sources, source_node_id);
            }

            save_soft_peer_records(std::move(records));
            changed = true;
        }

        if (changed) log_peer_event(p.node_id, p.ip, p.port, evidence);
        routes.load_soft(load_soft_routes());
    }

    void update_bootstrap(
        const Peer& p)
    {
        std::ifstream in("bootstrap.dat");

        std::vector<std::string> lines;

        std::string line;

        bool found = false;

        while (std::getline(in, line))
        {
            std::stringstream ss(line);

            std::string nid;
            std::string endpoint;

            ss >> nid >> endpoint;

            if (nid == p.node_id)
            {
                std::stringstream nl;

                nl
                    << p.node_id
                    << " "
                    << p.ip
                    << ":"
                    << p.port;

                lines.push_back(nl.str());

                found = true;
            }
            else
            {
                lines.push_back(line);
            }
        }

        if (!found)
        {
            std::stringstream nl;

            nl
                << p.node_id
                << " "
                << p.ip
                << ":"
                << p.port;

            lines.push_back(nl.str());
        }

        std::ofstream out(
            "bootstrap.dat",
            std::ios::trunc);

        for (auto& l : lines)
        {
            out << l << "\n";
        }

        out.close();

        routes.load_bootstrap(load_bootstrap());
    }

    bool get_geo(const std::string& ip, double& lat, double& lon) {

        {
            std::lock_guard<std::mutex> lock(geo_mutex);
            if (geo_cache.count(ip)) {
                lat = geo_cache[ip].first;
                lon = geo_cache[ip].second;
                return true;
            }
        }

        // РёС‰РµРј РІ geo.dat
        std::ifstream in("geo.dat");
        std::string line;

        while (std::getline(in, line)) {
            std::stringstream ss(line);

            std::string ip2;
            double la, lo;
            uint64_t ts;

            ss >> ip2 >> la >> lo >> ts;

            if (ip2 == ip) {
                lat = la;
                lon = lo;

                std::lock_guard<std::mutex> lock(geo_mutex);
                geo_cache[ip] = { lat, lon };

                return true;
            }
        }

        // вќ— Р·РґРµСЃСЊ РґРѕР»Р¶РµРЅ Р±С‹С‚СЊ HTTP Р·Р°РїСЂРѕСЃ (РѕРїСѓСЃРєР°РµРј РїРѕРєР°)
        // РїРѕРєР° fallback вЂ” СЃС‡РёС‚Р°РµРј РЅРµРёР·РІРµСЃС‚РЅС‹Рј

        return false;
    }

    double geo_distance(double lat1, double lon1, double lat2, double lon2) {

        const double R = 6371000.0; // СЂР°РґРёСѓСЃ Р—РµРјР»Рё (РјРµС‚СЂС‹)

        double phi1 = lat1 * PI / 180.0;
        double phi2 = lat2 * PI / 180.0;
        double dphi = (lat2 - lat1) * PI / 180.0;
        double dlambda = (lon2 - lon1) * PI / 180.0;

        double a = sin(dphi / 2) * sin(dphi / 2) +
            cos(phi1) * cos(phi2) *
            sin(dlambda / 2) * sin(dlambda / 2);

        double c = 2 * atan2(sqrt(a), sqrt(1 - a));

        return R * c;
    }

    bool resolve_peer(const std::string& id, Peer& result) {

        const double y1 = 0.5;
        const double y2 = 0.5;

        const double T_SCALE = 100000.0;

        auto now_tp = std::chrono::system_clock::now();
        uint64_t now =
            (uint64_t)std::chrono::duration_cast<
            std::chrono::seconds>(
                now_tp.time_since_epoch()).count();

        double best_score = -1.0;
        bool found = false;

        auto calc_score = [&](int ev, uint64_t ts, int hops) {

            if (hops <= 0) hops = 1;

            double age_sec = (double)(now - ts);
            double t = age_sec / T_SCALE;

            double A = std::exp(-y1 * t) * (y2 / (hops * hops));

            return ev * A;
            };

        // HARD
        for (auto& p : peers) {

            if (p.node_id != id) continue;

            double score = calc_score(E_HARD, now, 1);

            if (score > best_score) {
                best_score = score;
                result = p;
                found = true;
            }
        }

        // SOFT
        for (const auto& record : load_soft_peer_records()) {
            if (record.peer.node_id != id) continue;
            const int evidence = static_cast<int>(std::min<std::uint64_t>(record.mentions, 1000));
            double score = calc_score(std::max(1, evidence), record.last_seen_time, 1);
            if (score > best_score) {
                best_score = score;
                result = record.peer;
                found = true;
            }
        }

        return found;
    }

    // =========================

    bool is_substantive_packet(const Packet& packet) const {
        return packet.category == "DATA" || packet.category == "MAIL" ||
            packet.category == "PACKAGE" || packet.category == "RELAY";
    }

    bool reply_packet(const std::string& target_node_id, const Packet& packet, bool force_weak = false) {
        const bool forced = force_auto_relay && is_substantive_packet(packet);
        if (!forced && transport.reply_packet(target_node_id, packet, force_weak)) return true;
        if (!forced && punch_transport.try_send(target_node_id, packet, force_weak)) {
            log("PUNCH_DATA_TX", "peer=" + target_node_id + " id=" + packet.id);
            return true;
        }
        if (try_send_auto_relay(target_node_id, packet, force_weak)) return true;
        if (forced) return false;
        return transport.reply_packet(target_node_id, packet, force_weak);
    }

    void send_ack(const Packet& original, const Peer& sender) {

        Packet ack;
        ack.id = generate_message_id();
        ack.ttl = 3;
        ack.from = identity.node_id;
        ack.to = original.from;
        ack.category = "CONTROL";
        ack.type = "ACK";
        ack.payload = original.id;
        ack.timestamp = (uint64_t)std::time(nullptr);
        ack.payload_size = ack.payload.size();
        ack.listen_port = transport.port;

        log("ACK_SEND", original.id + " -> " + original.from);

    const bool discovery_ack =
        original.category == "CONTROL" &&
        (original.type == "BOOTSTRAP_REQUEST" ||
            original.type == "BOOTSTRAP_RESPONSE" ||
            original.type == "HELLO" ||
            original.type == "ACK");

    reply_packet(original.from, ack, discovery_ack);

      //
      // 
   //    transport.send_packet(sender.ip,sender.port,identity.node_id,ack);


    }

    bool send_crypto_offer_internal(const std::string& peer_id)
    {
        const auto peer = CryptoState::instance().peer_state(peer_id);
        if (!crypto_valid_node_id(peer.peer_id) || peer.pending_word_hash.empty()) {
            return false;
        }

        Packet pkt;
        pkt.id = generate_message_id();
        pkt.version = 2;
        pkt.ttl = 2;
        pkt.hops = 0;
        pkt.from = identity.node_id;
        pkt.to = peer.peer_id;
        pkt.category = "CONTROL";
        pkt.type = "CRYPTO_OFFER";
        pkt.payload = "offer:" + peer.pending_word_hash + "\n";
        pkt.payload_size = pkt.payload.size();
        pkt.listen_port = transport.port;
        pkt.timestamp = (uint64_t)std::time(nullptr);
        return reply_packet(peer.peer_id, pkt, true);
    }

    bool send_crypto_block_internal(const std::string& peer_id, std::uint64_t block_seconds)
    {
        if (!crypto_valid_node_id(peer_id) || block_seconds == 0) {
            return false;
        }

        Packet pkt;
        pkt.id = generate_message_id();
        pkt.version = 2;
        pkt.ttl = 2;
        pkt.hops = 0;
        pkt.from = identity.node_id;
        pkt.to = peer_id;
        pkt.category = "CONTROL";
        pkt.type = "CRYPTO_BLOCK";
        pkt.payload = "seconds:" + std::to_string(block_seconds) + "\n";
        pkt.payload_size = pkt.payload.size();
        pkt.listen_port = transport.port;
        pkt.timestamp = (uint64_t)std::time(nullptr);
        return reply_packet(peer_id, pkt, true);
    }

    void send_peers(const Peer& p) {

        std::stringstream ss;

        for (const auto& stored : load_hard_peer_records()) {
            ss << stored.peer.node_id << " "
                << stored.peer.ip << " "
                << stored.peer.port << "\n";
        }

        Packet pkt;
        pkt.id = generate_message_id();
        pkt.ttl = 2;
        pkt.from = identity.node_id;
        pkt.to = p.node_id;
        pkt.category = "ROUTING";
        pkt.type = "PEERS";
        pkt.payload = ss.str();
        pkt.timestamp = (uint64_t)std::time(nullptr);
        pkt.payload_size = pkt.payload.size();
        pkt.listen_port = transport.port;

        log("SEND_PEERS", p.node_id);
    reply_packet(p.node_id, pkt);
      //  transport.send_packet(p.ip, p.port, identity.node_id, pkt);
    }

    void handle_peers_payload(
        const std::string& payload,
        const std::string& source_node_id)
    {
        if (!peer_node_id_valid(source_node_id)) return;

        std::string normalized = payload;
        std::size_t escaped_newline = 0;
        while ((escaped_newline = normalized.find("\\n", escaped_newline)) != std::string::npos) {
            normalized.replace(escaped_newline, 2, "\n");
            ++escaped_newline;
        }

        std::stringstream input(normalized);
        std::string line;
        std::unordered_set<std::string> seen_endpoints;
        std::lock_guard<std::mutex> lock(knowledge_file_mutex);
        const auto bootstraps = load_bootstrap();
        auto hard = load_hard_peer_records();
        auto soft = load_soft_peer_records();
        const auto now = static_cast<std::uint64_t>(std::time(nullptr));
        bool changed = false;
        bool hard_changed = false;

        while (std::getline(input, line)) {
            if (line.empty() || line.rfind("capabilities=", 0) == 0) continue;

            std::stringstream fields(line);
            Peer peer;
            std::string extra;
            if (!(fields >> peer.node_id >> peer.ip >> peer.port) || fields >> extra) continue;
            if (!peer_endpoint_valid(peer) || peer.node_id == node_id) continue;

            const std::string key = peer.node_id + "\n" + peer.ip + "\n" + std::to_string(peer.port);
            if (!seen_endpoints.insert(key).second) continue;
            const bool bootstrap_reserved = std::any_of(bootstraps.begin(), bootstraps.end(), [&](const auto& item) {
                return item.node_id == peer.node_id && item.ip == peer.ip && item.port == peer.port;
            });
            if (bootstrap_reserved) continue;
            const auto hard_found = std::find_if(hard.begin(), hard.end(), [&](const auto& item) {
                return same_peer_endpoint(item.peer, peer);
            });
            if (hard_found != hard.end()) {
                const auto before = hard_found->sources;
                remember_peer_source(hard_found->sources, source_node_id);
                hard_changed = hard_changed || before != hard_found->sources;
                continue;
            }
            const auto found = std::find_if(soft.begin(), soft.end(), [&](const auto& item) {
                return same_peer_endpoint(item.peer, peer);
            });
            if (found == soft.end()) {
                SoftPeerRecord record;
                record.peer = peer;
                record.first_seen_time = now;
                record.last_seen_time = now;
                record.mentions = 1;
                remember_peer_source(record.sources, source_node_id);
                soft.push_back(std::move(record));
            }
            else {
                found->last_seen_time = now;
                ++found->mentions;
                remember_peer_source(found->sources, source_node_id);
            }
            changed = true;
        }
        if (changed) save_soft_peer_records(std::move(soft));
        if (hard_changed) save_hard_peer_records(std::move(hard));
        routes.load_soft(load_soft_routes());
    }

    void cleanup_lookup_state() {
        const auto now = static_cast<std::uint64_t>(std::time(nullptr));
        std::lock_guard<std::mutex> lock(lookup_mutex);
        for (auto it = seen_lookups.begin(); it != seen_lookups.end();) {
            if (it->second + 300 < now) {
                lookup_results.erase(it->first);
                it = seen_lookups.erase(it);
            }
            else ++it;
        }
        for (auto it = lookup_reverse_paths.begin(); it != lookup_reverse_paths.end();) {
            if (it->second.expires_at < now) it = lookup_reverse_paths.erase(it); else ++it;
        }
        for (auto it = lookup_forward_paths.begin(); it != lookup_forward_paths.end();) {
            if (it->second.expires_at < now) it = lookup_forward_paths.erase(it); else ++it;
        }
        for (auto it = resolve_reverse_paths.begin(); it != resolve_reverse_paths.end();) {
            if (it->second.expires_at < now) it = resolve_reverse_paths.erase(it); else ++it;
        }
        for (auto it = pending_resolve_routes.begin(); it != pending_resolve_routes.end();) {
            if (it->second.expires_at < now) it = pending_resolve_routes.erase(it); else ++it;
        }
        for (auto it = punch_reverse_paths.begin(); it != punch_reverse_paths.end();) {
            if (it->second.expires_at < now) it = punch_reverse_paths.erase(it); else ++it;
        }
        for (auto it = auto_relay_circuits.begin(); it != auto_relay_circuits.end();) {
            if (it->second.last_used + 600 < now) {
                auto_relay_by_peer.erase(it->second.origin_node_id);
                auto_relay_by_peer.erase(it->second.target_node_id);
                it = auto_relay_circuits.erase(it);
            } else ++it;
        }
    }

    std::vector<LookupResponse> local_lookup_responses(const LookupRequest& request) {
        std::vector<LookupResponse> result;
        const auto add = [&](const std::string& ip, int port, std::uint64_t last_seen,
            bool live, const std::string& source) {
            if (!peer_ip_valid(ip) || port <= 0 || port > 65535) return;
            const bool duplicate = std::any_of(result.begin(), result.end(), [&](const auto& item) {
                return item.ip == ip && item.port == port && item.source == source;
            });
            if (duplicate) return;
            LookupResponse response;
            response.query_id = request.query_id;
            response.origin_node_id = request.origin_node_id;
            response.target_node_id = request.target_node_id;
            response.observer_node_id = identity.node_id;
            response.found = true;
            response.ip = ip;
            response.port = port;
            response.last_seen = last_seen;
            response.live = live;
            response.source = source;
            result.push_back(std::move(response));
        };

        RouteRecord runtime;
        if (routes.find_runtime_route(request.target_node_id, runtime))
            add(runtime.ip, runtime.port, static_cast<std::uint64_t>(std::time(nullptr)), true, "runtime");
        for (const auto& entry : load_bootstrap())
            if (entry.node_id == request.target_node_id) add(entry.ip, entry.port, 0, false, "bootstrap");
        for (const auto& entry : load_hard_peer_records())
            if (entry.peer.node_id == request.target_node_id)
                add(entry.peer.ip, entry.peer.port, entry.last_seen_time, false, "peer");
        for (const auto& entry : load_soft_peer_records())
            if (entry.peer.node_id == request.target_node_id)
                add(entry.peer.ip, entry.peer.port, entry.last_seen_time, false, "soft");
        return result;
    }

    bool send_lookup_request_to_peer(const Peer& peer, const LookupRequest& request) {
        if (!peer_endpoint_valid(peer) || peer.node_id == identity.node_id) return false;
        Packet packet;
        packet.id = generate_message_id();
        packet.version = 2;
        packet.from = identity.node_id;
        packet.to = peer.node_id;
        packet.category = "ROUTING";
        packet.type = "LOOKUP_REQUEST";
        packet.timestamp = static_cast<std::uint64_t>(std::time(nullptr));
        packet.ttl = 2;
        packet.hops = 0;
        packet.listen_port = transport.port;
        packet.payload = request.serialize();
        packet.payload_size = packet.payload.size();
        if (transport.reply_packet(peer.node_id, packet, true)) return true;
        return transport.send_packet(peer.ip, peer.port, identity.node_id, packet, true);
    }

    bool send_lookup_response(const std::string& next_hop, const LookupResponse& response) {
        Packet packet;
        packet.id = generate_message_id();
        packet.version = 2;
        packet.from = identity.node_id;
        packet.to = next_hop;
        packet.category = "ROUTING";
        packet.type = "LOOKUP_RESPONSE";
        packet.timestamp = static_cast<std::uint64_t>(std::time(nullptr));
        packet.ttl = 2;
        packet.hops = 0;
        packet.listen_port = transport.port;
        packet.payload = response.serialize();
        packet.payload_size = packet.payload.size();
        return transport.reply_packet(next_hop, packet, true);
    }

    bool send_resolve_request(const Peer& next_hop, const ResolveRequest& request) {
        Packet packet;
        packet.id = generate_message_id();
        packet.version = 2;
        packet.from = identity.node_id;
        packet.to = next_hop.node_id;
        packet.category = "ROUTING";
        packet.type = "RESOLVE_REQUEST";
        packet.timestamp = static_cast<std::uint64_t>(std::time(nullptr));
        packet.ttl = 2;
        packet.hops = 0;
        packet.listen_port = transport.port;
        packet.payload = request.serialize();
        packet.payload_size = packet.payload.size();
        if (transport.reply_packet(next_hop.node_id, packet, true)) return true;
        return transport.send_packet(next_hop.ip, next_hop.port, identity.node_id, packet, true);
    }

    bool send_resolve_response(const std::string& next_hop, const ResolveResponse& response) {
        Packet packet;
        packet.id = generate_message_id();
        packet.version = 2;
        packet.from = identity.node_id;
        packet.to = next_hop;
        packet.category = "ROUTING";
        packet.type = "RESOLVE_RESPONSE";
        packet.timestamp = static_cast<std::uint64_t>(std::time(nullptr));
        packet.ttl = 2;
        packet.hops = 0;
        packet.listen_port = transport.port;
        packet.payload = response.serialize();
        packet.payload_size = packet.payload.size();
        return transport.reply_packet(next_hop, packet, true);
    }

    bool send_punch_control(const Peer& next_hop, const std::string& final_target,
        const std::string& type, const std::string& payload) {
        if (!peer_endpoint_valid(next_hop)) return false;
        Packet packet;
        packet.id = generate_message_id();
        packet.version = 2;
        packet.from = identity.node_id;
        packet.to = final_target;
        packet.category = "ROUTING";
        packet.type = type;
        packet.timestamp = static_cast<std::uint64_t>(std::time(nullptr));
        packet.ttl = 2;
        packet.hops = 0;
        packet.listen_port = transport.port;
        packet.payload = payload;
        packet.payload_size = packet.payload.size();
        if (transport.reply_packet(next_hop.node_id, packet, true)) return true;
        return transport.send_packet(next_hop.ip, next_hop.port, identity.node_id, packet, true);
    }

    bool find_punch_next_hop(const std::string& target_node_id,
        const std::string& excluded_node_id, Peer& result) {
        {
            std::lock_guard<std::mutex> lock(route_mutex);
            const auto found = routing_table.find(target_node_id);
            if (found != routing_table.end() && found->second.next_hop.node_id != excluded_node_id &&
                peer_endpoint_valid(found->second.next_hop)) {
                result = found->second.next_hop;
                return true;
            }
        }
        RouteRecord route;
        if (routes.find_runtime_route(target_node_id, route) && route.node_id != excluded_node_id) {
            result = { route.node_id, route.ip, route.port };
            return peer_endpoint_valid(result);
        }
        if (routes.find_node(target_node_id, route) && route.node_id != excluded_node_id) {
            result = { route.node_id, route.ip, route.port };
            return peer_endpoint_valid(result);
        }
        return false;
    }

    void handle_punch_request(const Packet& packet, const Peer& sender) {
        PunchRequest request;
        const auto now = static_cast<std::uint64_t>(std::time(nullptr));
        if (!parse_punch_request(packet.payload, request) || request.created_at + 30 < now ||
            request.created_at > now + 10) {
            log("PUNCH_REJECT", "request from=" + packet.from);
            return;
        }
        if (packet.from == request.origin_node_id &&
            !punch_transport.validate_ticket(request.origin_ticket, request.origin_node_id,
                request.origin_ip, request.origin_port)) {
            log("PUNCH_REJECT", "invalid origin ticket id=" + request.punch_id);
            return;
        }
        {
            std::lock_guard<std::mutex> lock(lookup_mutex);
            punch_reverse_paths[request.punch_id] = { sender.node_id, now + 60 };
        }

        if (request.target_node_id == identity.node_id) {
            const auto rules = NetworkRules::load();
            punch_transport.configure(rules.punch_attempt_seconds, rules.punch_keepalive_seconds);
            PunchObservation observed;
            if (!punch_transport.discover(sender, observed)) {
                log("PUNCH_DISCOVER_FAILED", "id=" + request.punch_id + " representative=" + sender.node_id);
                return;
            }
            punch_transport.prepare(request.punch_id, request.origin_node_id,
                request.origin_ip, request.origin_port);
            PunchReady ready;
            ready.punch_id = request.punch_id;
            ready.origin_node_id = request.origin_node_id;
            ready.target_node_id = request.target_node_id;
            ready.target_ip = observed.ip;
            ready.target_port = observed.port;
            ready.target_ticket = observed.ticket;
            ready.created_at = now;
            if (send_punch_control(sender, request.origin_node_id, "PUNCH_READY", ready.serialize()))
                log("PUNCH_READY", "id=" + request.punch_id + " to=" + sender.node_id);
            return;
        }

        Peer next;
        if (!find_punch_next_hop(request.target_node_id, sender.node_id, next) ||
            !send_punch_control(next, request.target_node_id, "PUNCH_REQUEST", request.serialize())) {
            log("PUNCH_FORWARD_FAILED", "id=" + request.punch_id + " target=" + request.target_node_id);
            return;
        }
        log("PUNCH_FORWARD", "id=" + request.punch_id + " to=" + next.node_id);
    }

    void handle_punch_ready(const Packet& packet, const Peer& sender) {
        PunchReady ready;
        const auto now = static_cast<std::uint64_t>(std::time(nullptr));
        if (!parse_punch_ready(packet.payload, ready) || ready.created_at + 30 < now ||
            ready.created_at > now + 10) {
            log("PUNCH_REJECT", "ready from=" + packet.from);
            return;
        }
        if (packet.from == ready.target_node_id &&
            !punch_transport.validate_ticket(ready.target_ticket, ready.target_node_id,
                ready.target_ip, ready.target_port)) {
            log("PUNCH_REJECT", "invalid target ticket id=" + ready.punch_id);
            return;
        }
        if (ready.origin_node_id == identity.node_id) {
            const auto rules = NetworkRules::load();
            punch_transport.configure(rules.punch_attempt_seconds, rules.punch_keepalive_seconds);
            punch_transport.prepare(ready.punch_id, ready.target_node_id, ready.target_ip, ready.target_port);
            log("PUNCH_READY_RX", "id=" + ready.punch_id + " target=" + ready.target_node_id);
            return;
        }

        PunchReversePath reverse;
        {
            std::lock_guard<std::mutex> lock(lookup_mutex);
            const auto found = punch_reverse_paths.find(ready.punch_id);
            if (found == punch_reverse_paths.end() || found->second.expires_at < now) {
                log("PUNCH_REVERSE_MISS", "id=" + ready.punch_id);
                return;
            }
            reverse = found->second;
        }
        RouteRecord route;
        if (!routes.find_node(reverse.previous_hop_node_id, route)) {
            log("PUNCH_REVERSE_MISS", "id=" + ready.punch_id + " peer=" + reverse.previous_hop_node_id);
            return;
        }
        Peer previous{ route.node_id, route.ip, route.port };
        if (send_punch_control(previous, ready.origin_node_id, "PUNCH_READY", ready.serialize()))
            log("PUNCH_READY_FORWARD", "id=" + ready.punch_id + " to=" + previous.node_id);
    }

    bool send_auto_relay_hop(const std::string& next_hop, const std::string& type,
        const AutoRelayCircuit& circuit, const std::string& data,
        const std::string& direction, int hop_count) {
        if (!peer_node_id_valid(next_hop) || hop_count < 0 || hop_count > 8) return false;
        Packet packet;
        packet.id = generate_message_id(); packet.version = 2;
        packet.from = identity.node_id; packet.to = next_hop;
        packet.category = "ROUTING"; packet.type = type;
        packet.timestamp = static_cast<std::uint64_t>(std::time(nullptr));
        packet.ttl = 2; packet.hops = 0; packet.listen_port = transport.port;
        packet.relay_id = circuit.circuit_id; packet.client_node_id = circuit.origin_node_id;
        packet.exit_node_id = circuit.target_node_id; packet.direction = direction;
        packet.hop_count = hop_count; packet.payload = data;
        AutoRelayOpen open{ circuit.circuit_id, circuit.origin_node_id, circuit.target_node_id, packet.timestamp };
        packet.reason = open.serialize(); packet.payload_size = packet.payload.size();
        return transport.reply_packet(next_hop, packet, true);
    }

    bool try_send_auto_relay(const std::string& peer_node_id, const Packet& packet, bool force_weak = false) {
        AutoRelayCircuit circuit;
        {
            std::lock_guard<std::mutex> lock(lookup_mutex);
            const auto route = auto_relay_by_peer.find(peer_node_id);
            if (route == auto_relay_by_peer.end()) return false;
            const auto found = auto_relay_circuits.find(route->second);
            if (found == auto_relay_circuits.end() || !found->second.active) return false;
            circuit = found->second;
        }
        const bool forward = circuit.origin_node_id == identity.node_id;
        const auto& next = forward ? circuit.next_hop_node_id : circuit.previous_hop_node_id;
        if (!peer_node_id_valid(next)) return false;
        const Packet encrypted = force_weak ? crypto_wrap_packet_force_weak(packet) : crypto_wrap_packet(packet);
        const std::string wire = serialize(encrypted);
        const std::string data = base64_encode(reinterpret_cast<const unsigned char*>(wire.data()), wire.size());
        if (!send_auto_relay_hop(next, auto_relay_data, circuit, data, forward ? "forward" : "reverse", 0)) return false;
        {
            std::lock_guard<std::mutex> lock(lookup_mutex);
            const auto found = auto_relay_circuits.find(circuit.circuit_id);
            if (found != auto_relay_circuits.end()) found->second.last_used = static_cast<std::uint64_t>(std::time(nullptr));
        }
        log("AUTO_RELAY_DATA_TX", "circuit=" + circuit.circuit_id + " peer=" + peer_node_id + " id=" + packet.id);
        return true;
    }

    void flush_auto_relay_queue(const std::string& peer_node_id) {
        std::vector<Packet> queued;
        for (const auto& item : transaction_queue.for_target(peer_node_id)) queued.push_back(item.packet);
        for (const auto& packet : queued) {
            reply_packet(peer_node_id, packet);
            transaction_queue.mark_attempt(packet.id);
        }
        if (!queued.empty()) log("AUTO_ROUTE_FLUSH", "peer=" + peer_node_id + " count=" + std::to_string(queued.size()));
    }

    void start_auto_route_recovery(const std::string& target_node_id) {
        if (!peer_node_id_valid(target_node_id) || target_node_id == identity.node_id) return;
        {
            std::lock_guard<std::mutex> lock(auto_recovery_mutex);
            if (!auto_route_recoveries.insert(target_node_id).second) return;
        }
        std::thread([this, target_node_id]() {
            try {
                const auto rules = NetworkRules::load();
                start_lookup(target_node_id, "automatic-delivery");
                const auto wait_seconds = std::min<std::uint64_t>(30,
                    std::max<std::uint64_t>(2, rules.probe_timeout_seconds + rules.lookup_forward_limit * 2));
                for (std::uint64_t i = 0; i < wait_seconds && node_running; ++i)
                    std::this_thread::sleep_for(std::chrono::seconds(1));
                if (node_running) start_resolve(target_node_id);
            } catch (...) { log("AUTO_ROUTE_RECOVERY_FAIL", "target=" + target_node_id); }
            std::lock_guard<std::mutex> lock(auto_recovery_mutex);
            auto_route_recoveries.erase(target_node_id);
        }).detach();
        log("AUTO_ROUTE_RECOVERY", "target=" + target_node_id);
    }

    void handle_auto_relay(const Packet& packet, const Peer& sender) {
        AutoRelayOpen open;
        const auto now = static_cast<std::uint64_t>(std::time(nullptr));
        if (!parse_auto_relay_open(packet.reason, open) || open.created_at + 600 < now ||
            open.created_at > now + 30 || packet.hop_count < 0 || packet.hop_count > 8 ||
            packet.relay_id != open.circuit_id || packet.client_node_id != open.origin_node_id ||
            packet.exit_node_id != open.target_node_id) {
            log("AUTO_RELAY_REJECT", "from=" + packet.from);
            return;
        }

        if (packet.type == auto_relay_open) {
            if (open.target_node_id == identity.node_id) {
                AutoRelayCircuit edge{ open.circuit_id, open.origin_node_id, open.target_node_id,
                    sender.node_id, {}, true, now };
                {
                    std::lock_guard<std::mutex> lock(lookup_mutex);
                    auto_relay_circuits[edge.circuit_id] = edge;
                    auto_relay_by_peer[edge.origin_node_id] = edge.circuit_id;
                }
                send_auto_relay_hop(sender.node_id, auto_relay_open_ok, edge, {}, "reverse", packet.hop_count);
                log("AUTO_RELAY_EDGE", "circuit=" + edge.circuit_id + " origin=" + edge.origin_node_id);
                return;
            }
            Peer next;
            if (!find_punch_next_hop(open.target_node_id, sender.node_id, next)) {
                log("AUTO_RELAY_OPEN_FAIL", "circuit=" + open.circuit_id + " target=" + open.target_node_id);
                return;
            }
            AutoRelayCircuit transit{ open.circuit_id, open.origin_node_id, open.target_node_id,
                sender.node_id, next.node_id, false, now };
            {
                std::lock_guard<std::mutex> lock(lookup_mutex);
                auto_relay_circuits[transit.circuit_id] = transit;
            }
            send_auto_relay_hop(next.node_id, auto_relay_open, transit, {}, "forward", packet.hop_count + 1);
            return;
        }

        AutoRelayCircuit circuit;
        {
            std::lock_guard<std::mutex> lock(lookup_mutex);
            const auto found = auto_relay_circuits.find(open.circuit_id);
            if (found == auto_relay_circuits.end()) return;
            found->second.last_used = now; circuit = found->second;
        }
        if (packet.type == auto_relay_open_ok) {
            if (sender.node_id != circuit.next_hop_node_id) return;
            if (circuit.origin_node_id == identity.node_id) {
                {
                    std::lock_guard<std::mutex> lock(lookup_mutex);
                    auto_relay_circuits[circuit.circuit_id].active = true;
                    auto_relay_by_peer[circuit.target_node_id] = circuit.circuit_id;
                }
                log("AUTO_RELAY_ACTIVE", "circuit=" + circuit.circuit_id + " target=" + circuit.target_node_id);
                flush_auto_relay_queue(circuit.target_node_id);
            } else if (peer_node_id_valid(circuit.previous_hop_node_id)) {
                {
                    std::lock_guard<std::mutex> lock(lookup_mutex);
                    auto_relay_circuits[circuit.circuit_id].active = true;
                }
                send_auto_relay_hop(circuit.previous_hop_node_id, auto_relay_open_ok, circuit, {}, "reverse", packet.hop_count + 1);
            }
            return;
        }
        if (packet.type == auto_relay_close) {
            const auto onward = sender.node_id == circuit.previous_hop_node_id
                ? circuit.next_hop_node_id : circuit.previous_hop_node_id;
            {
                std::lock_guard<std::mutex> lock(lookup_mutex);
                auto_relay_circuits.erase(circuit.circuit_id);
                auto_relay_by_peer.erase(circuit.origin_node_id); auto_relay_by_peer.erase(circuit.target_node_id);
            }
            if (peer_node_id_valid(onward)) send_auto_relay_hop(onward, auto_relay_close, circuit, {}, packet.direction, packet.hop_count + 1);
            return;
        }
        if (packet.type != auto_relay_data || !circuit.active || packet.payload.empty()) return;
        const bool forward = packet.direction == "forward";
        const auto expected = forward ? circuit.previous_hop_node_id : circuit.next_hop_node_id;
        if (sender.node_id != expected) return;
        const auto terminal = forward ? circuit.target_node_id : circuit.origin_node_id;
        if (terminal == identity.node_id) {
            try {
                CryptoUnwrapResult result = crypto_unwrap_packet_ex(deserialize(base64_decode(packet.payload)));
                const auto expected_from = forward ? circuit.origin_node_id : circuit.target_node_id;
                if (result.recovery_required || result.packet.from != expected_from || result.packet.to != identity.node_id) return;
                result.packet.from_ip.clear(); result.packet.from_port = 0; result.packet.listen_port = 0;
                result.packet.hops = std::max(1, packet.hop_count + 1);
                on_receive(std::move(result.packet));
            } catch (...) { log("AUTO_RELAY_REJECT", "payload circuit=" + circuit.circuit_id); }
            return;
        }
        const auto onward = forward ? circuit.next_hop_node_id : circuit.previous_hop_node_id;
        if (peer_node_id_valid(onward))
            send_auto_relay_hop(onward, auto_relay_data, circuit, packet.payload, packet.direction, packet.hop_count + 1);
    }

    void handle_lookup_request(const Packet& packet, const Peer& sender) {
        LookupRequest request;
        const auto now = static_cast<std::uint64_t>(std::time(nullptr));
        if (!parse_lookup_request(packet.payload, request) || request.forwarded > request.forward_limit ||
            request.created_at < now - 300 || request.created_at > now + 60) {
            log("LOOKUP_REJECT", "from=" + packet.from);
            return;
        }
        cleanup_lookup_state();
        {
            std::lock_guard<std::mutex> lock(lookup_mutex);
            if (!seen_lookups.emplace(request.query_id, static_cast<std::uint64_t>(std::time(nullptr))).second) {
                log("LOOKUP_DUP", "query=" + request.query_id + " from=" + packet.from);
                return;
            }
            lookup_reverse_paths[request.query_id] = {
                sender.node_id, request.origin_node_id,
                static_cast<std::uint64_t>(std::time(nullptr)) + 300
            };
        }

        auto responses = local_lookup_responses(request);
        if (responses.empty()) {
            LookupResponse none;
            none.query_id = request.query_id;
            none.origin_node_id = request.origin_node_id;
            none.target_node_id = request.target_node_id;
            none.observer_node_id = identity.node_id;
            none.source = "none";
            send_lookup_response(sender.node_id, none);
        }
        else {
            for (const auto& response : responses) send_lookup_response(sender.node_id, response);
        }

        const auto local_limit = static_cast<int>(NetworkRules::load().lookup_forward_limit);
        const auto effective_limit = std::min(request.forward_limit, local_limit);
        if (request.forwarded >= effective_limit) return;
        ++request.forwarded;
        for (const auto& entry : load_bootstrap()) {
            if (entry.node_id == identity.node_id || entry.node_id == sender.node_id ||
                entry.node_id == request.origin_node_id) continue;
            send_lookup_request_to_peer({ entry.node_id, entry.ip, entry.port }, request);
        }
        log("LOOKUP_FORWARD", "query=" + request.query_id + " depth=" +
            std::to_string(request.forwarded) + "/" + std::to_string(effective_limit));
    }

    void handle_lookup_response(const Packet& packet, const Peer& sender) {
        LookupResponse response;
        if (!parse_lookup_response(packet.payload, response)) {
            log("LOOKUP_RESPONSE_REJECT", "from=" + packet.from);
            return;
        }
        if (response.found)
            handle_peers_payload(response.target_node_id + " " + response.ip + " " +
                std::to_string(response.port), sender.node_id);
        if (response.origin_node_id == identity.node_id) {
            {
                std::lock_guard<std::mutex> lock(lookup_mutex);
                if (seen_lookups.find(response.query_id) == seen_lookups.end()) return;
            }
            if (response.found) {
                response.received_via_node_id = packet.from;
                {
                    std::lock_guard<std::mutex> lock(lookup_mutex);
                    auto& results = lookup_results[response.query_id];
                    const bool duplicate = std::any_of(results.begin(), results.end(), [&](const auto& item) {
                        return item.observer_node_id == response.observer_node_id &&
                            item.received_via_node_id == response.received_via_node_id &&
                            item.ip == response.ip && item.port == response.port && item.source == response.source;
                    });
                    if (!duplicate) results.push_back(response);
                }
                log("LOOKUP_RESULT", "query=" + response.query_id + " target=" + response.target_node_id +
                    " observer=" + response.observer_node_id + " received_via=" + response.received_via_node_id +
                    " endpoint=" + response.ip + ":" +
                    std::to_string(response.port) + " live=" + (response.live ? "1" : "0") +
                    " last_seen=" + std::to_string(response.last_seen) + " source=" + response.source);
            }
            return;
        }
        LookupReversePath reverse;
        {
            std::lock_guard<std::mutex> lock(lookup_mutex);
            const auto found = lookup_reverse_paths.find(response.query_id);
            if (found == lookup_reverse_paths.end()) return;
            reverse = found->second;
            lookup_forward_paths[lookup_forward_key(response.query_id, response.observer_node_id,
                response.ip, response.port, response.source)] = { sender, static_cast<std::uint64_t>(std::time(nullptr)) + 300 };
        }
        if (send_lookup_response(reverse.previous_hop_node_id, response))
            log("LOOKUP_RESPONSE_FORWARD", "query=" + response.query_id + " to=" + reverse.previous_hop_node_id);
    }

    void handle_resolve_request(const Packet& packet, const Peer& sender) {
        ResolveRequest request;
        const auto now = static_cast<std::uint64_t>(std::time(nullptr));
        if (!parse_resolve_request(packet.payload, request) || request.created_at < now - 300 || request.created_at > now + 60) {
            log("RESOLVE_REJECT", "from=" + packet.from);
            return;
        }
        {
            std::lock_guard<std::mutex> lock(lookup_mutex);
            resolve_reverse_paths[request.resolve_id] = { sender.node_id, request.origin_node_id, now + 300 };
        }
        if (request.observer_node_id == identity.node_id) {
            LookupRequest evidence_request;
            evidence_request.query_id = request.query_id;
            evidence_request.origin_node_id = request.origin_node_id;
            evidence_request.target_node_id = request.target_node_id;
            evidence_request.purpose = "resolve";
            evidence_request.created_at = request.created_at;
            const auto evidence = local_lookup_responses(evidence_request);
            bool query_seen = false;
            {
                std::lock_guard<std::mutex> lock(lookup_mutex);
                query_seen = seen_lookups.find(request.query_id) != seen_lookups.end();
            }
            const bool still_known = query_seen && std::any_of(evidence.begin(), evidence.end(), [&](const auto& item) {
                    return item.found && item.ip == request.ip && item.port == request.port &&
                        item.source == request.source;
                });
            if (!still_known) {
                send_resolve_response(sender.node_id,
                    { request.resolve_id, request.origin_node_id, request.target_node_id, false, "candidate_no_longer_known" });
                return;
            }
            update_route(request.target_node_id,
                { request.target_node_id, request.ip, static_cast<std::uint16_t>(request.port) }, 1);
            ResolveResponse response{ request.resolve_id, request.origin_node_id, request.target_node_id, true, "ok" };
            send_resolve_response(sender.node_id, response);
            log("RESOLVE_EDGE", "id=" + request.resolve_id + " target=" + request.target_node_id + " success=1");
            return;
        }
        LookupForwardPath forward;
        {
            std::lock_guard<std::mutex> lock(lookup_mutex);
            const auto found = lookup_forward_paths.find(request.forward_key());
            if (found != lookup_forward_paths.end() && found->second.expires_at >= now) forward = found->second;
        }
        if (!peer_endpoint_valid(forward.next_hop)) {
            send_resolve_response(sender.node_id,
                { request.resolve_id, request.origin_node_id, request.target_node_id, false, "lookup_path_expired" });
            return;
        }
        {
            std::lock_guard<std::mutex> lock(lookup_mutex);
            pending_resolve_routes[request.resolve_id] = {
                request.target_node_id, forward.next_hop.node_id, now + 300 };
        }
        if (!send_resolve_request(forward.next_hop, request)) {
            {
                std::lock_guard<std::mutex> lock(lookup_mutex);
                pending_resolve_routes.erase(request.resolve_id);
            }
            send_resolve_response(sender.node_id,
                { request.resolve_id, request.origin_node_id, request.target_node_id, false, "next_hop_unreachable" });
            return;
        }
        log("RESOLVE_FORWARD", "id=" + request.resolve_id + " target=" + request.target_node_id +
            " to=" + forward.next_hop.node_id);
    }

    void handle_resolve_response(const Packet& packet, const Peer& sender) {
        ResolveResponse response;
        if (!parse_resolve_response(packet.payload, response)) {
            log("RESOLVE_RESPONSE_REJECT", "from=" + packet.from);
            return;
        }
        bool expected = false;
        {
            std::lock_guard<std::mutex> lock(lookup_mutex);
            const auto found = pending_resolve_routes.find(response.resolve_id);
            expected = found != pending_resolve_routes.end() &&
                found->second.target_node_id == response.target_node_id &&
                found->second.next_hop_node_id == sender.node_id;
            if (expected) pending_resolve_routes.erase(found);
        }
        if (!expected) {
            log("RESOLVE_RESPONSE_REJECT", "unexpected id=" + response.resolve_id + " from=" + sender.node_id);
            return;
        }
        if (response.success) update_route(response.target_node_id, sender, 1);
        if (response.origin_node_id == identity.node_id) {
            log("RESOLVE_DONE", "id=" + response.resolve_id + " target=" + response.target_node_id +
                " success=" + (response.success ? "1" : "0") + " next_hop=" + sender.node_id +
                " reason=" + response.reason);
            if (response.success) {
                std::thread([this, target = response.target_node_id]() {
                    if (node_running) start_punch(target);
                }).detach();
            }
            return;
        }
        ResolveReversePath reverse;
        {
            std::lock_guard<std::mutex> lock(lookup_mutex);
            const auto found = resolve_reverse_paths.find(response.resolve_id);
            if (found == resolve_reverse_paths.end()) return;
            reverse = found->second;
        }
        send_resolve_response(reverse.previous_hop_node_id, response);
    }

    void remove_bootstrap_record(const std::string& peer_id) {
        const auto entries = load_bootstrap();
        std::ofstream output("bootstrap.dat", std::ios::trunc);
        for (const auto& entry : entries) {
            if (entry.node_id != peer_id)
                output << entry.node_id << ' ' << entry.ip << ':' << entry.port << '\n';
        }
    }

    void record_probe_success(const PendingProbe& probe, bool advertises_bootstrap) {
        if (probe.tier == "bootstrap") return;
        const auto now = static_cast<std::uint64_t>(std::time(nullptr));
        std::lock_guard<std::mutex> lock(knowledge_file_mutex);
        auto hard = load_hard_peer_records();

        if (probe.tier == "soft") {
            auto soft = load_soft_peer_records();
            const auto found = std::find_if(soft.begin(), soft.end(), [&](const auto& item) {
                return same_peer_endpoint(item.peer, probe.peer);
            });
            if (found == soft.end()) return;
            HardPeerRecord promoted;
            promoted.peer = probe.peer;
            promoted.first_seen_time = found->first_seen_time;
            promoted.last_seen_time = now;
            promoted.successes = 1;
            promoted.sources = found->sources;
            remember_peer_source(promoted.sources, probe.peer.node_id);
            soft.erase(found);
            hard.push_back(std::move(promoted));
            save_soft_peer_records(std::move(soft));
            save_hard_peer_records(std::move(hard));
            routes.load_hard(get_peers_list());
            routes.load_soft(load_soft_routes());
            log("PEER_PROMOTE", "soft peer=" + probe.peer.node_id + " endpoint=" + probe.peer.ip + ":" + std::to_string(probe.peer.port));
            return;
        }

        const auto found = std::find_if(hard.begin(), hard.end(), [&](const auto& item) {
            return same_peer_endpoint(item.peer, probe.peer);
        });
        if (found == hard.end()) return;
        ++found->successes;
        found->failures = 0;
        found->last_seen_time = now;
        remember_peer_source(found->sources, probe.peer.node_id);

        const auto rules = NetworkRules::load();
        const auto soft_endpoints = load_soft_peer_records();
        const bool stable_endpoint = std::none_of(hard.begin(), hard.end(), [&](const auto& item) {
            return &item != &*found && item.peer.node_id == probe.peer.node_id;
        }) && std::none_of(soft_endpoints.begin(), soft_endpoints.end(), [&](const auto& item) {
            return item.peer.node_id == probe.peer.node_id;
        });
        if (advertises_bootstrap && stable_endpoint &&
            found->successes >= rules.bootstrap_successes &&
            now >= std::max(found->first_seen_time, found->last_failure_time) +
                rules.bootstrap_stable_hours * 3600) {
            add_bootstrap_entry({ probe.peer.node_id, probe.peer.ip, probe.peer.port });
            hard.erase(found);
            save_hard_peer_records(std::move(hard));
            routes.load_bootstrap(load_bootstrap());
            routes.load_hard(get_peers_list());
            log("PEER_PROMOTE", "bootstrap peer=" + probe.peer.node_id);
            return;
        }
        save_hard_peer_records(std::move(hard));
    }

    void record_probe_failure(const Peer& peer, const std::string& tier) {
        const auto now = static_cast<std::uint64_t>(std::time(nullptr));
        std::lock_guard<std::mutex> lock(knowledge_file_mutex);
        if (tier == "bootstrap") {
            remove_bootstrap_record(peer.node_id);
            auto hard = load_hard_peer_records();
            const auto found = std::find_if(hard.begin(), hard.end(), [&](const auto& item) {
                return same_peer_endpoint(item.peer, peer);
            });
            if (found == hard.end()) {
                HardPeerRecord demoted;
                demoted.peer = peer;
                demoted.first_seen_time = now;
                demoted.failures = 1;
                demoted.last_failure_time = now;
                hard.push_back(std::move(demoted));
            }
            save_hard_peer_records(std::move(hard));
            routes.load_bootstrap(load_bootstrap());
            routes.load_hard(get_peers_list());
            log("PEER_DEMOTE", "bootstrap peer=" + peer.node_id);
            return;
        }
        if (tier == "peer") {
            auto hard = load_hard_peer_records();
            const auto found = std::find_if(hard.begin(), hard.end(), [&](const auto& item) {
                return same_peer_endpoint(item.peer, peer);
            });
            if (found == hard.end()) return;
            found->successes = 0;
            ++found->failures;
            found->last_failure_time = now;
            const auto rules = NetworkRules::load();
            const auto base = found->last_seen_time == 0 ? found->first_seen_time : found->last_seen_time;
            if (found->failures >= rules.peer_failures && now >= base + rules.peer_failure_hours * 3600)
                log("LOOKUP_REQUIRED", "peer=" + peer.node_id + " failures=" + std::to_string(found->failures));
            save_hard_peer_records(std::move(hard));
            return;
        }
        if (tier == "soft") {
            auto soft = load_soft_peer_records();
            const auto found = std::find_if(soft.begin(), soft.end(), [&](const auto& item) {
                return same_peer_endpoint(item.peer, peer);
            });
            if (found == soft.end()) return;
            ++found->failures;
            save_soft_peer_records(std::move(soft));
        }
    }

    void add_peer(const Peer& p) {

        if (p.node_id == identity.node_id) return;
        if (p.port == 0) return;

        for (auto& peer : peers) {
            if (peer.node_id == p.node_id) {

                if (peer.ip != p.ip || peer.port != p.port) {

                    log("PEER_UPDATE", p.node_id + " -> " + p.ip + ":" + std::to_string(p.port));

                    peer.ip = p.ip;
                    peer.port = p.port;

                }

                return;
            }
        }

        log("PEER_NEW", p.node_id + " " + p.ip + ":" + std::to_string(p.port));

        peers.push_back(p);
        send_hello(p);

    }

    void send_hello(const Peer& p) {

        auto now =
            std::chrono::steady_clock::now();

        {
            std::lock_guard<std::mutex> lock(hello_sent_mutex);

            if (hello_acknowledged.count(p.node_id)) {
                return;
            }

            if (hello_sent.count(p.node_id)) {

                auto age =
                    std::chrono::duration_cast<
                    std::chrono::seconds>(
                        now - hello_sent[p.node_id]).count();

            // РЅРµ С‡Р°С‰Рµ СЂР°Р·Р° РІ РјРёРЅСѓС‚Сѓ
            if (age < 30) {
                    return;
            }
        }

        hello_sent[p.node_id] = now;
        }

        Artifact a;

        if (!build_self_artifact(a))
            return;

        std::stringstream ss;

        ss
            << a.hash << " "
            << a.name << " "
            << a.size << " "
            << a.platform << " "
            << a.architecture << " "
            << a.timestamp << " "
            << a.source_node_id
            << "\n";

        ss
            << "ROLE "
            << get_my_role(identity);

        Packet hello;

        hello.id = generate_message_id();

        hello.ttl = 2;

        hello.from = identity.node_id;
        hello.to = p.node_id;

        hello.category = "CONTROL";
        hello.type = "HELLO";

        hello.payload = ss.str();

        hello.timestamp = (uint64_t)std::time(nullptr);

        hello.payload_size = hello.payload.size();

        hello.listen_port = transport.port;

        log("HELLO", p.node_id + " artifact=" + a.hash);
        std::cout << "[HELLO] " << p.node_id << std::endl;

        {
            std::lock_guard<std::mutex> lock(ack_mutex);
            pending_acks[hello.id] = { hello, 0, (uint64_t)std::time(nullptr) };
            hello_ack_targets[hello.id] = p.node_id;
        }

        transport.reply_packet(p.node_id, hello, true);

      //  transport.send_packet(p.ip,p.port,identity.node_id,hello);
        


    }

    void send_mail_receipt(
        const MailMessage& mail,
        const std::string& status)
    {
        MailReceipt receipt =
            generate_receipt(
                mail,
                identity.node_id,
                status);

        Packet pkt;
        pkt.id = generate_message_id();
        pkt.version = 2;
        pkt.ttl = 5;
        pkt.hops = 0;
        pkt.from = identity.node_id;
        pkt.to = mail.from;
        pkt.category = "MAIL";
        pkt.type = "MAIL_RECEIPT";
        pkt.payload = receipt_to_json(receipt);
        pkt.payload_size = pkt.payload.size();
        pkt.listen_port = transport.port;
        pkt.timestamp = (uint64_t)std::time(nullptr);

        log(
            "MAIL_RECEIPT_TX",
            "mail_id=" + receipt.mail_id +
            " receipt_id=" + receipt.id +
            " from=" + identity.node_id +
            " to=" + mail.from +
            " status=" + receipt.status);

        if (!submit_transaction(pkt)) {
            log("MAIL_RECEIPT_QUEUED", receipt.mail_id + " to=" + mail.from);
        }
    }

    void handle_mail_send(
        const Packet& p,
        const Peer& sender)
    {
        MailMessage mail = mail_from_json(p.payload);

        if (mail.id.empty()) {
            log("MAIL_REJECT", "invalid_json from " + p.from);
            return;
        }

        if (p.to == identity.node_id) {
            log(
                "MAIL_RX",
                "mail_id=" + mail.id +
                " packet_id=" + p.id +
                " from=" + mail.from +
                " to=" + identity.node_id +
                " attempts=" + std::to_string(mail.attempts));

            if (!materialize_mail_files(mail)) {
                log("MAIL_FILES_SAVE_PARTIAL", mail.id);
            }

            if (save_to_inbox(mail)) {
                log("MAIL_INBOX", mail.id + " from " + mail.from);
                send_mail_receipt(mail, "received");
            }
            else {
                log("MAIL_INBOX_FAIL", mail.id + " from " + mail.from);
                send_mail_receipt(mail, "inbox_save_failed");
            }

            return;
        }

        if (save_to_relay(mail)) {
            log(
                "MAIL_RELAY_HOLD",
                mail.id + " to=" + p.to + " via=" + sender.node_id);
        }
        else {
            log(
                "MAIL_RELAY_REJECT",
                mail.id + " to=" + p.to + " via=" + sender.node_id);
        }
    }

    void handle_mail_receipt(const Packet& p) {
        MailReceipt receipt = receipt_from_json(p.payload);

        if (receipt.id.empty()) {
            log("MAIL_RECEIPT_REJECT", "invalid_json from " + p.from);
            return;
        }

        log(
            "MAIL_RECEIPT_RX",
            "mail_id=" + receipt.mail_id +
            " receipt_id=" + receipt.id +
            " from=" + receipt.from +
            " to=" + receipt.to +
            " status=" + receipt.status);

        if (!save_receipt(receipt)) {
            log("MAIL_RECEIPT_SAVE_FAIL", receipt.mail_id);
        }

        {
            std::lock_guard<std::mutex> lock(ack_mutex);

            for (auto it = pending_acks.begin(); it != pending_acks.end();) {
                if (it->second.packet.category == "MAIL" &&
                    it->second.packet.type == "MAIL_SEND")
                {
                    MailMessage mail =
                        mail_from_json(it->second.packet.payload);

                    if (mail.id == receipt.mail_id) {
                        pending_mail_acks.erase(mail.id);
                        it = pending_acks.erase(it);
                        continue;
                    }
                }

                ++it;
            }
        }

        if (move_to_sent(receipt.mail_id)) {
            log("MAIL_SENT_BY_RECEIPT", receipt.mail_id);
        }
    }

    
    

    std::string generate_message_id() {

        static std::atomic<uint64_t> counter{ 0 };

        auto now =
            std::chrono::high_resolution_clock::
            now().time_since_epoch().count();

        return
            identity.node_id + "_" +
            std::to_string(now) + "_" +
            std::to_string(counter++);
    }

    void on_receive(Packet p) {

        log(
            "RECV",
            p.id +
            " from=" + p.from +
            " category=" + p.category +
            " type=" + p.type
        );

        if (p.from == identity.node_id) return;

        Peer sender{ p.from, p.from_ip, p.listen_port };

        uint16_t route_port =
            (uint16_t)(p.listen_port != 0 ? p.listen_port : p.from_port);

        sender.port = route_port;

        if (p.hops == 0 &&
            !p.from.empty() &&
            !p.from_ip.empty() &&
            route_port != 0)
        {
            routes.remember_runtime(
                p.from,
                p.from_ip,
                route_port,
                INVALID_SOCKET_FD);
            observe_direct_peer(sender);
        }

    

     //   routes.dump_routes();

        // рџ”Ґ СѓРІРµР»РёС‡РёРІР°РµРј hops СЃСЂР°Р·Сѓ РїСЂРё РїСЂРёС‘РјРµ
        int current_hops = p.hops + 1;

        // =========================
        // ACK (РЅРµ СѓС‡Р°СЃС‚РІСѓРµС‚ РІ СЂР°СЃРїСЂРѕСЃС‚СЂР°РЅРµРЅРёРё Р·РЅР°РЅРёР№)
        // =========================
        if (p.category == "CONTROL" && p.type == "ACK") {
            std::string hello_peer_id;
            transaction_queue.complete(p.payload);

            {
                std::lock_guard<std::mutex> lock(ack_mutex);

                auto hello_it = hello_ack_targets.find(p.payload);
                if (hello_it != hello_ack_targets.end()) {
                    hello_peer_id = hello_it->second;
                    hello_ack_targets.erase(hello_it);
                }

                auto pending_it = pending_acks.find(p.payload);

                if (pending_it == pending_acks.end()) {
                    return;
                }

                if (pending_it->second.packet.category == "MAIL" &&
                    pending_it->second.packet.type == "MAIL_SEND")
                {
                    MailMessage acked_mail =
                        mail_from_json(
                            pending_it->second.packet.payload);

                    if (!acked_mail.id.empty()) {
                        pending_mail_acks.erase(acked_mail.id);

                        log(
                            "MAIL_ACK_RECV",
                            "mail_id=" + acked_mail.id +
                            " packet_id=" + p.payload +
                            " from=" + p.from +
                            " to=" + identity.node_id);

                        if (move_to_sent(acked_mail.id))
                        {
                            log("MAIL_SENT", acked_mail.id);
                        }
                    }
                }

                pending_acks.erase(pending_it);

                log("ACK_RECV", p.payload);
            }

            if (!hello_peer_id.empty()) {
                std::lock_guard<std::mutex> hello_lock(hello_sent_mutex);
                hello_acknowledged.insert(hello_peer_id);
            }

            return;
        }

        if (p.category == "CONTROL" && p.type == "ACK_RECOVERY_REQUIRED") {
            std::string token = random_hex(32);
            CryptoState::instance().set_recovery_secret_word(p.from, token);

            Packet rekey;
            rekey.version = 2;
            rekey.id = identity.node_id + "_" +
                std::to_string(static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::system_clock::now().time_since_epoch()).count())) +
                "_" + std::to_string(std::rand() % 900000 + 100000);
            rekey.from = identity.node_id;
            rekey.to = p.from;
            rekey.category = "CONTROL";
            rekey.type = "CRYPTO_REKEY";
            rekey.timestamp = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::system_clock::now().time_since_epoch()).count());
            rekey.ttl = 1;
            rekey.hops = 0;
            rekey.listen_port = transport.port;
            rekey.payload = token;
            rekey.payload_size = rekey.payload.size();
            reply_packet(p.from, rekey, true);
            log("CRYPTO_REKEY_TX", "peer=" + p.from);
            flush_auto_relay_queue(p.from);
            return;
        }

        if (p.category == "CONTROL" && p.type == "CRYPTO_REKEY") {
            std::string token = p.payload;
            while (!token.empty() && std::isspace(static_cast<unsigned char>(token.back()))) token.pop_back();
            if (!token.empty()) {
                CryptoState::instance().set_recovery_secret_word(p.from, token);
                log("CRYPTO_REKEY_RX", "peer=" + p.from);
                flush_auto_relay_queue(p.from);
            }
            return;
        }

        if (p.category == "CONTROL" && p.type == "CRYPTO_OFFER") {
            std::string offer;
            std::stringstream lines(p.payload);
            std::string line;
            while (std::getline(lines, line)) {
                if (line.rfind("offer:", 0) == 0) {
                    offer = line.substr(6);
                    while (!offer.empty() && std::isspace(static_cast<unsigned char>(offer.back()))) offer.pop_back();
                    break;
                }
            }
            std::string nonce;
            bool applied = false;
            if (!offer.empty() && CryptoState::instance().accept_secret_offer(p.from, offer, identity.node_id, nonce, applied)) {
                log(applied ? "CRYPTO_OFFER_RX" : "CRYPTO_OFFER_BLOCKED_FAKE_ACCEPT", CryptoState::instance().status_line(p.from));
                Packet accept;
                accept.version = 2;
                accept.id = generate_message_id();
                accept.from = identity.node_id;
                accept.to = p.from;
                accept.category = "CONTROL";
                accept.type = "CRYPTO_ACCEPT";
                accept.timestamp = static_cast<std::uint64_t>(std::time(nullptr));
                accept.ttl = 2;
                accept.hops = 0;
                accept.listen_port = transport.port;
                accept.payload = "nonce:" + nonce + "\n";
                accept.payload_size = accept.payload.size();
                if (reply_packet(p.from, accept, true)) {
                    log("CRYPTO_ACCEPT_TX", "peer=" + p.from);
                }
            }
            return;
        }

        if (p.category == "CONTROL" && p.type == "CRYPTO_ACCEPT") {
            std::string nonce;
            std::stringstream lines(p.payload);
            std::string line;
            while (std::getline(lines, line)) {
                if (line.rfind("nonce:", 0) == 0) {
                    nonce = line.substr(6);
                    while (!nonce.empty() && std::isspace(static_cast<unsigned char>(nonce.back()))) nonce.pop_back();
                    break;
                }
            }
            bool applied = false;
            if (!nonce.empty() && CryptoState::instance().complete_secret_accept(p.from, nonce, identity.node_id, applied)) {
                log(applied ? "CRYPTO_ACCEPT_RX" : "CRYPTO_ACCEPT_BLOCKED_IGNORED", CryptoState::instance().status_line(p.from));
                if (applied) {
                    const int retried = retry_mail_outbox(true);
                    if (retried > 0) {
                        log("MAIL_RETRY_AFTER_CRYPTO", std::to_string(retried));
                    }
                }
            }
            return;
        }

        if (p.category == "CONTROL" && p.type == "CRYPTO_BLOCK") {
            std::uint64_t seconds = 0;
            std::stringstream lines(p.payload);
            std::string line;
            while (std::getline(lines, line)) {
                if (line.rfind("seconds:", 0) == 0) {
                    try {
                        seconds = static_cast<std::uint64_t>(std::stoull(line.substr(8)));
                    }
                    catch (...) {
                        seconds = 0;
                    }
                    break;
                }
            }
            if (seconds > 0 && CryptoState::instance().block_secret_changes(p.from, seconds)) {
                log("CRYPTO_BLOCK_RX", CryptoState::instance().status_line(p.from));
                Packet ack;
                ack.version = 2;
                ack.id = generate_message_id();
                ack.from = identity.node_id;
                ack.to = p.from;
                ack.category = "CONTROL";
                ack.type = "CRYPTO_BLOCK_ACK";
                ack.timestamp = static_cast<std::uint64_t>(std::time(nullptr));
                ack.ttl = 2;
                ack.hops = 0;
                ack.listen_port = transport.port;
                ack.payload = "seconds:" + std::to_string(seconds) + "\n";
                ack.payload_size = ack.payload.size();
                if (reply_packet(p.from, ack, true)) {
                    log("CRYPTO_BLOCK_ACK_TX", "peer=" + p.from);
                }
            }
            return;
        }

        if (p.category == "CONTROL" && p.type == "CRYPTO_BLOCK_ACK") {
            std::uint64_t seconds = 0;
            std::stringstream lines(p.payload);
            std::string line;
            while (std::getline(lines, line)) {
                if (line.rfind("seconds:", 0) == 0) {
                    try {
                        seconds = static_cast<std::uint64_t>(std::stoull(line.substr(8)));
                    }
                    catch (...) {
                        seconds = 0;
                    }
                    break;
                }
            }
            if (seconds > 0 && CryptoState::instance().block_secret_changes(p.from, seconds)) {
                log("CRYPTO_BLOCK_ACK_RX", CryptoState::instance().status_line(p.from));
            }
            return;
        }

        bool already_seen = false;

        {
            std::lock_guard<std::mutex> lock(seen_mutex);

            if (seen_messages.count(p.id)) {
                already_seen = true;
            }
            else {
                seen_messages[p.id] = std::chrono::steady_clock::now();
            }
        }

        if (p.ttl <= 0) return;

        bool need_ack =
            (p.category == "DATA") ||
            (p.category == "PACKAGE") ||
            (p.category == "CONTROL") ||
            (p.category == "MAIL") ||
            (p.category == "ROUTING" && p.type == "PEERS") ||
            (p.category == "RELAY" && p.type != "RELAY_DATA" && p.type != "RELAY_UDP_DATA");

        if (already_seen) {
            if (need_ack) {
                send_ack(p, sender);
            }

            return;
        }

        // duplicate packets ignore completely
        // рџ”Ґ ACK РІСЃРµРіРґР° РѕС‚РїСЂР°РІР»СЏРµРј
        //   (p.category == "PACKAGE" &&
          //     p.type == "PACKAGE_FETCH_REQUEST");

        if (need_ack) {
            send_ack(p, sender);
        }

        // Relay traffic is intentionally handled before generic DATA.  At this
        // milestone it only changes visible consent state; it never forwards
        // bytes or opens an Internet socket.
        if (p.category == "RELAY") {
            if (p.to == identity.node_id) {
                relay.on_packet(p);
                log("RELAY_" + p.type, "from=" + p.from);
                return;
            }

            // RELAY_DATA is deliberately single-hop until a separately
            // authorized multi-hop protocol exists.
            if (p.type == "RELAY_DATA" || p.type == "RELAY_UDP_DATA") {
                log("RELAY_DATA_REJECT", "multi_hop_not_implemented relay_id=" + p.relay_id);
                return;
            }

            Packet forwarded = p;
            forwarded.ttl--;
            forwarded.hops = current_hops;
            forwarded.hop_count++;
            route(forwarded, sender.node_id);
            return;
        }

        if (p.category == "CRYPTO") {
            if (p.to == identity.node_id) {
                log("CRYPTO_DECRYPT_FAIL", "from=" + p.from + " id=" + p.id);
                return;
            }

            Packet forwarded = p;
            forwarded.ttl--;
            forwarded.hops = current_hops;
            route(forwarded, sender.node_id);
            return;
        }

        if (p.category == "CONTROL" &&
            p.type == "BOOTSTRAP_REQUEST") {

            if (p.hops == 0) {
                update_soft_peer(sender, E_MEDIUM, 1, sender.node_id);
                send_bootstrap_response(sender, p.id);
            }

            return;
        }

        if (p.category == "CONTROL" &&
            p.type == "BOOTSTRAP_RESPONSE") {

            if (p.hops == 0) {
                handle_bootstrap_response(p.payload, p.from);
                const auto reply_to = control_field(p.payload, "reply_to");
                PendingProbe matched;
                bool found = false;
                {
                    std::lock_guard<std::mutex> lock(probe_mutex);
                    const auto it = pending_probes.find(reply_to);
                    if (it != pending_probes.end() && it->second.peer.node_id == p.from) {
                        matched = it->second;
                        pending_probes.erase(it);
                        found = true;
                    }
                }
                if (found) {
                    const auto advertised = control_field(p.payload, "capabilities");
                    const bool bootstrap_capability =
                        ("," + advertised + ",").find(",bootstrap,") != std::string::npos;
                    remember_runtime_bootstrap(matched.peer, bootstrap_capability);
                    record_probe_success(matched, bootstrap_capability);
                    send_peers(sender);
                }
            }

            return;
        }

        if (p.category == "CONTROL" && p.type == "REFRESH_REQUEST") {
            if (p.hops == 0) {
                send_refresh_response(sender, p.id);
                log("REFRESH_RESPONSE", "peer=" + sender.node_id);
            }
            return;
        }

        if (p.category == "CONTROL" && p.type == "REFRESH_RESPONSE") {
            if (p.hops == 0) log("REFRESH_CONFIRMED", "peer=" + sender.node_id);
            return;
        }

        // рџ”Ґ РґСѓР±Р»РёРєР°С‚С‹ РЅРµ СЂР°СЃРїСЂРѕСЃС‚СЂР°РЅСЏРµРј РґР°Р»СЊС€Рµ
    //    if (already_seen) return;

        // =========================
        // CONTROL MESSAGES
        // =========================

        if (p.category == "CONTROL" &&
            p.type == "ARTIFACT_INTEREST")
        {
            send_package_fetch_response(
                sender,
                p.payload);

            return;
        }

        if (p.category == "CONTROL" &&
            p.type == "HELLO") {

            add_peer(sender);

            Artifact a;

            if (parse_hello_artifact(
                p.payload,
                a))
            {

                if (bootstrap_mode)
                {
                    if (!museum_has(a.hash))
                    {
                        send_artifact_interest(sender, a.hash);
                    }
                }

            }

            std::string role;

            if (parse_hello_role(
                p.payload,
                role))
            {
                log(
                    "HELLO_ROLE",
                    p.from + " " + role);

                alien_role_analyse(sender, role);
            }

            send_peers(sender);

            return;
        }

        if (p.category == "ROUTING" && p.type == "PEERS") {
            if (p.hops == 0) handle_peers_payload(p.payload, p.from);
            return;
        }

        if (p.category == "ROUTING" && p.type == "LOOKUP_REQUEST") {
            if (p.hops == 0) handle_lookup_request(p, sender);
            return;
        }

        if (p.category == "ROUTING" && p.type == "LOOKUP_RESPONSE") {
            if (p.hops == 0) handle_lookup_response(p, sender);
            return;
        }

        if (p.category == "ROUTING" && p.type == "RESOLVE_REQUEST") {
            if (p.hops == 0) handle_resolve_request(p, sender);
            return;
        }

        if (p.category == "ROUTING" && p.type == "RESOLVE_RESPONSE") {
            if (p.hops == 0) handle_resolve_response(p, sender);
            return;
        }

        if (p.category == "ROUTING" && p.type == "PUNCH_REQUEST") {
            if (p.hops == 0) handle_punch_request(p, sender);
            return;
        }

        if (p.category == "ROUTING" && p.type == "PUNCH_READY") {
            if (p.hops == 0) handle_punch_ready(p, sender);
            return;
        }

        if (p.category == "ROUTING" &&
            (p.type == auto_relay_open || p.type == auto_relay_open_ok ||
             p.type == auto_relay_data || p.type == auto_relay_close)) {
            if (p.hops == 0) handle_auto_relay(p, sender);
            return;
        }

        // =========================
        // MAIL FLOW
        // =========================

        if (p.category == "MAIL" &&
            p.type == "MAIL_SEND")
        {
            handle_mail_send(p, sender);
            return;
        }

        if (p.category == "MAIL" &&
            p.type == "MAIL_RECEIPT")
        {
            handle_mail_receipt(p);
            return;
        }

        // =========================
        // PACKAGE FLOW
        // =========================

        if (p.category == "PACKAGE" &&
            p.type == "PACKAGE_FETCH_REQUEST") {

            send_package_fetch_response(
                sender,
                p.payload);
        }

        if (p.category == "PACKAGE" &&
            p.type == "PACKAGE_FETCH_RESPONSE") {

            handle_package_fetch_response(p);
        }

        // =========================
        // DATA FLOW
        // =========================

        if (p.hops == 0) {
            add_peer(sender);
        }

        // рџ”Ґ РѕР±РЅРѕРІР»СЏРµРј РјР°СЂС€СЂСѓС‚ СЃ СѓС‡С‘С‚РѕРј hops
        update_route(p.from, sender, current_hops);

        if (p.to == identity.node_id) {
            std::string display_payload = normalize_text_to_utf8(p.payload);
            std::cout << "[MESSAGE] from " << p.from << ": " << display_payload << std::endl;
            log("MESSAGE", "from " + p.from + " " + display_payload);
            log("DELIVER", p.id + " from " + p.from);
            return;
        }

        // =========================
        // FORWARD
        // =========================

        Packet forwarded = p;
        forwarded.ttl--;
        forwarded.hops = current_hops; // рџ”Ґ РљР›Р®Р§Р•Р’РћР•

        route(forwarded, sender.node_id);
    }

    void update_route(const std::string& node_id,
        const Peer& via,
        int hops) {



        if (node_id == this->node_id) return;
        if (via.port == 0) return;

        auto now = std::chrono::steady_clock::now();

        std::lock_guard<std::mutex> lock(route_mutex);

        auto it = routing_table.find(node_id);

        if (it == routing_table.end() ||
            hops < it->second.hops ||
            (hops == it->second.hops &&
                rand() % 10 == 0))
        {

            routing_table[node_id] = {
                via,
                hops,
                now
            };
        }
        else {

            it->second.last_seen = now;
        }

    }

    // =========================
    // FIXED ROUTING
    // =========================
    void route(const Packet& p) {

        if (p.from == identity.node_id && is_substantive_packet(p))
            force_auto_relay = NetworkRules::load().force_relay;
        const bool forced = force_auto_relay && is_substantive_packet(p);
        if (!p.to.empty() && !forced && transport.reply_packet(p.to, p)) return;
        if (!p.to.empty() && !forced && punch_transport.try_send(p.to, p)) {
            log("PUNCH_DATA_TX", "peer=" + p.to + " id=" + p.id);
            return;
        }
        if (!p.to.empty() && try_send_auto_relay(p.to, p)) return;
        if (forced) {
            if (p.from == identity.node_id) start_auto_route_recovery(p.to);
            log("AUTO_RELAY_WAIT", "peer=" + p.to + " id=" + p.id); return;
        }

        auto now = std::chrono::steady_clock::now();

        // cleanup
        {
            std::lock_guard<std::mutex> lock(route_mutex);

            for (auto it = routing_table.begin();
                it != routing_table.end();)
            {
                auto age =
                    std::chrono::duration_cast<
                    std::chrono::seconds>(
                        now - it->second.last_seen
                    ).count();

                if (age > 150)
                    it = routing_table.erase(it);
                else
                    ++it;
            }
        }

        // 1. routing table
        RouteEntry route_copy;
        bool have_route = false;

        {
            std::lock_guard<std::mutex> lock(route_mutex);

            auto it = routing_table.find(p.to);

            if (it != routing_table.end()) {
                route_copy = it->second;
                have_route = true;
            }
        }

        if (have_route && p.from == identity.node_id && is_substantive_packet(p) &&
            route_copy.next_hop.node_id != p.to) {
            log("AUTO_ROUTE_QUEUE", "peer=" + p.to + " id=" + p.id + " reason=await_punch_or_relay");
            return;
        }

        if (have_route) {

            if (transport.reply_packet(route_copy.next_hop.node_id, p) ||
                transport.send_packet(
                    route_copy.next_hop.ip,
                    route_copy.next_hop.port,
                    identity.node_id,
                    p))
            {
                return;
            }

            std::lock_guard<std::mutex> lock(route_mutex);
            routing_table.erase(p.to);
        }

        // 2. knowledge
        Peer target;
        if (!p.to.empty() && resolve_peer(p.to, target)) {

            if (transport.reply_packet(p.to, p) ||
                transport.send_packet(
                    target.ip,
                    target.port,
                    identity.node_id,
                    p))
            {
                return;
            }
        }

        if (!p.to.empty() &&
            transport.reply_packet(p.to, p))
        {
            return;
        }

        if (p.from == identity.node_id && is_substantive_packet(p)) {
            start_auto_route_recovery(p.to);
            log("AUTO_ROUTE_QUEUE", "peer=" + p.to + " id=" + p.id);
            return;
        }

        // 3. broadcast
        for (auto& peer : peers) {
            if (peer.node_id != identity.node_id) {
                log("BROADCAST", p.id + " -> " + peer.node_id);
              //  transport.send_packet(peer.ip, peer.port, identity.node_id, p);
                transport.reply_packet(peer.node_id, p);
            }
        }
    }

    void route(const Packet& p,
        const std::string& exclude_node) {

        const bool forced = force_auto_relay && is_substantive_packet(p);
        if (!p.to.empty() && p.to != exclude_node && !forced && transport.reply_packet(p.to, p)) return;
        if (!p.to.empty() && p.to != exclude_node && !forced && punch_transport.try_send(p.to, p)) {
            log("PUNCH_DATA_TX", "peer=" + p.to + " id=" + p.id);
            return;
        }
        if (!p.to.empty() && p.to != exclude_node && try_send_auto_relay(p.to, p)) return;
        if (forced) { log("AUTO_RELAY_WAIT", "peer=" + p.to + " id=" + p.id); return; }

        if (!p.to.empty()) {

            RouteEntry next_route;
            bool has_next_route = false;

            {
                std::lock_guard<std::mutex> lock(route_mutex);
                auto it = routing_table.find(p.to);
                if (it != routing_table.end()) {
                    next_route = it->second;
                    has_next_route = true;
                }
            }

            if (has_next_route) {

                auto next = next_route.next_hop;

                if (next.node_id != exclude_node) {

                    if (transport.reply_packet(next.node_id, p) ||
                        transport.send_packet(
                            next.ip,
                            next.port,
                            identity.node_id,
                            p)) {

                        return;
                    }
                }
            }

            Peer target;

            if (resolve_peer(p.to, target)) {

                if (target.node_id != exclude_node) {

                    if (transport.reply_packet(target.node_id, p) ||
                        transport.send_packet(
                            target.ip,
                            target.port,
                            identity.node_id,
                            p)) {

                        return;
                    }
                }
            }
        }

        if (!p.to.empty() &&
            p.to != exclude_node &&
            transport.reply_packet(p.to, p))
        {
            return;
        }

        for (auto& peer : peers) {

            if (peer.node_id == exclude_node)
                continue;

            if (!transport.reply_packet(peer.node_id, p)) {
                transport.send_packet(
                    peer.ip,
                    peer.port,
                    identity.node_id,
                    p);
            }
        }
    }

    void load_peers() {
        peers.clear();
        for (const auto& record : load_hard_peer_records()) peers.push_back(record.peer);
    }

    std::vector<Peer> get_peers_list()
    {
        std::vector<Peer> result;

        for (const auto& record : load_hard_peer_records()) result.push_back(record.peer);

        return result;
    }

    std::vector<RouteRecord> load_soft_routes()
    {
        std::vector<RouteRecord> result;

        for (const auto& stored : load_soft_peer_records()) {
            RouteRecord rec;
            rec.node_id = stored.peer.node_id;
            rec.ip = stored.peer.ip;
            rec.port = static_cast<std::uint16_t>(stored.peer.port);
            rec.timestamp = stored.last_seen_time;
            rec.last_seen = stored.last_seen_time;
            rec.evidence = static_cast<int>(std::min<std::uint64_t>(stored.mentions, 1000));
            rec.hops = 1;
            rec.source = KnowledgeSource::SOFT;
            result.push_back(rec);
        }

        return result;
    }

    void save_all_peers() {
        // Stage 1 never promotes observations into peers.dat. Rewriting the
        // verified file from the operational peer list would destroy that
        // boundary, so only normalize records already verified by stage 2.
        std::lock_guard<std::mutex> lock(knowledge_file_mutex);
        save_hard_peer_records(load_hard_peer_records());
        routes.load_hard(get_peers_list());
    }

    std::uint64_t refresh_jitter(std::uint64_t base_seconds) {
        thread_local std::mt19937 generator{ std::random_device{}() };
        std::uniform_real_distribution<double> distribution(0.8, 1.2);
        return std::max<std::uint64_t>(1,
            static_cast<std::uint64_t>(static_cast<double>(base_seconds) * distribution(generator)));
    }

    void refresh_bootstrap_presence() {
        const auto bootstraps = load_bootstrap();
        if (bootstraps.empty()) return;
        const std::size_t count = std::min<std::size_t>(3, bootstraps.size());
        std::size_t sent = 0;
        for (std::size_t i = 0; i < count; ++i) {
            if (bootstrap_mode || !node_running) break;
            const auto& entry = bootstraps[(refresh_bootstrap_cursor + i) % bootstraps.size()];
            if (entry.node_id == identity.node_id) continue;
            send_refresh_presence({ entry.node_id, entry.ip, entry.port });
            ++sent;
        }
        refresh_bootstrap_cursor = (refresh_bootstrap_cursor + count) % bootstraps.size();
        log("REFRESH_BOOTSTRAP", "sent=" + std::to_string(sent) + "/" + std::to_string(count));
    }

    void refresh_hard_peers() {
        auto hard = load_hard_peer_records();
        std::vector<Peer> selected;
        const auto add = [&](const Peer& peer) {
            if (!peer_endpoint_valid(peer) || peer.node_id == identity.node_id) return;
            if (std::none_of(selected.begin(), selected.end(), [&](const Peer& item) {
                return same_peer_endpoint(item, peer);
            })) selected.push_back(peer);
        };
        std::sort(hard.begin(), hard.end(), [](const auto& left, const auto& right) {
            return left.last_seen_time > right.last_seen_time;
        });
        for (std::size_t i = 0; i < hard.size() && i < 5; ++i) add(hard[i].peer);
        std::sort(hard.begin(), hard.end(), [](const auto& left, const auto& right) {
            return left.last_seen_time < right.last_seen_time;
        });
        for (const auto& item : hard) {
            if (selected.size() >= 10) break;
            add(item.peer);
        }
        for (const auto& peer : selected) {
            if (bootstrap_mode || !node_running) break;
            send_bootstrap_request(peer, "peer");
        }
        log("REFRESH_PEERS", "checked=" + std::to_string(selected.size()));
    }

    void refresh_soft_peers() {
        auto soft = load_soft_peer_records();
        std::vector<Peer> selected;
        const auto add = [&](const Peer& peer) {
            if (!peer_endpoint_valid(peer) || peer.node_id == identity.node_id) return;
            if (std::none_of(selected.begin(), selected.end(), [&](const Peer& item) {
                return same_peer_endpoint(item, peer);
            })) selected.push_back(peer);
        };
        std::sort(soft.begin(), soft.end(), [](const auto& left, const auto& right) {
            if (left.mentions != right.mentions) return left.mentions > right.mentions;
            return left.sources.size() > right.sources.size();
        });
        for (std::size_t i = 0; i < soft.size() && i < 5; ++i) add(soft[i].peer);
        std::sort(soft.begin(), soft.end(), [](const auto& left, const auto& right) {
            return left.last_seen_time < right.last_seen_time;
        });
        for (std::size_t i = 0; i < soft.size() && i < 3; ++i) add(soft[i].peer);
        thread_local std::mt19937 refresh_generator{ std::random_device{}() };
        std::shuffle(soft.begin(), soft.end(), refresh_generator);
        for (const auto& item : soft) {
            if (selected.size() >= 10) break;
            add(item.peer);
        }
        for (const auto& peer : selected) {
            if (bootstrap_mode || !node_running) break;
            send_bootstrap_request(peer, "soft");
        }
        log("REFRESH_SOFT", "checked=" + std::to_string(selected.size()));
    }

    bool try_bootstrap()
    {
        const auto bootstrap_list = load_bootstrap();
        const auto hard = load_hard_peer_records();
        auto soft = load_soft_peer_records();
        const auto rules = NetworkRules::load();
        std::sort(soft.begin(), soft.end(), [](const auto& left, const auto& right) {
            return left.first_seen_time < right.first_seen_time;
        });

        routes.load_bootstrap(bootstrap_list);
        routes.load_hard(get_peers_list());
        routes.load_soft(load_soft_routes());

        auto probe = [this](Peer peer, std::string tier) {
            add_peer(peer);
            std::thread([this, peer, tier]() {
                if (node_running) send_bootstrap_request(peer, tier);
            }).detach();
        };
        for (const auto& entry : bootstrap_list)
            probe({ entry.node_id, entry.ip, entry.port }, "bootstrap");
        for (const auto& entry : hard) probe(entry.peer, "peer");
        for (std::size_t i = 0; i < soft.size() && i < rules.soft_probe_limit; ++i)
            probe(soft[i].peer, "soft");

        return !bootstrap_list.empty() || !hard.empty() ||
            (!soft.empty() && rules.soft_probe_limit != 0);

    }

    bool try_master()
    {
        auto list = get_peers_list();

        routes.load_hard(list);
        routes.load_soft(load_soft_routes());

        RouteRecord route;

        if (!routes.get_hard_candidate(route))
            return false;

        Peer p
        {
            route.node_id,
            route.ip,
            route.port
        };

        add_peer(p);

        printf(
            "[MASTER] %s %s:%u\n",
            p.node_id.c_str(),
            p.ip.c_str(),
            (unsigned)p.port
        );

        send_bootstrap_request(p, "peer");

        return true;
    }


    void save_peer(const Peer& p) {
        // Operational contacts are observations until an explicit bootstrap
        // check promotes them during stage 2.
        update_soft_peer(p, E_MEDIUM, 1, p.node_id);
    }
};
