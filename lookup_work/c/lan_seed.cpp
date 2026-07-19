#include "lan_seed.h"

#include <atomic>
#include <chrono>
#include <cstring>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_set>
#include <array>
#include <vector>

#include "net_platform.h"
#include "identity.h"

namespace
{
    constexpr int LAN_SEED_PORT = 40228;
    constexpr int LAN_SEED_INTERVAL_SECONDS = 5;

    std::mutex g_mutex;
    std::thread g_worker;
    std::thread g_scanner;
    std::atomic<bool> g_stop_requested{ false };
    socket_t g_socket = INVALID_SOCKET_FD;
    LanSeedStatus g_status;
    std::unordered_set<std::string> g_seen_cards;
    constexpr std::array<int, 20> SCAN_PORTS = {
        22, 53, 80, 443, 445, 554, 631, 1883, 3000, 5000,
        8000, 8080, 8443, 9100, 40127, 40128, 40129, 40130, 40227, 40228
    };

    void lan_log(const std::string& action, const std::string& detail);
    void set_last_error(const std::string& error);

    bool port_open(const std::string& ip, int port)
    {
        socket_t sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (sock == INVALID_SOCKET_FD) return false;
#ifdef _WIN32
        u_long mode = 1; ioctlsocket(sock, FIONBIO, &mode);
#else
        int flags = fcntl(sock, F_GETFL, 0); fcntl(sock, F_SETFL, flags | O_NONBLOCK);
#endif
        sockaddr_in target{}; target.sin_family = AF_INET; target.sin_port = htons(port);
        if (inet_pton(AF_INET, ip.c_str(), &target.sin_addr) != 1) { CLOSE_SOCKET(sock); return false; }
        int result = connect(sock, reinterpret_cast<sockaddr*>(&target), sizeof(target));
        if (result != 0) {
#ifdef _WIN32
            if (WSAGetLastError() != WSAEWOULDBLOCK) { CLOSE_SOCKET(sock); return false; }
#else
            if (errno != EINPROGRESS) { CLOSE_SOCKET(sock); return false; }
#endif
            fd_set writable; FD_ZERO(&writable); FD_SET(sock, &writable);
            timeval timeout{}; timeout.tv_usec = 250000;
            if (select(static_cast<int>(sock + 1), nullptr, &writable, nullptr, &timeout) != 1) { CLOSE_SOCKET(sock); return false; }
            int error = 0;
#ifdef _WIN32
            int length = sizeof(error);
#else
            socklen_t length = sizeof(error);
#endif
            getsockopt(sock, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &length);
            if (error != 0) { CLOSE_SOCKET(sock); return false; }
        }
        CLOSE_SOCKET(sock); return true;
    }

    std::string local_prefix()
    {
        char host[256] = {};
        if (gethostname(host, sizeof(host)) != 0) return {};
        addrinfo hints{}; hints.ai_family = AF_INET; hints.ai_socktype = SOCK_STREAM;
        addrinfo* addresses = nullptr;
        if (getaddrinfo(host, nullptr, &hints, &addresses) != 0) return {};
        std::string prefix;
        for (auto* item = addresses; item; item = item->ai_next) {
            auto* address = reinterpret_cast<sockaddr_in*>(item->ai_addr);
            const auto value = ntohl(address->sin_addr.s_addr);
            const int first = (value >> 24) & 255;
            const int second = (value >> 16) & 255;
            const bool private_lan = first == 10 || (first == 192 && second == 168) ||
                (first == 172 && second >= 16 && second <= 31);
            if (!private_lan) continue;
            prefix = std::to_string(first) + "." + std::to_string((value >> 16) & 255) + "." + std::to_string((value >> 8) & 255) + ".";
            break;
        }
        freeaddrinfo(addresses); return prefix;
    }

    std::string resolve_name(const std::string& ip)
    {
        sockaddr_in address{}; address.sin_family = AF_INET;
        inet_pton(AF_INET, ip.c_str(), &address.sin_addr);
        char host[NI_MAXHOST] = {};
        if (getnameinfo(reinterpret_cast<sockaddr*>(&address), sizeof(address), host, sizeof(host), nullptr, 0, NI_NAMEREQD) == 0)
            return host;
        return ip;
    }

