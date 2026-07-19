#include "relay.h"

#include <atomic>
#include <algorithm>
#include <chrono>
#include <utility>
#include <iostream>
#include <fstream>
#ifndef _WIN32
#include <netdb.h>
#endif

namespace {
std::atomic<uint64_t> g_relay_counter{0};
}

const char* relay_tunnel_state_name(RelayTunnelState state)
{
    switch (state) {
    case RelayTunnelState::Offline: return "OFFLINE";
    case RelayTunnelState::Online: return "ONLINE";
    case RelayTunnelState::Ready: return "READY";
    case RelayTunnelState::RequestSent: return "REQUEST_SENT";
    case RelayTunnelState::RequestReceived: return "REQUEST_RECEIVED";
    case RelayTunnelState::TunnelApproved: return "TUNNEL_APPROVED";
    case RelayTunnelState::TunnelActive: return "TUNNEL_ACTIVE";
    case RelayTunnelState::TunnelRejected: return "TUNNEL_REJECTED";
    case RelayTunnelState::TunnelCancelledByUs: return "TUNNEL_CANCELLED_BY_US";
    case RelayTunnelState::TunnelCancelledByPeer: return "TUNNEL_CANCELLED_BY_PEER";
    case RelayTunnelState::TunnelClosed: return "TUNNEL_CLOSED";
    case RelayTunnelState::Error: return "ERROR";
    }
    return "ERROR";
}

const char* relay_direction_name(RelayDirection direction)
{
    return direction == RelayDirection::UsePeerAsRelay
        ? "Use this node"
        : "Allow this node";
}

RelayService::RelayService(std::string local_node_id)
    : local_node_id_(std::move(local_node_id))
{
}

void RelayService::set_local_node_id(std::string node_id)
{
    std::unique_lock<std::mutex> lock(mutex_);
    local_node_id_ = std::move(node_id);
}

void RelayService::set_packet_sender(PacketSender sender)
{
    std::lock_guard<std::mutex> lock(mutex_);
    sender_ = std::move(sender);
}

void RelayService::start()
{
    load_permissions();
    std::lock_guard<std::mutex> lock(mutex_);
    running_ = true;
    // The visible Start Relay action is the owner's explicit consent to act
    // as an exit for already-approved peers.
    exit_enabled_ = true;
}

void RelayService::stop()
{
    stop_socks5();
    close_all_sessions(true);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        running_ = false;
        exit_enabled_ = false;
    }
}

bool RelayService::is_running() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return running_;
}

void RelayService::enable_exit(bool enabled)
{
    std::lock_guard<std::mutex> lock(mutex_);
    exit_enabled_ = enabled;
}

bool RelayService::exit_enabled() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return exit_enabled_;
}

void RelayService::set_max_sessions(std::size_t n)
{
    std::lock_guard<std::mutex> lock(mutex_);
    max_sessions_ = n;
}

void RelayService::set_bandwidth_limit(std::size_t bytes_per_second)
{
    std::lock_guard<std::mutex> lock(mutex_);
    bandwidth_limit_ = bytes_per_second;
}

bool RelayService::request_tunnel(const std::string& peer)
{
    if (peer.empty() || peer == local_node_id_) return false;
    const std::string id = make_relay_id(local_node_id_);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!running_ || !sender_) return false;
        tunnels_[id] = {peer, id, RelayDirection::UsePeerAsRelay,
            local_node_id_, peer, RelayTunnelState::RequestSent, now_seconds(), {}};
    }
    send_control(peer, "RELAY_REQUEST", id);
    return true;
}

bool RelayService::approve_tunnel(const std::string& peer)
{
    RelayTunnelInfo info;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = std::find_if(tunnels_.begin(), tunnels_.end(), [&](const auto& item) {
            return item.second.peer_node_id == peer &&
                item.second.direction == RelayDirection::AllowPeerToUseThisNode &&
                item.second.state == RelayTunnelState::RequestReceived;
        });
        if (!running_ || it == tunnels_.end()) return false;
        it->second.state = RelayTunnelState::TunnelActive;
        it->second.changed_at = now_seconds();
        it->second.reason.clear();
        info = it->second;
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        permitted_clients_.insert(peer);
    }
    save_permissions();
    send_control(peer, "RELAY_APPROVE", info.relay_id);
    return true;
}

