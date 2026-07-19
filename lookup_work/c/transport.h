// transport.h
#pragma once

#include "net_platform.h"

#include <thread>
#include <functional>
#include <iostream>
#include <string>
#include <vector>
#include <cstring>
#include <cstdlib>
#include <sstream>
#include <fstream>
#include <filesystem>
#include <chrono>
#include <unordered_map>
#include <unordered_set>
#include <mutex>
#include <memory>
#include <atomic>
#include "packet.h"
#include "serializer.h"
#include "artifact_store.h"
#include "routemanager.h"
#include "identity.h"
#include "crypto_envelope.h"
#include "crypto_state.h"

class Transport {
public:

    
    static constexpr uint64_t MAX_STREAM_SIZE =
        1024ull * 1024ull * 1024ull; // 1 GB

    
    static constexpr size_t STREAM_CHUNK_SIZE = 8192;

    int port;

    std::unordered_map<std::string, socket_t> tcp_connections;
    std::mutex tcp_mutex;
    std::unordered_map<socket_t, std::shared_ptr<std::mutex>> framed_send_locks;
    std::mutex framed_send_locks_mutex;

    std::unordered_map<std::string, socket_t> peer_sockets;
    std::unordered_map<socket_t, std::string> socket_peers;

    std::mutex peer_mutex;

    std::function<void(Packet)> on_packet_receive;
    std::unordered_set<socket_t> packet_readers;
    std::mutex reader_mutex;
    std::atomic<bool> listener_running{ false };
    socket_t listener_socket = INVALID_SOCKET_FD;
    std::thread listener_thread;

    void transport_log(const std::string& action, const std::string& detail)
    {
        write_project_log(action, detail);
    }

    // int client;

    Transport(int p)
        : port(p) {
    }

    ~Transport() {
        stop();
    }

    void wake_listener()
    {
        if (port == 0) {
            return;
        }

        socket_t sock = socket(AF_INET, SOCK_STREAM, 0);

        if (sock == INVALID_SOCKET_FD) {
            return;
        }

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);

        connect(sock, (sockaddr*)&addr, sizeof(addr));
        CLOSE_SOCKET(sock);
    }

    void stop()
    {
        listener_running = false;
        wake_listener();

        if (listener_socket != INVALID_SOCKET_FD) {
#ifdef _WIN32
            shutdown(listener_socket, SD_BOTH);
#else
            shutdown(listener_socket, SHUT_RDWR);
#endif
            CLOSE_SOCKET(listener_socket);
            listener_socket = INVALID_SOCKET_FD;
        }

        std::unordered_set<socket_t> sockets_to_close;

        {
            std::lock_guard<std::mutex> lock(tcp_mutex);
            for (auto& [key, sock] : tcp_connections) {
                sockets_to_close.insert(sock);
            }
            tcp_connections.clear();
        }

        {
            std::lock_guard<std::mutex> lock(peer_mutex);
            for (auto& [peer, sock] : peer_sockets) {
                sockets_to_close.insert(sock);
            }
            peer_sockets.clear();
            socket_peers.clear();
        }

        for (auto sock : sockets_to_close) {
            if (sock != INVALID_SOCKET_FD) {
#ifdef _WIN32
                shutdown(sock, SD_BOTH);
#else
                shutdown(sock, SHUT_RDWR);
#endif
                CLOSE_SOCKET(sock);
            }
        }

        if (listener_thread.joinable()) {
            listener_thread.detach();
        }
    }

    // =========================================================
    // send_all
    //
    
    // =========================================================
    bool send_all(
        socket_t sock,
        const char* data,
        size_t len)
    {
        size_t total = 0;

     //   std::cout << "[SEND ALL] where we go " << sock << "len" << len << std::endl;

        while (total < len) {

            int flags = 0;
#ifdef MSG_NOSIGNAL
            flags = MSG_NOSIGNAL;
#endif

            int sent = send(
                sock,
                data + total,
                (int)(len - total),
                flags);

            if (sent <= 0) {
                return false;
            }

            total += sent;
        }

        return true;
    }

    // =========================================================
    // recv_all
    //
  
    // =========================================================
    bool recv_all(
        socket_t sock,
        char* data,
        size_t len)
    {
        size_t total = 0;

        while (total < len) {

            int got = recv(
                sock,
                data + total,
                (int)(len - total),
                0);

            if (got <= 0) {
                return false;
            }

            total += got;


            

        }

        return true;
    }

    // =========================================================
    // send_string
    //
    
    // =========================================================
    bool send_string(
        socket_t sock,
        const std::string& s)
    {


        return send_all(
            sock,
            s.c_str(),
            s.size());
    }

    bool send_framed_packet(socket_t sock, const Packet& packet, bool force_weak = false)
    {
        const std::string data = serialize(force_weak
            ? crypto_wrap_packet_force_weak(packet)
            : crypto_wrap_packet(packet));
        const uint32_t len = htonl(static_cast<uint32_t>(data.size()));

        std::shared_ptr<std::mutex> socket_lock;
        {
            std::lock_guard<std::mutex> lock(framed_send_locks_mutex);
            auto& entry = framed_send_locks[sock];
            if (!entry) entry = std::make_shared<std::mutex>();
            socket_lock = entry;
        }

#ifdef _WIN32
        const DWORD send_timeout_ms = 5000;
        setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO,
            reinterpret_cast<const char*>(&send_timeout_ms), sizeof(send_timeout_ms));