    void scan_network()
    {
        const auto prefix = local_prefix();
        if (prefix.empty()) { set_last_error("local_ipv4_unavailable"); return; }
        std::atomic<int> next{1};
        std::vector<std::thread> workers;
        for (int worker = 0; worker < 48; ++worker) workers.emplace_back([&]() {
            while (!g_stop_requested) {
                const int last = next.fetch_add(1);
                if (last > 254) break;
                const std::string ip = prefix + std::to_string(last);
                LanScannedDevice device; device.ip = ip;
                for (int port : SCAN_PORTS) {
                    if (g_stop_requested) break;
                    if (port_open(ip, port)) device.open_ports.push_back(port);
                }
                std::lock_guard<std::mutex> lock(g_mutex);
                ++g_status.scan_completed;
                if (!device.open_ports.empty()) {
                    device.name = resolve_name(ip);
                    g_status.devices.push_back(std::move(device));
                    g_status.nearby_devices = g_status.devices.size();
                }
            }
        });
        for (auto& worker : workers) worker.join();
        lan_log("LAN_SCAN_DONE", "devices=" + std::to_string(get_lan_seed_status().devices.size()));
    }

    uint64_t unix_time_now()
    {
        return static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::system_clock::now().time_since_epoch()).count());
    }

    void lan_log(const std::string& action, const std::string& detail)
    {
        write_project_log(action, detail);
    }

    void set_last_error(const std::string& error)
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_status.state = "error";
        g_status.last_error = error;
    }

    socket_t create_udp_broadcast_socket(std::string& error)
    {
        socket_t sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);

        if (sock == INVALID_SOCKET_FD) {
            error = "socket_failed";
            return INVALID_SOCKET_FD;
        }

#ifdef _WIN32
        BOOL enabled = TRUE;
#else
        int enabled = 1;
#endif

        if (setsockopt(sock, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&enabled), sizeof(enabled)) != 0) {
            error = "setsockopt_broadcast_failed";
            CLOSE_SOCKET(sock);
            return INVALID_SOCKET_FD;
        }

        setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&enabled), sizeof(enabled));

        sockaddr_in local{};
        local.sin_family = AF_INET;
        local.sin_port = htons(LAN_SEED_PORT);
        local.sin_addr.s_addr = htonl(INADDR_ANY);

        if (bind(sock, reinterpret_cast<sockaddr*>(&local), sizeof(local)) != 0) {
            error = "bind_failed";
            CLOSE_SOCKET(sock);
            return INVALID_SOCKET_FD;
        }

        return sock;
    }

    std::string endpoint_to_string(const sockaddr_in& addr)
    {
        char ip[INET_ADDRSTRLEN] = {};
        inet_ntop(AF_INET, const_cast<in_addr*>(&addr.sin_addr), ip, sizeof(ip));
        return std::string(ip) + ":" + std::to_string(ntohs(addr.sin_port));
    }

    void remember_received_card(const std::string& card, const std::string& from)
    {
        if (card.rfind("2P2|", 0) != 0) {
            return;
        }

        std::lock_guard<std::mutex> lock(g_mutex);

        if (card == g_status.card) {
            return;
        }

        g_status.last_received_card = card;
        g_status.last_received_from = from;
        ++g_status.cards_received;

        g_seen_cards.insert(card);
        g_status.nearby_devices = static_cast<uint64_t>(g_seen_cards.size());

        lan_log("LAN_SEED_RECV", from + " " + card);
    }

    void lan_worker()
    {
        sockaddr_in broadcast{};
        broadcast.sin_family = AF_INET;
        broadcast.sin_port = htons(LAN_SEED_PORT);
        broadcast.sin_addr.s_addr = htonl(INADDR_BROADCAST);

        auto next_send = std::chrono::steady_clock::now();

        while (!g_stop_requested) {
            socket_t sock = INVALID_SOCKET_FD;
            std::string card;

            {
                std::lock_guard<std::mutex> lock(g_mutex);
                sock = g_socket;
                card = g_status.card;
            }

            if (sock == INVALID_SOCKET_FD) {
                break;
            }

            auto now = std::chrono::steady_clock::now();

            if (now >= next_send) {
                int sent = sendto(
                    sock,
                    card.data(),
                    static_cast<int>(card.size()),
                    0,
                    reinterpret_cast<sockaddr*>(&broadcast),
                    sizeof(broadcast));

                if (sent > 0) {
                    std::lock_guard<std::mutex> lock(g_mutex);
                    ++g_status.broadcasts_sent;
                    g_status.state = "broadcasting";
                    lan_log("LAN_SEED_SEND", card);
                }
                else {
                    set_last_error("sendto_failed");
                    lan_log("LAN_SEED_ERROR", "sendto_failed");
                }

                next_send = now + std::chrono::seconds(LAN_SEED_INTERVAL_SECONDS);
            }

            fd_set read_set;
            FD_ZERO(&read_set);
            FD_SET(sock, &read_set);

            timeval timeout{};
            timeout.tv_sec = 1;
            timeout.tv_usec = 0;

            int ready = select(static_cast<int>(sock + 1), &read_set, nullptr, nullptr, &timeout);

            if (ready > 0 && FD_ISSET(sock, &read_set)) {
                char buffer[512] = {};
                sockaddr_in from{};
#ifdef _WIN32
                int from_len = sizeof(from);
#else
                socklen_t from_len = sizeof(from);
#endif
                int received = recvfrom(
                    sock,
                    buffer,
                    sizeof(buffer) - 1,
                    0,
                    reinterpret_cast<sockaddr*>(&from),
                    &from_len);

                if (received > 0) {
                    buffer[received] = '\0';
                    remember_received_card(std::string(buffer, static_cast<std::size_t>(received)), endpoint_to_string(from));
                }
            }
        }
    }
}