bool RelayService::allow_permission(const std::string& peer)
{
    if (peer.empty() || peer == local_node_id_) return false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        permitted_clients_.insert(peer);
    }
    save_permissions();
    return true;
}

bool RelayService::revoke_permission(const std::string& peer)
{
    bool removed = false;
    std::vector<std::string> closed_relays;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        removed = permitted_clients_.erase(peer) != 0;
        for (auto& item : tunnels_) {
            RelayTunnelInfo& tunnel = item.second;
            if (tunnel.peer_node_id == peer &&
                tunnel.direction == RelayDirection::AllowPeerToUseThisNode &&
                tunnel.state == RelayTunnelState::TunnelActive) {
                tunnel.state = RelayTunnelState::TunnelClosed;
                tunnel.changed_at = now_seconds();
                tunnel.reason = "permission revoked";
                closed_relays.push_back(tunnel.relay_id);
            }
        }
    }
    if (removed) save_permissions();
    for (const std::string& relay_id : closed_relays) {
        send_control(peer, "RELAY_CLOSE", relay_id, "permission revoked");
    }
    return removed || !closed_relays.empty();
}

bool RelayService::reject_tunnel(const std::string& peer, const std::string& reason)
{
    RelayTunnelInfo info;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = std::find_if(tunnels_.begin(), tunnels_.end(), [&](const auto& item) {
            return item.second.peer_node_id == peer &&
                item.second.direction == RelayDirection::AllowPeerToUseThisNode &&
                item.second.state == RelayTunnelState::RequestReceived;
        });
        if (!running_ || it == tunnels_.end()) return false;
        it->second.state = RelayTunnelState::TunnelRejected;
        it->second.changed_at = now_seconds();
        it->second.reason = reason;
        info = it->second;
    }
    send_control(peer, "RELAY_REJECT", info.relay_id, reason);
    return true;
}

bool RelayService::cancel_tunnel(const std::string& peer)
{
    RelayTunnelInfo info;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = std::find_if(tunnels_.begin(), tunnels_.end(), [&](const auto& item) {
            return item.second.peer_node_id == peer &&
                item.second.direction == RelayDirection::UsePeerAsRelay &&
                item.second.state == RelayTunnelState::RequestSent;
        });
        if (!running_ || it == tunnels_.end()) return false;
        it->second.state = RelayTunnelState::TunnelCancelledByUs;
        it->second.changed_at = now_seconds();
        info = it->second;
    }
    send_control(peer, "RELAY_CANCEL", info.relay_id);
    return true;
}

bool RelayService::close_tunnel(const std::string& peer, RelayDirection direction)
{
    RelayTunnelInfo info;
    std::vector<std::string> session_ids;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = std::find_if(tunnels_.begin(), tunnels_.end(), [&](const auto& item) {
            return item.second.peer_node_id == peer && item.second.direction == direction &&
                item.second.state == RelayTunnelState::TunnelActive;
        });
        if (!running_ || it == tunnels_.end()) return false;
        it->second.state = RelayTunnelState::TunnelClosed;
        it->second.changed_at = now_seconds();
        info = it->second;
        for (const auto& [id, session] : sessions_) {
            if (session->relay_id == info.relay_id) session_ids.push_back(id);
        }
    }
    for (const std::string& id : session_ids) close_session(id, true);
    send_control(peer, "RELAY_CLOSE", info.relay_id);
    return true;
}

bool RelayService::open_tcp(const std::string& exit, const std::string& host, int port, std::string* session_id_out)
{
    if (exit.empty() || host.empty() || port <= 0 || port > 65535 || port == 25 || port == 465 || port == 587) return false;
    std::shared_ptr<RelaySession> session = std::make_shared<RelaySession>();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto tunnel = std::find_if(tunnels_.begin(), tunnels_.end(), [&](const auto& item) {
            return item.second.peer_node_id == exit && item.second.direction == RelayDirection::UsePeerAsRelay &&
                item.second.state == RelayTunnelState::TunnelActive;
        });
        if (!running_ || tunnel == tunnels_.end()) return false;
        session->relay_id = tunnel->second.relay_id;
        session->client_node_id = local_node_id_;
        session->exit_node_id = exit;
        session->destination_host = host;
        session->destination_port = port;
        session->session_id = make_relay_id(local_node_id_);
        session->is_client_side = true;
        sessions_[session->session_id] = session;
    }
    send_session_packet(*session, "RELAY_OPEN");
    if (session_id_out) *session_id_out = session->session_id;
    std::cout << "[RELAY] open request session=" << session->session_id << " dst=" << host << ":" << port << "\n";
    return true;
}

