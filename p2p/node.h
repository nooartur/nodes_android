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

#include "discovery.h"
#include "peer.h"
#include "transport.h"
#include "identity.h"
#include "packet.h"
#include "bootstrap.h"
#include "artifact.h"
#include "artifact_store.h"
#include "mail_service.h"
#include "routemanager.h"
#include "relay.h"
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

    std::unordered_map<std::string, uint64_t> peer_event_log_last;
    std::mutex peer_event_log_mutex;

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

    void send_bootstrap_request(const Peer& p) {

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

        std::cout << "[BOOTSTRAP_REQUEST] " << p.node_id << std::endl;
        log("BOOTSTRAP_REQUEST", p.node_id);

        transport.send_packet(p.ip, p.port, identity.node_id, pkt);

  std::this_thread::sleep_for(std::chrono::seconds(2));

        send_hello(p);

     
    }

    void send_bootstrap_response(const Peer& target) {

        std::stringstream ss;

        ss << "capabilities=" << capabilities_string() << "\\n";

        auto sample = get_peer_sample(8);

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
          transport.reply_packet(target.node_id, pkt);
     //  transport.send_packet(target.ip, target.port, identity.node_id, pkt);
    }

    void handle_bootstrap_response(const std::string& payload) {

        std::stringstream ss(payload);

        std::string line;

        while (std::getline(ss, line)) {

            if (line.empty())
                continue;

            if (line.find("capabilities=") == 0) {
                continue;
            }

            std::stringstream ls(line);

            Peer p;

            ls >> p.node_id >> p.ip >> p.port;

            if (p.node_id.empty())
                continue;

            if (p.node_id == node_id)
                continue;

            if (p.port == 0)
                continue;

            update_soft_peer(p, E_MEDIUM, 1);

            add_peer(p);
        }
    }

    std::string capabilities_string() {

        std::stringstream ss;

        for (size_t i = 0; i < capabilities.size(); ++i) {

            ss << capabilities[i];

            if (i + 1 < capabilities.size())
                ss << ",";
        }

        return ss.str();
    }

    std::vector<Peer> get_peer_sample(size_t max_count = 8) {

        std::vector<Peer> sample;

        for (auto& p : peers) {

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

        transport.reply_packet(p.node_id,pkt);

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
        if (!is_honest_ip(peer.ip))
        {
            write_slave_reject(peer);
            return;
        }

        if (role == "bootstrap")
        {
            update_bootstrap(peer);
            return;
        }

        if (role == "master")
        {
            update_hard_peer(peer);
            return;
        }

        update_soft_peer(
            peer,
            E_MEDIUM,
            1);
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
            13);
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
    std::vector<Peer> peers;
    Transport transport;
    Discovery discovery{ 40150 };


    std::unordered_map<std::string, std::chrono::steady_clock::time_point> seen_messages;
    std::mutex seen_mutex;
    std::mutex route_mutex;

    std::unordered_map<std::string, PendingAck> pending_acks;
    std::unordered_set<std::string> pending_mail_acks;
    std::mutex ack_mutex;

    std::unordered_map<std::string, RouteEntry> routing_table;

    std::atomic<bool> bootstrap_mode{ false };
    std::atomic<bool> node_running{ false };
    std::atomic<bool> shutdown_done{ false };
    std::atomic<int> income{ 0 };
    std::thread retry_thread;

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
                 (packet.type == "RELAY_CLOSE" && !packet.session_id.empty()));
            // Consent uses normal routed TTL. Raw relay transport is strictly
            // one hop and RelayService has already assigned ttl=1.
            if (!relay_transport) {
                packet.ttl = 3;
            }
            packet.hops = 0;
            packet.listen_port = transport.port;
            route(packet, {});
        });
        routes.set_self_node_id(node_id);

        bootstrap_mode = bootstrap_flag;

        identity.bootstrap_enabled = bootstrap_flag;

        if (bootstrap_flag) {
            capabilities.push_back("bootstrap");
        }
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

        load_peers();
        try_bootstrap();
        register_self_artifact();

        discovery.start_listener([this](Peer p) {
            if (p.node_id != this->node_id) {
                update_soft_peer(p, E_SOFT, 1);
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

                        if (pkt.category != "MAIL") {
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

                retry_mail_outbox();

            }

            });

    }

    void shutdown() {

        bool expected = false;

        if (!shutdown_done.compare_exchange_strong(expected, true)) {
            return;
        }

        node_running = false;
        bootstrap_mode = false;

        transport.stop();
        relay.stop_socks5();
        relay.stop();
        discovery.stop();

        if (retry_thread.joinable()) {
            retry_thread.join();
        }

        {
            std::lock_guard<std::mutex> lock(ack_mutex);
            pending_acks.clear();
            pending_mail_acks.clear();
            hello_ack_targets.clear();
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

        {
            std::lock_guard<std::mutex> lock(ack_mutex);
            pending_acks[p.id] = { p, 0, (uint64_t)std::time(nullptr) };
        }

        log("SEND", p.id + " -> " + to);
        log("MESSAGE_SENT", "to " + to + " " + safe_payload);

        route(p);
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

        if (!transport.deliver_to_node(to, p)) {
            log("MAIL_QUEUED", mail.id + " -> " + to);
            return false;
        }

        {
            std::lock_guard<std::mutex> lock(ack_mutex);
            pending_acks[p.id] = { p, 0, (uint64_t)std::time(nullptr) };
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

            if (!transport.deliver_to_node(mail.to, p)) {
                log("MAIL_RETRY_QUEUED", mail.id + " -> " + mail.to);
                return false;
            }

            {
                std::lock_guard<std::mutex> lock(ack_mutex);
                pending_acks[p.id] = { p, 0, (uint64_t)std::time(nullptr) };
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
        if (p.node_id.empty() || p.node_id == node_id || p.node_id == "shutdown") {
            return false;
        }

        if (p.ip.empty() || p.port == 0) {
            return false;
        }

        return true;
    }

    void update_hard_peer(const Peer& p) {

        if (!is_valid_peer_record(p)) {
            return;
        }

        bool found = false;

        for (auto& peer : peers) {
            if (peer.node_id == p.node_id) {
                peer.ip = p.ip;
                peer.port = p.port;
                found = true;
            }
        }

        if (!found)
            peers.push_back(p);

        save_all_peers();
        log_peer_event(p.node_id, p.ip, p.port, E_HARD);
    }

    void update_soft_peer(const Peer& p, int evidence, int hops) {

        if (!is_valid_peer_record(p)) {
            return;
        }

        std::ifstream in("softpeers.dat");
        std::vector<std::string> lines;
        std::string line;

        bool updated = false;

        auto now_tp = std::chrono::system_clock::now();
        uint64_t ts = (uint64_t)std::chrono::duration_cast<std::chrono::seconds>(
            now_tp.time_since_epoch()).count();

        while (std::getline(in, line)) {
            std::stringstream ss(line);

            std::string nid, ip;
            int port, ev;
            uint64_t old_ts;
            int old_hops = 1;

            ss >> nid >> ip >> port >> ev >> old_ts;
            if (!(ss >> old_hops)) old_hops = 1;

            if (nid == p.node_id && ip == p.ip && port == p.port) {

                // рџ”Ґ РІС‹Р±РёСЂР°РµРј Р»СѓС‡С€РёР№ РІР°СЂРёР°РЅС‚
                // РєСЂРёС‚РµСЂРёР№: РјРµРЅСЊС€Рµ hops РР›Р Р±РѕР»РµРµ СЃРІРµР¶РёР№

                if (hops < old_hops ||
                    (hops == old_hops && old_ts < ts)) {

                    std::stringstream newline;
                    newline << p.node_id << " "
                        << p.ip << " "
                        << p.port << " "
                        << evidence << " "
                        << ts << " "
                        << hops;

                    lines.push_back(newline.str());
                }
                else {
                    lines.push_back(line);
                }

                updated = true;
            }
            else {
                lines.push_back(line);
            }
        }

        in.close();

        if (!updated) {
            std::stringstream newline;
            newline << p.node_id << " "
                << p.ip << " "
                << p.port << " "
                << evidence << " "
                << ts << " "
                << hops;

            lines.push_back(newline.str());
        }

        std::ofstream out("softpeers.dat", std::ios::trunc);
        for (auto& l : lines) {
            out << l << "\n";
        }

        log_peer_event(p.node_id, p.ip, p.port, evidence);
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
        {
            std::ifstream in("softpeers.dat");
            std::string line;

            while (std::getline(in, line)) {
                std::stringstream ss(line);

                std::string nid, ip;
                int port, ev;
                uint64_t ts;
                int hops = 1;

                ss >> nid >> ip >> port >> ev >> ts;
                if (!(ss >> hops)) hops = 1;

                if (nid != id) continue;

                double score = calc_score(ev, ts, hops);

                if (score > best_score) {
                    best_score = score;
                    result = { nid, ip, port };
                    found = true;
                }
            }
        }

        return found;
    }

    // =========================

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

    transport.reply_packet(original.from,ack);

      //
      // 
   //    transport.send_packet(sender.ip,sender.port,identity.node_id,ack);


    }

    void send_peers(const Peer& p) {

        std::stringstream ss;

        for (auto& peer : peers) {
            ss << peer.node_id << " "
                << peer.ip << " "
                << peer.port << "\n";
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
    transport.reply_packet(p.node_id, pkt);
      //  transport.send_packet(p.ip, p.port, identity.node_id, pkt);
    }

    void handle_peers_payload(const std::string& payload) {

        std::stringstream ss(payload);
        std::string line;

        while (std::getline(ss, line)) {
            std::stringstream ls(line);

            Peer p;
            ls >> p.node_id >> p.ip >> p.port;

            if (!p.node_id.empty() &&
                p.node_id != node_id &&
                p.port != 0) {

                add_peer(p);
            }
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

                    save_peer(peer);
                }

                return;
            }
        }

        log("PEER_NEW", p.node_id + " " + p.ip + ":" + std::to_string(p.port));

        peers.push_back(p);
        save_peer(p);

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

        transport.reply_packet(p.node_id,hello);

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

        transport.reply_packet(mail.from, pkt);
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
        }

    

     //   routes.dump_routes();

        // рџ”Ґ СѓРІРµР»РёС‡РёРІР°РµРј hops СЃСЂР°Р·Сѓ РїСЂРё РїСЂРёС‘РјРµ
        int current_hops = p.hops + 1;

        // рџ”Ґ С„РёРєСЃРёСЂСѓРµРј Р·РЅР°РЅРёРµ Рѕ РЅРѕРґРµ С‡РµСЂРµР· hops
        update_soft_peer(sender, E_MEDIUM, current_hops);

        // HARD РѕР±РЅРѕРІР»СЏРµРј РєР°Рє С„Р°РєС‚ РїСЂСЏРјРѕРіРѕ РєРѕРЅС‚Р°РєС‚Р°
        if (p.hops == 0) {
            update_hard_peer(sender);
        }

        // =========================
        // ACK (РЅРµ СѓС‡Р°СЃС‚РІСѓРµС‚ РІ СЂР°СЃРїСЂРѕСЃС‚СЂР°РЅРµРЅРёРё Р·РЅР°РЅРёР№)
        // =========================
        if (p.category == "CONTROL" && p.type == "ACK") {
            std::string hello_peer_id;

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
            (p.category == "RELAY" && p.type != "RELAY_DATA");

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
            if (p.type == "RELAY_DATA") {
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

        if (p.category == "CONTROL" &&
            p.type == "BOOTSTRAP_REQUEST") {

            if (bootstrap_mode) {

                send_bootstrap_response(sender);
            }

            return;
        }

        if (p.category == "CONTROL" &&
            p.type == "BOOTSTRAP_RESPONSE") {

            handle_bootstrap_response(p.payload);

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
            handle_peers_payload(p.payload);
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
        std::ifstream in("peers.dat");
        std::string line;

        while (std::getline(in, line)) {
            std::stringstream ss(line);
            Peer p;
            ss >> p.node_id >> p.ip >> p.port;
            peers.push_back(p);
        }
    }

    std::vector<Peer> get_peers_list()
    {
        std::vector<Peer> result;

        std::ifstream in("peers.dat");
        std::string line;

        while (std::getline(in, line))
        {
            std::stringstream ss(line);

            Peer p;

            ss >> p.node_id
                >> p.ip
                >> p.port;

            if (!p.node_id.empty())
                result.push_back(p);
        }

        return result;
    }

    std::vector<RouteRecord> load_soft_routes()
    {
        std::vector<RouteRecord> result;

        std::ifstream in("softpeers.dat");
        std::string line;

        while (std::getline(in, line))
        {
            std::stringstream ss(line);

            RouteRecord rec;
            int evidence = 0;

            ss >> rec.node_id
                >> rec.ip
                >> rec.port
                >> evidence
                >> rec.timestamp;

            if (!(ss >> rec.hops)) {
                rec.hops = 1;
            }

            rec.evidence = evidence;
            rec.source = KnowledgeSource::SOFT;

            if (!rec.node_id.empty() &&
                !rec.ip.empty() &&
                rec.port != 0)
            {
                result.push_back(rec);
            }
        }

        return result;
    }

    void save_all_peers() {

        std::unordered_map<std::string, Peer> unique;

        for (auto& p : peers) {
            unique[p.node_id] = p; // РїРѕСЃР»РµРґРЅРёР№ РІС‹РёРіСЂС‹РІР°РµС‚
        }

        std::ofstream out("peers.dat", std::ios::trunc);

        for (auto& [id, p] : unique) {
            out << p.node_id << " "
                << p.ip << " "
                << p.port << "\n";
        }

        out.close();

        routes.load_hard(get_peers_list());
    }

    bool try_bootstrap()
    {
        //
        // Р—Р°РіСЂСѓР¶Р°РµРј bootstrap.dat
        //
        auto list = load_bootstrap();

        routes.load_bootstrap(list);
        routes.load_hard(get_peers_list());
        routes.load_soft(load_soft_routes());

        //
        // РќРµС‚ bootstrap-РјР°СЂС€СЂСѓС‚РѕРІ
        //
        if (list.empty())
        {
            return try_master(); // РїРѕРєР° Р·Р°РіР»СѓС€РєР°
        }

        std::vector<Peer> bootstrap_peers;

        for (const auto& b : list)
        {
            Peer p
            {
                b.node_id,
                b.ip,
                b.port
            };

            update_soft_peer(p, E_MEDIUM, 1);

            printf(
                "[BOOTSTRAP] %s %s:%u\n",
                p.node_id.c_str(),
                p.ip.c_str(),
                (unsigned)p.port
            );

            std::thread([this, p]() {
                if (!node_running) {
                    return;
                }

                send_bootstrap_request(p);
                }).detach();

            bootstrap_peers.push_back(p);
        }

        for (const auto& p : bootstrap_peers)
        {
            add_peer(p);
        }

        return true;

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

        update_soft_peer(p, E_MEDIUM, 1);

        add_peer(p);

        printf(
            "[MASTER] %s %s:%u\n",
            p.node_id.c_str(),
            p.ip.c_str(),
            (unsigned)p.port
        );

        send_bootstrap_request(p);

        return true;
    }


    void save_peer(const Peer& p) {

        std::ifstream in("peers.dat");
        std::vector<Peer> all;

        std::string line;
        bool exact_exists = false;

        while (std::getline(in, line)) {
            std::stringstream ss(line);
            Peer tmp;
            ss >> tmp.node_id >> tmp.ip >> tmp.port;

            if (tmp.node_id == p.node_id &&
                tmp.ip == p.ip &&
                tmp.port == p.port) {

                exact_exists = true;
            }

            if (!tmp.node_id.empty())
                all.push_back(tmp);
        }

        // рџ”Ґ РµСЃР»Рё С‚РѕС‡РЅС‹Р№ РґСѓР±Р»СЊ СѓР¶Рµ РµСЃС‚СЊ вЂ” РЅРёС‡РµРіРѕ РЅРµ РґРµР»Р°РµРј
        if (exact_exists) {
            routes.load_hard(get_peers_list());
            return;
        }

        bool updated = false;

        for (auto& e : all) {
            if (e.node_id == p.node_id) {
                e.ip = p.ip;
                e.port = p.port;
                updated = true;
            }
        }

        if (!updated)
            all.push_back(p);

        std::ofstream out("peers.dat", std::ios::trunc);
        for (auto& e : all) {
            out << e.node_id << " "
                << e.ip << " "
                << e.port << "\n";
        }

        out.close();

        routes.load_hard(get_peers_list());
    }
};