std::string build_lan_seed_card(
    const std::string& node_id,
    const std::string& seed_url)
{
    return "2P2|" + node_id + "|" + seed_url;
}

bool start_lan_seed_advertising(
    const std::string& seed_url)
{
    stop_lan_seed_advertising();

    LanSeedStatus next_status;
    next_status.seed_url = seed_url;
    next_status.card = build_lan_seed_card(read_identity_node_id(), seed_url);
    next_status.port = LAN_SEED_PORT;

    if (seed_url.empty()) {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_status = next_status;
        g_status.state = "error";
        g_status.last_error = "seed_url_empty";
        lan_log("LAN_SEED_ERROR", g_status.last_error);
        return false;
    }

    std::string error;
    socket_t sock = create_udp_broadcast_socket(error);

    if (sock == INVALID_SOCKET_FD) {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_status = next_status;
        g_status.state = "error";
        g_status.last_error = error;
        lan_log("LAN_SEED_ERROR", error);
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_seen_cards.clear();
        g_socket = sock;
        g_status = next_status;
        g_status.broadcasting = true;
        g_status.state = "broadcasting";
        g_status.scan_completed = 0;
        g_status.devices.clear();
    }

    g_stop_requested = false;
    g_worker = std::thread(lan_worker);
    g_scanner = std::thread(scan_network);
    lan_log("LAN_SEED_START", next_status.card);
    return true;
}

void stop_lan_seed_advertising()
{
    g_stop_requested = true;

    socket_t sock = INVALID_SOCKET_FD;

    {
        std::lock_guard<std::mutex> lock(g_mutex);
        sock = g_socket;
        g_socket = INVALID_SOCKET_FD;
    }

    if (sock != INVALID_SOCKET_FD) {
        CLOSE_SOCKET(sock);
    }

    if (g_worker.joinable()) {
        g_worker.join();
    }
    if (g_scanner.joinable()) {
        g_scanner.join();
    }

    std::lock_guard<std::mutex> lock(g_mutex);

    if (g_status.broadcasting) {
        lan_log("LAN_SEED_STOP", g_status.seed_url);
    }

    g_status.broadcasting = false;

    if (g_status.state == "broadcasting") {
        g_status.state = "stopped";
    }
}

LanSeedStatus get_lan_seed_status()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_status;
}