bool RelayService::send_data(const std::string& session_id, const std::string& bytes)
{
    std::shared_ptr<RelaySession> session;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = sessions_.find(session_id);
        if (it == sessions_.end() || !it->second->is_client_side || it->second->closed) return false;
        session = it->second;
        session->bytes_out += bytes.size();
    }
    send_session_packet(*session, "RELAY_DATA", bytes);
    return true;
}

void RelayService::on_packet(const Packet& p)
{
    if (p.category != "RELAY" || p.from.empty()) return;
    std::unique_lock<std::mutex> lock(mutex_);
    if (!running_) return;
    const std::string relay_id = p.relay_id.empty() ? p.reply_to : p.relay_id;
    if (relay_id.empty()) return;

    // Consent packets use the normal 2p2 route TTL.  Only byte-transport is
    // strictly one-hop; otherwise REQUEST/APPROVE would be discarded before
    // the user ever sees them.
    const bool is_transport_packet =
        p.type == "RELAY_OPEN" ||
        p.type == "RELAY_OPEN_OK" ||
        p.type == "RELAY_OPEN_FAIL" ||
        p.type == "RELAY_DATA" ||
        p.type == "RELAY_UDP_DATA" ||
        (p.type == "RELAY_CLOSE" && !p.session_id.empty());

    if (is_transport_packet && (p.ttl != 1 || p.hop_count != 0)) return;

    if (p.type == "RELAY_OPEN") {
        std::shared_ptr<RelaySession> session = std::make_shared<RelaySession>();
        {
            auto tunnel = tunnels_.find(relay_id);
            if (tunnel == tunnels_.end() || tunnel->second.direction != RelayDirection::AllowPeerToUseThisNode ||
                tunnel->second.state != RelayTunnelState::TunnelActive || p.exit_node_id != local_node_id_ ||
                p.client_node_id != p.from || p.session_id.empty() || p.destination_port <= 0 ||
                p.destination_port > 65535 || p.destination_port == 25 || p.destination_port == 465 || p.destination_port == 587 ||
                !exit_enabled_ || sessions_.size() >= max_sessions_) {
                Packet fail = p; fail.to = p.from; fail.type = "RELAY_OPEN_FAIL"; fail.reason = "relay open rejected"; sender_(std::move(fail)); return;
            }
            session->session_id = p.session_id; session->relay_id = relay_id; session->client_node_id = p.client_node_id;
            session->exit_node_id = local_node_id_; session->destination_host = p.destination_host; session->destination_port = p.destination_port; session->is_exit_side = true;
        }
        lock.unlock();
        addrinfo hints{}; hints.ai_socktype = SOCK_STREAM; hints.ai_family = AF_UNSPEC;
        addrinfo* addresses = nullptr;
        if (getaddrinfo(session->destination_host.c_str(), std::to_string(session->destination_port).c_str(), &hints, &addresses) != 0) {
            send_session_packet(*session, "RELAY_OPEN_FAIL", {}, "destination resolution failed"); return;
        }
        for (addrinfo* addr = addresses; addr; addr = addr->ai_next) {
            session->socket = socket(addr->ai_family, addr->ai_socktype, addr->ai_protocol);
            if (session->socket != INVALID_SOCKET_FD && connect(session->socket, addr->ai_addr, static_cast<int>(addr->ai_addrlen)) == 0) break;
            if (session->socket != INVALID_SOCKET_FD) { CLOSE_SOCKET(session->socket); session->socket = INVALID_SOCKET_FD; }
        }
        freeaddrinfo(addresses);
        if (session->socket == INVALID_SOCKET_FD) { send_session_packet(*session, "RELAY_OPEN_FAIL", {}, "destination connect failed"); return; }
        { std::lock_guard<std::mutex> session_lock(mutex_); sessions_[session->session_id] = session; }
        send_session_packet(*session, "RELAY_OPEN_OK");
        std::thread(&RelayService::read_exit_socket, this, session->session_id).detach();
        return;
    }
    if (p.type == "RELAY_UDP_DATA") {
        std::shared_ptr<RelaySession> session;
        auto existing = sessions_.find(p.session_id);
        if (existing == sessions_.end()) {
            auto tunnel = tunnels_.find(relay_id);
            if (tunnel == tunnels_.end() ||
                tunnel->second.direction != RelayDirection::AllowPeerToUseThisNode ||
                tunnel->second.state != RelayTunnelState::TunnelActive ||
                p.exit_node_id != local_node_id_ || p.client_node_id != p.from ||
                p.session_id.empty() || p.destination_port <= 0 || p.destination_port > 65535 ||
                !exit_enabled_ || sessions_.size() >= max_sessions_) return;
            session = std::make_shared<RelaySession>();
            session->session_id = p.session_id;
            session->relay_id = relay_id;
            session->client_node_id = p.client_node_id;
            session->exit_node_id = local_node_id_;
            session->is_exit_side = true;
            session->is_udp = true;
            session->socket = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
            if (session->socket == INVALID_SOCKET_FD) return;
            sessions_[session->session_id] = session;
        }
        else {
            session = existing->second;
            if (!session->is_udp || !session->is_exit_side) return;
        }
        session->destination_host = p.destination_host;
        session->destination_port = p.destination_port;
        const bool start_reader = !session->udp_reader_started;
        session->udp_reader_started = true;
        lock.unlock();

        addrinfo hints{}; hints.ai_socktype = SOCK_DGRAM; hints.ai_family = AF_INET;
        addrinfo* addresses = nullptr;
        if (getaddrinfo(p.destination_host.c_str(), std::to_string(p.destination_port).c_str(), &hints, &addresses) != 0)
            return;
        int sent = sendto(session->socket, p.payload.data(), static_cast<int>(p.payload.size()), 0,
            addresses->ai_addr, static_cast<int>(addresses->ai_addrlen));
        freeaddrinfo(addresses);
        if (sent > 0) session->bytes_in += static_cast<uint64_t>(sent);
        if (start_reader) std::thread(&RelayService::read_udp_exit_socket, this, session->session_id).detach();
        return;
    }
    if (p.type == "RELAY_OPEN_OK" || p.type == "RELAY_OPEN_FAIL" || p.type == "RELAY_DATA" ||
        (p.type == "RELAY_CLOSE" && !p.session_id.empty())) {
        auto it = sessions_.find(p.session_id);
        if (it == sessions_.end()) return;
        auto session = it->second;
        if (p.type == "RELAY_OPEN_OK") {
            std::cout << "[RELAY] open ok session=" << p.session_id << "\n";
            if (session->socket != INVALID_SOCKET_FD) std::thread(&RelayService::read_socks_client, this, p.session_id).detach();
            return;
        }
        if (p.type == "RELAY_OPEN_FAIL") { std::cout << "[RELAY] open fail session=" << p.session_id << " reason=" << p.reason << "\n"; sessions_.erase(it); return; }
        if (p.type == "RELAY_CLOSE") { lock.unlock(); close_session(p.session_id, false); return; }
        if (session->is_exit_side) { send(session->socket, p.payload.data(), static_cast<int>(p.payload.size()), 0); session->bytes_in += p.payload.size(); }
        else { session->bytes_in += p.payload.size(); if (session->socket != INVALID_SOCKET_FD) send(session->socket, p.payload.data(), static_cast<int>(p.payload.size()), 0); }
        return;
    }
    RelayTunnelInfo& info = tunnels_[relay_id];
    info.peer_node_id = p.from;
    info.relay_id = relay_id;
    info.changed_at = now_seconds();

    if (p.type == "RELAY_REQUEST") {
        info.direction = RelayDirection::AllowPeerToUseThisNode;
        info.client_node_id = p.client_node_id.empty() ? p.from : p.client_node_id;
        info.exit_node_id = p.exit_node_id.empty() ? local_node_id_ : p.exit_node_id;
        const bool permitted = permitted_clients_.count(p.from) != 0;
        info.state = permitted ? RelayTunnelState::TunnelActive : RelayTunnelState::RequestReceived;
        info.reason = permitted ? "got permission" : "";
        if (permitted) {
            Packet approve;
            approve.to = p.from; approve.category = "RELAY"; approve.type = "RELAY_APPROVE";
            approve.relay_id = relay_id; approve.reply_to = relay_id;
            approve.client_node_id = info.client_node_id; approve.exit_node_id = info.exit_node_id;
            approve.ttl = 3; approve.timestamp = now_seconds();
            PacketSender sender = sender_;
            lock.unlock();
            if (sender) sender(std::move(approve));
            return;
        }
    } else if (p.type == "RELAY_APPROVE") {
        info.direction = RelayDirection::UsePeerAsRelay;
        info.client_node_id = p.client_node_id.empty() ? local_node_id_ : p.client_node_id;
        info.exit_node_id = p.exit_node_id.empty() ? p.from : p.exit_node_id;
        info.state = RelayTunnelState::TunnelActive;
        info.reason.clear();
    } else if (p.type == "RELAY_REJECT") {
        info.state = RelayTunnelState::TunnelRejected;
        info.reason = p.payload;
    } else if (p.type == "RELAY_CANCEL") {
        info.state = RelayTunnelState::TunnelCancelledByPeer;
    } else if (p.type == "RELAY_CLOSE") {
        info.state = RelayTunnelState::TunnelClosed;
    }
}