#else
        const timeval send_timeout{ 5, 0 };
        setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &send_timeout, sizeof(send_timeout));
#endif

        std::lock_guard<std::mutex> lock(*socket_lock);
        return send_all(sock, reinterpret_cast<const char*>(&len), 4) &&
            send_all(sock, data.data(), data.size());
    }

    Packet build_recovery_required_ack(const Packet& original)
    {
        Packet ack;
        ack.version = 2;
        ack.id = original.to + "_" +
            std::to_string(static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count())) +
            "_" + std::to_string(std::rand() % 900000 + 100000);
        ack.from = original.to;
        ack.to = original.from;
        ack.category = "CONTROL";
        ack.type = "ACK_RECOVERY_REQUIRED";
        ack.timestamp = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());
        ack.ttl = 1;
        ack.hops = 0;
        ack.listen_port = port;
        ack.payload = "weak_after_strong";
        ack.payload_size = ack.payload.size();
        return ack;
    }

    void send_recovery_required_ack(socket_t sock, const Packet& original)
    {
        send_framed_packet(sock, build_recovery_required_ack(original), false);
        send_framed_packet(sock, build_recovery_required_ack(original), true);
    }

    std::string envelope_field(const std::string& payload, const std::string& name) const
    {
        std::istringstream input(payload);
        std::string line;
        const std::string prefix = name + ":";
        while (std::getline(input, line))
            if (line.rfind(prefix, 0) == 0) return line.substr(prefix.size());
        return "unknown";
    }

    bool is_substantive_packet(const Packet& p) const
    {
        return p.category == "DATA" ||
            p.category == "MAIL" ||
            p.category == "PACKAGE" ||
            p.category == "RELAY";
    }

    bool ensure_topsecure_strong_before_substantive(
        const std::string& node_id,
        const Packet& p,
        bool force_weak)
    {
        (void)force_weak;
        const bool crypto_negotiation =
            p.category == "CONTROL" &&
            (p.type == "CRYPTO_OFFER" ||
                p.type == "CRYPTO_ACCEPT" ||
                p.type == "CRYPTO_REKEY" ||
                p.type == "CRYPTO_BLOCK" ||
                p.type == "CRYPTO_BLOCK_ACK" ||
                p.type == "ACK_RECOVERY_REQUIRED");
        if (crypto_negotiation ||
            !crypto_valid_node_id(node_id) ||
            !CryptoState::instance().effective_topsecure(node_id)) {
            return true;
        }

        const auto state = CryptoState::instance().peer_state(node_id);
        if (state.outbound_strong && state.pending_word_hash.empty()) {
            return true;
        }

        const auto local_id = crypto_valid_node_id(p.from) ? p.from : read_identity_node_id();
        if (!crypto_valid_node_id(local_id)) {
            transport_log("CRYPTO_AUTO_STRONG_SKIP", "local_identity_missing peer=" + node_id);
            return true;
        }

        if (state.pending_word_hash.empty() &&
            !CryptoState::instance().set_secret_word(node_id, random_hex(32), 0, local_id)) {
            transport_log("CRYPTO_AUTO_STRONG_SKIP", "secret_prepare_failed peer=" + node_id);
            return true;
        }

        const auto peer = CryptoState::instance().peer_state(node_id);
        if (peer.pending_word_hash.empty()) {
            transport_log("CRYPTO_AUTO_STRONG_SKIP", "offer_missing peer=" + node_id);
            return true;
        }

        Packet offer;
        offer.version = 2;
        offer.id = local_id + "_" +
            std::to_string(static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count())) +
            "_" + std::to_string(std::rand() % 900000 + 100000);
        offer.from = local_id;
        offer.to = node_id;
        offer.category = "CONTROL";
        offer.type = "CRYPTO_OFFER";
        offer.timestamp = static_cast<std::uint64_t>(std::time(nullptr));
        offer.ttl = 2;
        offer.hops = 0;
        offer.listen_port = port;
        offer.payload = "offer:" + peer.pending_word_hash + "\n";
        offer.payload_size = offer.payload.size();

        const bool sent = reply_packet(node_id, offer, true);
        transport_log(sent ? "CRYPTO_AUTO_STRONG_OFFER" : "CRYPTO_AUTO_STRONG_PENDING",
            "peer=" + node_id);
        // TopSecure requests an upgrade, but never holds the original packet.
        // Until CRYPTO_ACCEPT arrives it continues over the valid weak channel.
        return true;
    }

    socket_t get_connection(const std::string& ip, int port)
    {
        std::string key = ip + ":" + std::to_string(port);

        {
            std::lock_guard<std::mutex> lock(tcp_mutex);
            auto it = tcp_connections.find(key);
            if (it != tcp_connections.end()) {
                return it->second;
            }
        }

        socket_t sock = socket(AF_INET, SOCK_STREAM, 0);
        if (sock == INVALID_SOCKET_FD) {
            return INVALID_SOCKET_FD;
        }

        
#ifdef _WIN32
        u_long mode = 1;
        ioctlsocket(sock, FIONBIO, &mode);
#else
        int flags = fcntl(sock, F_GETFL, 0);
        fcntl(sock, F_SETFL, flags | O_NONBLOCK);
#endif

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        if (inet_pton(AF_INET, ip.c_str(), &addr.sin_addr) <= 0) {
            CLOSE_SOCKET(sock);
            return INVALID_SOCKET_FD;
        }

    //    printf(
      //      "[TCP CONNECT] sock=%lld\n",
        //    (long long)sock
      //  );

        int ret = connect(sock, (sockaddr*)&addr, sizeof(addr));

        if (ret < 0) {
#ifdef _WIN32
            if (WSAGetLastError() != WSAEWOULDBLOCK) {
#else
            if (errno != EINPROGRESS) {
#endif
                CLOSE_SOCKET(sock);
                return INVALID_SOCKET_FD;
            }

            
            fd_set fdset;
            FD_ZERO(&fdset);
            FD_SET(sock, &fdset);
            struct timeval tv = { 3, 0 };

             
#ifdef _WIN32
            int select_sock = (int)sock;
#else
            int select_sock = sock;
#endif
            if (select(select_sock + 1, NULL, &fdset, NULL, &tv) != 1) {
                CLOSE_SOCKET(sock);
                return INVALID_SOCKET_FD;
            }

            int so_error;
            socklen_t len = sizeof(so_error);
            getsockopt(sock, SOL_SOCKET, SO_ERROR, (char*)&so_error, &len);
            if (so_error != 0) {
                CLOSE_SOCKET(sock);
                return INVALID_SOCKET_FD;
            }
            }

       
#ifdef _WIN32
        mode = 0;
        ioctlsocket(sock, FIONBIO, &mode);
#else
        fcntl(sock, F_SETFL, flags);
#endif

        {
            std::lock_guard<std::mutex> lock(tcp_mutex);
            tcp_connections[key] = sock;
        }

        transport_log("CONNECTION_OPEN", key);
        return sock;
        }

    void cache_incoming_connection(const std::string & ip, int port, socket_t sock) {
        
        std::string key = ip + ":" + std::to_string(port);
        std::lock_guard<std::mutex> lock(tcp_mutex);

        auto it = tcp_connections.find(key);
        if (it != tcp_connections.end() && it->second != sock) {
            CLOSE_SOCKET(it->second);
            transport_log("CONNECTION_REPLACE", key);
        }

        tcp_connections[key] = sock;
        transport_log("CONNECTION_IN", key);

   /*     printf(
            "[TCP ACCEPT] sock=%lld\n",
            (long long)sock
        );


        std::cout << "[TCP] Cached connection from " << key << std::endl;
        */
    }

    
    socket_t get_or_create_connection(const std::string & ip, int port) {
        
        socket_t sock = get_connection(ip, port);
        if (sock != INVALID_SOCKET_FD) {
            return sock;
        }

        
        std::lock_guard<std::mutex> lock(tcp_mutex);
        for (auto& [key, cached_sock] : tcp_connections) {
            if (key.find(ip + ":") == 0) {  
                return cached_sock;
            }
        }

        return INVALID_SOCKET_FD;
    }
    // =========================================================
    // SEND PACKET (identity-aware)
    // sender_id MUST be inside packet
    // =========================================================
    bool send_packet(const std::string & ip,
        int port,
        const std::string & sender_node_id,
        const Packet & p,
        bool force_weak = false)
    {
        
        std::string key = ip + ":" + std::to_string(port);
        socket_t sock = INVALID_SOCKET_FD;
     
        {
            std::lock_guard<std::mutex> lock(tcp_mutex);
            auto it = tcp_connections.find(key);
            if (it != tcp_connections.end()) {
                sock = it->second;
            }
        }

        
        if (sock == INVALID_SOCKET_FD) {
            sock = get_connection(ip, port);
            if (sock == INVALID_SOCKET_FD) return false;
            start_packet_reader(sock, ip, port);
        }

        Packet enriched = p;
        enriched.from = sender_node_id;

        if (!send_framed_packet(sock, enriched, force_weak))
        {
            
            forget_connection(sock);
            CLOSE_SOCKET(sock);
            return false;
        }
        return true;
    }

    void forget_connection(socket_t sock)
    {
        {
            std::lock_guard<std::mutex> lock(peer_mutex);
            auto it = socket_peers.find(sock);
            if (it != socket_peers.end()) {
                peer_sockets.erase(it->second);
                socket_peers.erase(it);
            }
        }

        {
            std::lock_guard<std::mutex> lock(tcp_mutex);
            for (auto it = tcp_connections.begin(); it != tcp_connections.end();) {
                if (it->second == sock) {
                    it = tcp_connections.erase(it);
                }
                else {
                    ++it;
                }
            }
        }

        routes.forget_socket(sock);

        {
            std::lock_guard<std::mutex> lock(reader_mutex);
            packet_readers.erase(sock);
        }

        {
            std::lock_guard<std::mutex> lock(framed_send_locks_mutex);
            auto it = framed_send_locks.find(sock);
            if (it != framed_send_locks.end() && it->second.use_count() == 1) {
                framed_send_locks.erase(it);
            }
        }
    }

    void bind_packet_socket(socket_t sock,
        const std::string& real_ip,
        int client_port,
        const Packet& p)
    {
        // The socket belongs to the immediate peer only. A forwarded packet keeps
        // its original `from`, so binding it would alias the origin to the relay.
        if (p.hops != 0) {
            return;
        }
        std::lock_guard<std::mutex> lock(peer_mutex);
        uint16_t route_port =
            (uint16_t)(p.listen_port != 0 ? p.listen_port : client_port);

        auto it = peer_sockets.find(p.from);
        if (it == peer_sockets.end()) {
            auto temp_it = socket_peers.find(sock);
            if (temp_it != socket_peers.end()) {
                peer_sockets.erase(temp_it->second);
            }

            peer_sockets[p.from] = sock;
            socket_peers[sock] = p.from;

            routes.remember_runtime(p.from, real_ip, route_port, sock);

        //  std::cout << "[ROUTE MANAGER] NEW " << p.from << " sock=" << sock << std::endl;
        }
        else if (it->second != sock) {
            auto old_sock_it = socket_peers.find(it->second);
            if (old_sock_it != socket_peers.end()) {
                socket_peers.erase(old_sock_it);
            }

            it->second = sock;
            socket_peers[sock] = p.from;

            routes.remember_runtime(p.from, real_ip, route_port, sock);
        }
    }

    void start_packet_reader(socket_t sock,
        const std::string& real_ip,
        int client_port)
    {
        {
            std::lock_guard<std::mutex> lock(reader_mutex);
            if (packet_readers.count(sock)) {
                return;
            }
            packet_readers.insert(sock);
        }

        std::thread([this, sock, real_ip, client_port]() {
            while (listener_running) {
                uint32_t net_len;
                if (!recv_all(sock, (char*)&net_len, 4)) {
                    break;
                }

                uint32_t data_len = ntohl(net_len);
                if (data_len == 0 || data_len > 64 * 1024 * 1024) {
                    break;
                }

                std::vector<char> buffer(data_len);
                if (!recv_all(sock, buffer.data(), data_len)) {
                    break;
                }

                std::string data_str(buffer.data(), data_len);
                Packet wire = deserialize(data_str);
                CryptoUnwrapResult unwrap = crypto_unwrap_packet_ex(wire);
                if (unwrap.recovery_required) {
                    transport_log("CRYPTO_DECRYPT_FAIL", "from=" + wire.from +
                        " level=" + envelope_field(wire.payload, "level") +
                        " epoch=" + envelope_field(wire.payload, "epoch") + " recovery=1");
                    send_recovery_required_ack(sock, wire);
                    continue;
                }
                if (unwrap.packet.category == "CRYPTO" && unwrap.packet.type == "ENVELOPE") {
                    transport_log("CRYPTO_DECRYPT_FAIL", "from=" + wire.from +
                        " level=" + envelope_field(wire.payload, "level") +
                        " epoch=" + envelope_field(wire.payload, "epoch") + " recovery=0");
                    continue;
                }
                Packet p = unwrap.packet;
/*
                std::cout
                    << "[REPLY TX] type="
                    << p.type
                    << " from="
                    << p.from
                    << std::endl;
                */
                bind_packet_socket(sock, real_ip, client_port, p);

                p.from_ip = real_ip;
                p.from_port = client_port;

                if (on_packet_receive) {
                    on_packet_receive(p);
                }
            }

            forget_connection(sock);

            if (listener_running) {
                CLOSE_SOCKET(sock);
            }
            }).detach();
    }

    // =========================================================
    // REPLY PACKET (identity only)
    // =========================================================
    bool reply_packet(
        const std::string& node_id,
        const Packet& p,
        bool force_weak = false)
    {
        if (!ensure_topsecure_strong_before_substantive(node_id, p, force_weak)) {
            return false;
        }
/*
        std::cout
            << "[REPLY RM FIRST] node="
            << node_id
            << std::endl;
            */
        socket_t sock = INVALID_SOCKET_FD;

        // ==========================================
        // 1. Новый механизм через RouteManager
        // ==========================================

        if (routes.find_runtime_socket(
            node_id,
            sock))
        {
        }
        else
        {
            // Prefer the connection opened by the peer. Phone nodes are often
            // behind NAT, so dialing their advertised endpoint can block and
            // fail even though a healthy inbound channel already exists.
            {
                std::lock_guard<std::mutex> lock(peer_mutex);
                auto connected = peer_sockets.find(node_id);
                if (connected != peer_sockets.end()) {
                    sock = connected->second;
                }
            }

            RouteRecord route;
            if (sock == INVALID_SOCKET_FD &&
                routes.find_node(node_id, route) &&
                !route.ip.empty() &&
                route.port != 0)
            {
                Packet outbound = p;
                if (outbound.to.empty()) {
                    outbound.to = node_id;
                }

                std::string sender =
                    outbound.from.empty()
                    ? std::string("unknown")
                    : outbound.from;
/*
                std::cout
                    << "[REPLY ROUTE FALLBACK] node="
                    << node_id
                    << " "
                    << route.ip
                    << ":"
                    << route.port
                    << std::endl;
                */
                if (send_packet(
                    route.ip,
                    route.port,
                    sender,
                    outbound)) {
                    return true;
                }
            }

            // ======================================
            // 2. Старый механизм
            // ======================================

            if (sock == INVALID_SOCKET_FD) {
            std::lock_guard<std::mutex>
                lock(peer_mutex);

            auto it =
                peer_sockets.find(node_id);

            if (it == peer_sockets.end())
            {
                std::string temp_id =
                    p.from_ip
                    + ":"
                    + std::to_string(
                        p.from_port);

                auto temp_it =
                    peer_sockets.find(
                        temp_id);

                if (temp_it ==
                    peer_sockets.end())
                {
                    return false;
                }

                sock = temp_it->second;

                peer_sockets[node_id] =
                    sock;

                peer_sockets.erase(
                    temp_it);

            }
            else
            {
                sock = it->second;
            }
            }
        }

        if (sock == INVALID_SOCKET_FD)
        {
            return false;
        }

        Packet outbound = p;
        if (outbound.to.empty()) {
            outbound.to = node_id;
        }

        bool result =
            send_framed_packet(sock, outbound, force_weak);

        return result;
    }

    // =========================================================
    // DELIVER TO NODE
    //
    // Universal first-hop delivery:
    // 1. try an already known reply/runtime channel
    // 2. try RouteManager lookup + send_packet()
    // =========================================================
    bool deliver_to_node(
        const std::string& node_id,
        const Packet& p)
    {
        if (node_id.empty()) {
            return false;
        }

        Packet outbound = p;

        if (outbound.to.empty()) {
            outbound.to = node_id;
        }

        if (reply_packet(node_id, outbound)) {
            return true;
        }

        RouteRecord route;

        if (!routes.find_node(node_id, route) ||
            route.ip.empty() ||
            route.port == 0)
        {
            return false;
        }

        const std::string sender =
            outbound.from.empty()
            ? std::string("unknown")
            : outbound.from;

        return send_packet(
            route.ip,
            route.port,
            sender,
            outbound);
    }

    bool reply_packet_by_ip_port(const std::string & ip, int port, const Packet & p) {
        std::string temp_id = ip + ":" + std::to_string(port);
        socket_t sock = INVALID_SOCKET_FD;

        {
            std::lock_guard<std::mutex> lock(peer_mutex);
            auto it = peer_sockets.find(temp_id);
            if (it != peer_sockets.end()) {
                sock = it->second;
            }
        }

        if (sock == INVALID_SOCKET_FD) {
            sock = get_connection(ip, port);
            if (sock == INVALID_SOCKET_FD) {
                return false;
            }
            {
                std::lock_guard<std::mutex> lock(peer_mutex);
                peer_sockets[temp_id] = sock;
                socket_peers[sock] = temp_id;
            }
        }

        bool result = send_framed_packet(sock, p);

        return result;
    }


    // =========================================================
    // send_file_stream
    //
    // TCP STREAM transport Р Т‘Р В»РЎРЏ Р С”РЎР‚РЎС“Р С—Р Р…РЎвЂ№РЎвЂ¦ Р В±Р С‘Р Р…Р В°РЎР‚Р Р…Р С‘Р С”Р С•Р Р†.
    //
    // Р ВРЎРѓР С—Р С•Р В»РЎРЉР В·РЎС“Р ВµРЎвЂљРЎРѓРЎРЏ:
    // - artifact transfer
    // - binary replication
    // - museum synchronization
    //
    // Stream protocol:
    //
    // NOO/1 STREAM
    // hash=...
    // size=...
    // chunk-size=8192
    // offset=0
    //
    // [binary stream]
    //
    // =========================================================
    bool send_file_stream(
        const std::string & ip,
        int port,
        const std::string & filepath,
        const Artifact & a,
        const std::string& sender_node_id = "",
        int sender_listen_port = 0)
    {
        socket_t sock =
            socket(AF_INET, SOCK_STREAM, 0);

        if (sock == INVALID_SOCKET_FD)
            return false;

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);

        if (inet_pton(
            AF_INET,
            ip.c_str(),
            &addr.sin_addr) <= 0)
        {
            CLOSE_SOCKET(sock);
            return false;
        }

        if (connect(
            sock,
            (sockaddr*)&addr,
            sizeof(addr)) < 0)
        {
            CLOSE_SOCKET(sock);
            return false;
        }

        std::stringstream hs;

        hs << "NOO/1 STREAM\n";
        hs << "hash=" << a.hash << "\n";
        hs << "name=" << a.name << "\n";
        hs << "size=" << a.size << "\n";
        hs << "platform=" << a.platform << "\n";
        hs << "arch=" << a.architecture << "\n";
        hs << "timestamp=" << a.timestamp << "\n";
        hs << "source=" << a.source_node_id << "\n";
        hs << "from=" << sender_node_id << "\n";
        hs << "listen_port=" << sender_listen_port << "\n";

        
        hs << "chunk-size=" << STREAM_CHUNK_SIZE << "\n";
        hs << "offset=0\n";

        hs << "\n";

        std::string header = hs.str();

        if (!send_string(sock, header)) {

            CLOSE_SOCKET(sock);
            return false;
        }

        std::ifstream in(
            filepath,
            std::ios::binary);

        if (!in.good()) {

            CLOSE_SOCKET(sock);
            return false;
        }

        char buffer[STREAM_CHUNK_SIZE];

        while (in.good()) {

            in.read(
                buffer,
                sizeof(buffer));

            std::streamsize got =
                in.gcount();

            if (got <= 0)
                break;

            if (!send_all(
                sock,
                buffer,
                (size_t)got))
            {
                CLOSE_SOCKET(sock);
                return false;
            }
        }

        CLOSE_SOCKET(sock);

        return true;
    }

    // =========================================================
    // read_stream_header
    //
    
    // =========================================================
    bool read_stream_header(
        socket_t client,
        std::string & header,
        std::string & initial_body)
    {
        char buffer[1024];

        while (header.find("\n\n")
            == std::string::npos)
        {
            int got = recv(
                client,
                buffer,
                sizeof(buffer),
                0);

            if (got <= 0)
                return false;

            header.append(buffer, got);

            size_t split = header.find("\n\n");

            if (split != std::string::npos) {
                initial_body = header.substr(split + 2);
                header = header.substr(0, split + 2);
                return true;
            }
            
            
            if (header.size() > 64 * 1024) {
                return false;
            }
        }

        return true;
    }

    // =========================================================
    // handle_package_stream
    
    // FIXES:
    // - buffered header receive
    // - protocol magic/version
    // - stream size validation
    // - chunk protocol placeholders
    //
    // =========================================================
    void handle_package_stream(
        socket_t client,
        const std::string& real_ip,
        int client_port)
    {
        std::string header;
        std::string initial_body;

        if (!read_stream_header(
            client,
            header,
            initial_body))
        {
            return;
        }

        std::stringstream hs(header);

        std::string first_line;

        std::getline(hs, first_line);

        if (first_line != "NOO/1 STREAM") {
            transport_log("STREAM_ERROR", "invalid_magic");
            return;
        }

        std::string line;

        Artifact a;
        std::string from_node_id;
        int listen_port = 0;

        uint64_t offset = 0;
        uint64_t chunk_size =
            STREAM_CHUNK_SIZE;

        while (std::getline(hs, line)) {

            size_t pos = line.find('=');

            if (pos == std::string::npos)
                continue;

            std::string key =
                line.substr(0, pos);

            std::string value =
                line.substr(pos + 1);

            if (key == "hash") {

                a.hash = value;
            }
            else if (key == "name") {

                a.name = value;
            }
            else if (key == "size") {

                a.size =
                    std::strtoull(
                        value.c_str(),
                        nullptr,
                        10);
            }
            else if (key == "platform") {

                a.platform = value;
            }
            else if (key == "arch") {

                a.architecture = value;
            }
            else if (key == "timestamp") {

                a.timestamp =
                    std::strtoull(
                        value.c_str(),
                        nullptr,
                        10);
            }
            else if (key == "source") {

                a.source_node_id = value;
            }
            else if (key == "from") {

                from_node_id = value;
            }
            else if (key == "listen_port") {

                listen_port = std::atoi(value.c_str());
            }
            else if (key == "offset") {

                offset =
                    std::strtoull(
                        value.c_str(),
                        nullptr,
                        10);
            }
            else if (key == "chunk-size") {

                chunk_size =
                    std::strtoull(
                        value.c_str(),
                        nullptr,
                        10);
            }
        }

        if (a.hash.empty())
            return;

        if (!from_node_id.empty() && listen_port != 0)
        {
            routes.remember_runtime(
                from_node_id,
                real_ip,
                (uint16_t)listen_port,
                INVALID_SOCKET_FD);
        }

        // =====================================================
        // FIX #3
        // size validation
        // =====================================================

        if (a.size == 0 ||
            a.size > MAX_STREAM_SIZE)
        {
            transport_log("STREAM_ERROR", "invalid_size " + std::to_string(a.size));
            return;
        }

        if (offset > a.size) {
            transport_log("STREAM_ERROR", "invalid_offset " + std::to_string(offset));
            return;
        }

        if (chunk_size == 0 ||
            chunk_size > 1024 * 1024)
        {
            transport_log("STREAM_ERROR", "invalid_chunk_size");
            return;
        }

        std::filesystem::create_directories(
            "./museum");

        a.local_path =
            (
                std::filesystem::path("./museum")
                / a.hash
                ).string();

        std::ofstream out(
            a.local_path,
            std::ios::binary);

        if (!out.good())
            return;

        uint64_t total = offset;

        if (!initial_body.empty()) {
            size_t initial_size =
                (size_t)std::min<uint64_t>(
                    initial_body.size(),
                    a.size - total);

            out.write(
                initial_body.data(),
                initial_size);

            total += initial_size;
        }

        std::vector<char> buffer(chunk_size);

        while (total < a.size) {

            uint64_t remain =
                a.size - total;

            size_t want =
                (size_t)std::min<uint64_t>(
                    remain,
                    chunk_size);

            int got = recv(
                client,
                buffer.data(),
                (int)want,
                0);

            if (got <= 0)
                break;

            out.write(
                buffer.data(),
                got);

            total += got;
        }

        out.close();

        if (total != a.size) {
            std::filesystem::remove(a.local_path);
            transport_log(
                "STREAM_ERROR",
                "incomplete " + a.hash + " " +
                std::to_string(total) + "/" + std::to_string(a.size));
            return;
        }

        // TODO:
        // future hash verification
        // future resume support
        // future chunk acknowledgements

        save_artifact(a);
        transport_log(
            "PACKAGE_STREAM_RECEIVED",
            a.hash + " " + std::to_string(total) + " bytes");
    }

    
    // =========================================================
    // try_start_listener
    //
   
    // - Packet transport
    // - Binary stream transport
    //
    // =========================================================
    bool try_start_listener(
        std::function<void(Packet)> on_receive)
    {
        on_packet_receive = on_receive;

        socket_t server_fd =
            socket(AF_INET, SOCK_STREAM, 0);

        if (server_fd == INVALID_SOCKET_FD) {
            return false;
        }

#ifdef _WIN32
        BOOL opt = TRUE;
        setsockopt(
            server_fd,
            SOL_SOCKET,
            SO_EXCLUSIVEADDRUSE,
            (char*)&opt,
            sizeof(opt));
#elif defined(__FreeBSD__)
        
        int opt = 1;
        setsockopt(
            server_fd,
            SOL_SOCKET,
            SO_REUSEPORT,
            &opt,
            sizeof(opt));
        
        setsockopt(
            server_fd,
            SOL_SOCKET,
            SO_REUSEADDR,
            &opt,
            sizeof(opt));
#else
        
        int opt = 1;
        setsockopt(
            server_fd,
            SOL_SOCKET,
            SO_REUSEADDR,
            &opt,
            sizeof(opt));
#endif

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        addr.sin_addr.s_addr = INADDR_ANY;

        if (bind(
            server_fd,
            (sockaddr*)&addr,
            sizeof(addr)) < 0)
        {
            CLOSE_SOCKET(server_fd);
            return false;
        }

        if (listen(server_fd, 10) < 0) {

            CLOSE_SOCKET(server_fd);
            return false;
        }

        listener_socket = server_fd;
        listener_running = true;

      //  std::cout
        //    << "[TRANSPORT] Listening on port "
       //     << port
      //      << std::endl;

        listener_thread = std::thread([this,
            server_fd,
            on_receive]()
            {
                while (listener_running) {

                    sockaddr_in client_addr{};

#ifdef _WIN32

                    int len =
                        sizeof(client_addr);

#else

                    socklen_t len =
                        sizeof(client_addr);

#endif

                    socket_t client =
                        accept(
                            server_fd,
                            (sockaddr*)&client_addr,
                            &len);



                    if (client
                        == INVALID_SOCKET_FD)
                    {
                        if (!listener_running) {
                            break;
                        }

                        continue;
                    }

                    if (!listener_running) {
                        CLOSE_SOCKET(client);
                        break;
                    }

                    char ip[INET_ADDRSTRLEN];
                    inet_ntop(AF_INET, &client_addr.sin_addr, ip, sizeof(ip));
                    std::string real_ip = ip;
                    int client_port = ntohs(client_addr.sin_port);

                    char probe[64] = { 0 };

                    int peeked = recv(
                        client,
                        probe,
                        sizeof(probe),
                        MSG_PEEK);

                    if (peeked > 0) {

                        std::string probe_str(
                            probe,
                            peeked);

                        if (probe_str.find(
                            "NOO/1 STREAM") == 0)
                        {
                            handle_package_stream(
                                client,
                                real_ip,
                                client_port);

                            CLOSE_SOCKET(client);

                            continue;
                        }
                    }

                    {
                        std::lock_guard<std::mutex> lock(peer_mutex);
                        
                        std::string temp_id = real_ip + ":" + std::to_string(client_port);
                        peer_sockets[temp_id] = client;
                        socket_peers[client] = temp_id;

                  
                    }




                    
                    cache_incoming_connection(real_ip, client_port, client);
                    

                    std::thread([this, client, real_ip, client_port, on_receive]() {
                        while (listener_running) {
                            uint32_t net_len;
                            if (!recv_all(client, (char*)&net_len, 4)) {
                                break;  
                            }
                            uint32_t data_len = ntohl(net_len);
                            if (data_len == 0 || data_len > 64 * 1024 * 1024) {
                                break;
                            }
                            std::vector<char> buffer(data_len);
                            if (!recv_all(client, buffer.data(), data_len)) {
                                break;
                            }
                            std::string data_str(buffer.data(), data_len);
                            Packet wire = deserialize(data_str);
                            CryptoUnwrapResult unwrap = crypto_unwrap_packet_ex(wire);
                            if (unwrap.recovery_required) {
                                transport_log("CRYPTO_DECRYPT_FAIL", "from=" + wire.from +
                                    " level=" + envelope_field(wire.payload, "level") +
                                    " epoch=" + envelope_field(wire.payload, "epoch") + " recovery=1");
                                send_recovery_required_ack(client, wire);
                                continue;
                            }
                            if (unwrap.packet.category == "CRYPTO" && unwrap.packet.type == "ENVELOPE") {
                                transport_log("CRYPTO_DECRYPT_FAIL", "from=" + wire.from +
                                    " level=" + envelope_field(wire.payload, "level") +
                                    " epoch=" + envelope_field(wire.payload, "epoch") + " recovery=0");
                                continue;
                            }
                            Packet p = unwrap.packet;

                         //   std::cout
                         //       << "[REPLY TX] type="
                         //       << p.type
                         //       << " from="
                         //       << p.from
                        //        << std::endl;

                            if (p.hops == 0) {
                                std::lock_guard<std::mutex> lock(peer_mutex);
                                

                                auto it = peer_sockets.find(p.from);
                                if (it == peer_sockets.end()) {
                                    // Нет записи — создаём новую
                                    auto temp_it = socket_peers.find(client);
                                    if (temp_it != socket_peers.end()) {
                                        peer_sockets.erase(temp_it->second);
                                    }
                                    peer_sockets[p.from] = client;
                                    socket_peers[client] = p.from;

                                    uint16_t route_port =
                                        (uint16_t)(p.listen_port != 0 ? p.listen_port : client_port);

                                    routes.remember_runtime(p.from, real_ip, route_port, client);

                                }
                                else if (it->second != client) {
                                    // ЗАПИСЬ УЖЕ ЕСТЬ, НО С ДРУГИМ СОКЕТОМ
                                    // Это может быть проблема: старый сокет мёртв, а новый живой

                                    // Удаляем старую связь
                                    auto old_sock_it = socket_peers.find(it->second);
                                    if (old_sock_it != socket_peers.end()) {
                                        socket_peers.erase(old_sock_it);
                                    }

                                    // Обновляем
                                    it->second = client;
                                    socket_peers[client] = p.from;

                                    // ВАЖНО: обновляем RouteManager даже если запись уже была
                                    uint16_t route_port =
                                        (uint16_t)(p.listen_port != 0 ? p.listen_port : client_port);

                                    routes.remember_runtime(p.from, real_ip, route_port, client);
                                }




                                



                            }

                            p.from_ip = real_ip;
                            p.from_port = client_port;
                            on_receive(p);

                            
                        }

                        
                        forget_connection(client);

                        if (listener_running) {
                            CLOSE_SOCKET(client);
                        }
                        }).detach();
                }

            });

        return true;
    }

    bool send_packet_to_listening_port(const std::string & ip, int listening_port, const Packet & p) {
        
        std::string key = ip + ":" + std::to_string(listening_port);
        socket_t sock = INVALID_SOCKET_FD;

        
        {
            std::lock_guard<std::mutex> lock(tcp_mutex);
            auto it = tcp_connections.find(key);
            if (it != tcp_connections.end()) {
                sock = it->second;
            }
        }

        
        if (sock == INVALID_SOCKET_FD) {
            sock = socket(AF_INET, SOCK_STREAM, 0);
            if (sock == INVALID_SOCKET_FD) {
                return false;
            }

            sockaddr_in addr{};
            addr.sin_family = AF_INET;
            addr.sin_port = htons(listening_port);
            if (inet_pton(AF_INET, ip.c_str(), &addr.sin_addr) <= 0) {
                CLOSE_SOCKET(sock);
                return false;
            }

            
#ifdef _WIN32
            u_long mode = 1;
            ioctlsocket(sock, FIONBIO, &mode);
#else
            int flags = fcntl(sock, F_GETFL, 0);
            fcntl(sock, F_SETFL, flags | O_NONBLOCK);
#endif


        //    printf(
        //        "[TCP CONNECT] sock=%lld\n",
        //        (long long)sock
        //    );

            int ret = connect(sock, (sockaddr*)&addr, sizeof(addr));

            if (ret < 0) {
#ifdef _WIN32
                if (WSAGetLastError() != WSAEWOULDBLOCK) {
#else
                if (errno != EINPROGRESS) {
#endif
                    CLOSE_SOCKET(sock);
                    return false;
                }

                fd_set fdset;
                FD_ZERO(&fdset);
                FD_SET(sock, &fdset);
                struct timeval tv = { 3, 0 };

#ifdef _WIN32
                int select_sock = (int)sock;
#else
                int select_sock = sock;
#endif
                if (select(select_sock + 1, NULL, &fdset, NULL, &tv) != 1) {
                    CLOSE_SOCKET(sock);
                    return false;
                }

                int so_error;
                socklen_t len = sizeof(so_error);
                getsockopt(sock, SOL_SOCKET, SO_ERROR, (char*)&so_error, &len);
                if (so_error != 0) {
                    CLOSE_SOCKET(sock);
                    return false;
                }
                }

#ifdef _WIN32
            mode = 0;
            ioctlsocket(sock, FIONBIO, &mode);
#else
            fcntl(sock, F_SETFL, flags);
#endif

            
            {
                std::lock_guard<std::mutex> lock(tcp_mutex);
                tcp_connections[key] = sock;
            }

            transport_log("CONNECTION_OPEN", key);
            }

        
        return send_framed_packet(sock, p);
        }
    };
