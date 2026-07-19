#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <thread>
#include <memory>

#include "packet.h"
#include "net_platform.h"

// Relay begins with consent, rather than hidden forwarding.  A corridor only
// becomes active after the remote owner explicitly approves it.
enum class RelayTunnelState {
    Offline,
    Online,
    Ready,
    RequestSent,
    RequestReceived,
    TunnelApproved,
    TunnelActive,
    TunnelRejected,
    TunnelCancelledByUs,
    TunnelCancelledByPeer,
    TunnelClosed,
    Error
};

enum class RelayDirection {
    UsePeerAsRelay,
    AllowPeerToUseThisNode
};

const char* relay_direction_name(RelayDirection direction);

struct RelayTunnelInfo {
    std::string peer_node_id;
    std::string relay_id;
    RelayDirection direction = RelayDirection::UsePeerAsRelay;
    std::string client_node_id;
    std::string exit_node_id;
    RelayTunnelState state = RelayTunnelState::Offline;
    uint64_t changed_at = 0;
    std::string reason;
};

struct RelaySession {
    std::string session_id;
    std::string relay_id;
    std::string client_node_id;
    std::string exit_node_id;
    std::string destination_host;
    int destination_port = 0;
    bool is_client_side = false;
    bool is_exit_side = false;
    uint64_t bytes_in = 0;
    uint64_t bytes_out = 0;
    socket_t socket = INVALID_SOCKET_FD;
    bool open_confirmed = false;
    bool socks_reader_started = false;
    bool is_udp = false;
    bool udp_reader_started = false;
    bool closed = false;
};

struct RelayPeerStats {
    std::size_t active_sessions = 0;
    uint64_t bytes_in = 0;
    uint64_t bytes_out = 0;
};

const char* relay_tunnel_state_name(RelayTunnelState state);

class RelayService {
public:
    using PacketSender = std::function<void(Packet)>;

    explicit RelayService(std::string local_node_id = {});

    void set_local_node_id(std::string node_id);
    void set_packet_sender(PacketSender sender);
    void start();
    void stop();
    bool is_running() const;

    // Retained for the TCP-exit stage.  Neither option starts a proxy or
    // opens a listening socket in this consent-only milestone.
    void enable_exit(bool enabled);
    bool exit_enabled() const;
    void set_max_sessions(std::size_t n);
    void set_bandwidth_limit(std::size_t bytes_per_second);

    bool request_tunnel(const std::string& peer_node_id);
    bool approve_tunnel(const std::string& peer_node_id);
    bool reject_tunnel(const std::string& peer_node_id, const std::string& reason = "rejected by owner");
    bool cancel_tunnel(const std::string& peer_node_id);
    bool close_tunnel(const std::string& peer_node_id, RelayDirection direction = RelayDirection::UsePeerAsRelay);
    bool allow_permission(const std::string& peer_node_id);
    bool revoke_permission(const std::string& peer_node_id);
    bool open_tcp(const std::string& exit_node_id, const std::string& host, int port, std::string* session_id_out = nullptr);
    bool send_data(const std::string& session_id, const std::string& bytes);
    bool start_socks5(const std::string& exit_node_id, int local_port = 1080);
    void stop_socks5();
    void on_packet(const Packet& p);

    std::vector<RelayTunnelInfo> tunnels() const;
    std::vector<std::string> permitted_clients() const;
    RelayPeerStats peer_stats(const std::string& peer_node_id) const;
    bool socks5_running() const;
    std::string socks5_exit_node_id() const;
    int socks5_port() const;

private:
    void send_control(const std::string& peer, const std::string& type,
                      const std::string& relay_id, const std::string& reason = {});
    void send_session_packet(const RelaySession& session, const std::string& type,
                             const std::string& payload = {}, const std::string& reason = {});
    void close_session(const std::string& session_id, bool notify_peer);
    void close_all_sessions(bool notify_peer);
    void read_exit_socket(const std::string& session_id);
    void read_udp_exit_socket(const std::string& session_id);
    void read_socks_client(const std::string& session_id);
    void socks_accept_loop();
    void load_permissions();
    void save_permissions() const;
    static uint64_t now_seconds();
    static std::string make_relay_id(const std::string& node_id);

    std::string local_node_id_;
    PacketSender sender_;
    mutable std::mutex mutex_;
    std::unordered_map<std::string, RelayTunnelInfo> tunnels_; // keyed by mandatory relay_id
    std::unordered_map<std::string, std::shared_ptr<RelaySession>> sessions_;
    std::unordered_set<std::string> permitted_clients_;
    socket_t socks_listener_ = INVALID_SOCKET_FD;
    std::thread socks_thread_;
    std::string socks_exit_node_id_;
    int socks_port_ = 0;
    bool running_ = false;
    bool exit_enabled_ = false;
    std::size_t max_sessions_ = 64;
    std::size_t bandwidth_limit_ = 0;
};