std::vector<RelayTunnelInfo> RelayService::tunnels() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<RelayTunnelInfo> result;
    result.reserve(tunnels_.size());
    for (const auto& [peer, info] : tunnels_) result.push_back(info);
    return result;
}

std::vector<std::string> RelayService::permitted_clients() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::string> result;
    result.reserve(permitted_clients_.size());
    for (const std::string& peer : permitted_clients_) result.push_back(peer);
    return result;
}

RelayPeerStats RelayService::peer_stats(const std::string& peer_node_id) const
{
    std::lock_guard<std::mutex> lock(mutex_);
    RelayPeerStats stats;
    for (const auto& item : sessions_) {
        const std::shared_ptr<RelaySession>& session = item.second;
        if (!session || session->closed) continue;
        if (session->client_node_id != peer_node_id && session->exit_node_id != peer_node_id) continue;
        ++stats.active_sessions;
        stats.bytes_in += session->bytes_in;
        stats.bytes_out += session->bytes_out;
    }
    return stats;
}

bool RelayService::socks5_running() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return socks_listener_ != INVALID_SOCKET_FD;
}

std::string RelayService::socks5_exit_node_id() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return socks_exit_node_id_;
}

int RelayService::socks5_port() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return socks_port_;
}

void RelayService::send_control(const std::string& peer, const std::string& type,
                                const std::string& relay_id, const std::string& reason)
{
    PacketSender sender;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        sender = sender_;
    }
    if (!sender) return;
    Packet p;
    p.to = peer;
    p.category = "RELAY";
    p.type = type;
    p.reply_to = relay_id;
    p.relay_id = relay_id;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = tunnels_.find(relay_id);
        if (it != tunnels_.end()) {
            p.client_node_id = it->second.client_node_id;
            p.exit_node_id = it->second.exit_node_id;
        }
    }
    p.hop_count = 0;
    p.payload = reason;
    p.payload_size = p.payload.size();
    p.timestamp = now_seconds();
    sender(std::move(p));
}

void RelayService::send_session_packet(const RelaySession& session, const std::string& type,
                                       const std::string& payload, const std::string& reason)
{
    Packet p;
    p.to = session.is_client_side ? session.exit_node_id : session.client_node_id;
    p.category = "RELAY"; p.type = type; p.ttl = 1; p.hop_count = 0;
    p.relay_id = session.relay_id; p.reply_to = session.relay_id; p.session_id = session.session_id;
    p.client_node_id = session.client_node_id; p.exit_node_id = session.exit_node_id;
    p.destination_host = session.destination_host; p.destination_port = session.destination_port;
    p.payload = payload; p.payload_size = payload.size(); p.reason = reason; p.timestamp = now_seconds();
    PacketSender sender;
    { std::lock_guard<std::mutex> lock(mutex_); sender = sender_; }
    if (sender) sender(std::move(p));
}

void RelayService::close_session(const std::string& session_id, bool notify_peer)
{
    std::shared_ptr<RelaySession> session;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = sessions_.find(session_id);
        if (it == sessions_.end()) return;
        session = it->second;
        if (session->closed) return;
        session->closed = true;
        if (session->socket != INVALID_SOCKET_FD) {
#ifdef _WIN32
            shutdown(session->socket, SD_BOTH);
#else
            shutdown(session->socket, SHUT_RDWR);
#endif
            CLOSE_SOCKET(session->socket);
            session->socket = INVALID_SOCKET_FD;
        }
        sessions_.erase(it);
    }
    if (notify_peer) send_session_packet(*session, "RELAY_CLOSE");
    std::cout << "[RELAY] close session=" << session_id << "\n";
}

void RelayService::close_all_sessions(bool notify_peer)
{
    std::vector<std::string> session_ids;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        session_ids.reserve(sessions_.size());
        for (const auto& item : sessions_) {
            session_ids.push_back(item.first);
        }
    }
    for (const std::string& session_id : session_ids) {
        close_session(session_id, notify_peer);
    }
}

void RelayService::read_exit_socket(const std::string& session_id)
{
    char buffer[4096];
    for (;;) {
        std::shared_ptr<RelaySession> session;
        { std::lock_guard<std::mutex> lock(mutex_); auto it = sessions_.find(session_id); if (it == sessions_.end()) return; session = it->second; }
        int read = recv(session->socket, buffer, sizeof(buffer), 0);
        if (read <= 0) { close_session(session_id, true); return; }
        { std::lock_guard<std::mutex> lock(mutex_); session->bytes_out += static_cast<uint64_t>(read); }
        send_session_packet(*session, "RELAY_DATA", std::string(buffer, buffer + read));
    }
}

void RelayService::read_udp_exit_socket(const std::string& session_id)
{
    char buffer[65507];
    for (;;) {
        std::shared_ptr<RelaySession> session;
        { std::lock_guard<std::mutex> lock(mutex_); auto it = sessions_.find(session_id); if (it == sessions_.end()) return; session = it->second; }
        sockaddr_storage source{};
#ifdef _WIN32
        int source_len = sizeof(source);
#else
        socklen_t source_len = sizeof(source);
#endif
        int received = recvfrom(session->socket, buffer, sizeof(buffer), 0,
            reinterpret_cast<sockaddr*>(&source), &source_len);
        if (received <= 0) { close_session(session_id, true); return; }
        char host[NI_MAXHOST]{};
        char service[NI_MAXSERV]{};
        if (getnameinfo(reinterpret_cast<sockaddr*>(&source), source_len, host, sizeof(host),
            service, sizeof(service), NI_NUMERICHOST | NI_NUMERICSERV) != 0) continue;
        session->destination_host = host;
        session->destination_port = std::atoi(service);
        session->bytes_out += static_cast<uint64_t>(received);
        send_session_packet(*session, "RELAY_UDP_DATA", std::string(buffer, buffer + received));
    }
}

bool RelayService::start_socks5(const std::string& exit_node_id, int local_port)
{
    if (exit_node_id.empty() || local_port <= 0 || local_port > 65535) return false;
    std::lock_guard<std::mutex> lock(mutex_);
    if (!running_ || socks_listener_ != INVALID_SOCKET_FD) return false;
    socks_listener_ = socket(AF_INET, SOCK_STREAM, 0);
    if (socks_listener_ == INVALID_SOCKET_FD) return false;
    sockaddr_in address{}; address.sin_family = AF_INET; address.sin_port = htons(static_cast<uint16_t>(local_port));
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(socks_listener_, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0 || listen(socks_listener_, 8) != 0) {
        CLOSE_SOCKET(socks_listener_); socks_listener_ = INVALID_SOCKET_FD; return false;
    }
    socks_exit_node_id_ = exit_node_id;
    socks_port_ = local_port;
    socks_thread_ = std::thread(&RelayService::socks_accept_loop, this);
    return true;
}

void RelayService::stop_socks5()
{
    socket_t listener = INVALID_SOCKET_FD;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        listener = socks_listener_;
        socks_listener_ = INVALID_SOCKET_FD;
        socks_exit_node_id_.clear();
        socks_port_ = 0;
    }
    if (listener != INVALID_SOCKET_FD) {
#ifdef _WIN32
        shutdown(listener, SD_BOTH);
#else
        shutdown(listener, SHUT_RDWR);
#endif
        CLOSE_SOCKET(listener);
    }
    if (socks_thread_.joinable()) socks_thread_.join();
    close_all_sessions(true);
}

void RelayService::socks_accept_loop()
{
    for (;;) {
        socket_t listener;
        std::string exit;
        { std::lock_guard<std::mutex> lock(mutex_); listener = socks_listener_; exit = socks_exit_node_id_; }
        if (listener == INVALID_SOCKET_FD) return;
        socket_t client = accept(listener, nullptr, nullptr);
        if (client == INVALID_SOCKET_FD) continue;
        std::thread([this, client, exit]() {
            unsigned char greeting[257]{};
            if (recv(client, reinterpret_cast<char*>(greeting), 2, 0) != 2 || greeting[0] != 5) { CLOSE_SOCKET(client); return; }
            int method_count = greeting[1];
            if (method_count <= 0 || recv(client, reinterpret_cast<char*>(greeting + 2), method_count, 0) != method_count) { CLOSE_SOCKET(client); return; }
            const unsigned char no_auth[] = {5, 0}; send(client, reinterpret_cast<const char*>(no_auth), 2, 0);
            unsigned char request[263]{};
            if (recv(client, reinterpret_cast<char*>(request), 4, 0) != 4 || request[0] != 5 || request[1] != 1) { CLOSE_SOCKET(client); return; }
            std::string host;
            if (request[3] == 1) { if (recv(client, reinterpret_cast<char*>(request), 6, 0) != 6) { CLOSE_SOCKET(client); return; } char ip[INET_ADDRSTRLEN]{}; inet_ntop(AF_INET, request, ip, sizeof(ip)); host = ip; }
            else if (request[3] == 3) { if (recv(client, reinterpret_cast<char*>(request), 1, 0) != 1) { CLOSE_SOCKET(client); return; } int n = request[0]; if (n <= 0 || recv(client, reinterpret_cast<char*>(request), n + 2, 0) != n + 2) { CLOSE_SOCKET(client); return; } host.assign(reinterpret_cast<char*>(request), n); }
            else { CLOSE_SOCKET(client); return; }
            int offset = request[3] == 1 ? 4 : static_cast<int>(host.size());
            int port = request[offset] * 256 + request[offset + 1];
            {
                std::lock_guard<std::mutex> lock(mutex_);
                if (socks_listener_ == INVALID_SOCKET_FD || socks_exit_node_id_ != exit) {
                    CLOSE_SOCKET(client);
                    return;
                }
            }
            std::string session_id;
            if (!open_tcp(exit, host, port, &session_id)) { const unsigned char fail[] = {5, 1, 0, 1, 0,0,0,0,0,0}; send(client, reinterpret_cast<const char*>(fail), 10, 0); CLOSE_SOCKET(client); return; }
            bool still_current = false;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                still_current = socks_listener_ != INVALID_SOCKET_FD && socks_exit_node_id_ == exit;
                auto it = sessions_.find(session_id);
                if (it != sessions_.end()) it->second->socket = client;
            }
            if (!still_current) {
                close_session(session_id, true);
                return;
            }
            const unsigned char ok[] = {5, 0, 0, 1, 0,0,0,0,0,0}; send(client, reinterpret_cast<const char*>(ok), 10, 0);
        }).detach();
    }
}

void RelayService::read_socks_client(const std::string& session_id)
{
    char buffer[4096];
    for (;;) {
        std::shared_ptr<RelaySession> session;
        { std::lock_guard<std::mutex> lock(mutex_); auto it = sessions_.find(session_id); if (it == sessions_.end()) return; session = it->second; }
        int received = recv(session->socket, buffer, sizeof(buffer), 0);
        if (received <= 0) { close_session(session_id, true); return; }
        send_data(session_id, std::string(buffer, buffer + received));
    }
}

void RelayService::load_permissions()
{
    std::ifstream input("relay_permissions.dat");
    std::string peer;
    std::unordered_set<std::string> loaded;
    while (std::getline(input, peer)) {
        if (!peer.empty()) loaded.insert(peer);
    }
    std::lock_guard<std::mutex> lock(mutex_);
    permitted_clients_ = std::move(loaded);
}

void RelayService::save_permissions() const
{
    std::unordered_set<std::string> snapshot;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        snapshot = permitted_clients_;
    }
    std::ofstream output("relay_permissions.dat", std::ios::trunc);
    for (const std::string& peer : snapshot) output << peer << "\n";
}

uint64_t RelayService::now_seconds()
{
    return static_cast<uint64_t>(std::chrono::system_clock::to_time_t(std::chrono::system_clock::now()));
}

std::string RelayService::make_relay_id(const std::string& node_id)
{
    return node_id + "_" + std::to_string(now_seconds()) + "_" + std::to_string(g_relay_counter++);
}
