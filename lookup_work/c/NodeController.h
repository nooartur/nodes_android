#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "peer.h"
#include "bluetooth_seed.h"
#include "lan_seed.h"
#include "mail_service.h"
#include "relay.h"

class Node;
class SeedManager;

struct NodeRouteStatus
{
    std::size_t bootstrap_routes = 0;
    std::size_t hard_routes = 0;
    std::size_t soft_routes = 0;
    std::size_t runtime_routes = 0;
};

struct NodeStatus
{
    bool running = false;
    std::string node_id;
    int port = 0;
    bool bootstrap_mode = false;
    std::size_t known_nodes = 0;
    std::size_t runtime_routes = 0;
    std::string seed_url;
};

struct MailListItem
{
    std::string folder;
    std::string id;
    uint64_t created = 0;
    std::string from;
    std::string to;
    std::string subject;
    std::string status;
    int attempts = 0;
};

struct MailReadResult
{
    bool found = false;
    bool is_receipt = false;
    std::string folder;
    std::string id;
    uint64_t created = 0;
    std::string from;
    std::string to;
    std::string subject;
    std::string body;
    std::string status;
    int attempts = 0;
    std::vector<MailObject> objects;
    std::vector<MailReceipt> receipts;
};

struct ForwardingCapability
{
    std::string peer_node_id;
    bool online = false;
    bool route_available = false;
    bool tunnel_out_approved = false;
    bool tunnel_in_approved = false;
    bool exit_enabled_by_peer = false;
    bool local_exit_enabled = false;
    bool socks_available = false;
    int socks_port = 0;
    std::size_t active_sessions = 0;
    uint64_t bytes_in = 0;
    uint64_t bytes_out = 0;
    int latency_ms = -1;
    int reputation = 0;
};

class NodeController
{
public:
    NodeController();
    ~NodeController();

    NodeController(const NodeController&) = delete;
    NodeController& operator=(const NodeController&) = delete;

    bool startNode(bool bootstrap_mode = false, bool start_seed_http = false);
    void stopNode();

    bool isRunning() const;
    NodeStatus getStatus() const;

    bool sendChat(const std::string& node_id, const std::string& message);
    bool sendCryptoOffer(const std::string& node_id);
    bool sendCryptoBlock(const std::string& node_id, std::uint64_t block_seconds);

    // Consent controls only: no TCP forwarding, SOCKS proxy, or VPN is
    // activated by these calls.
    bool requestRelayTunnel(const std::string& node_id);
    bool startRelayConsent();
    void stopRelayConsent();
    bool isRelayConsentRunning() const;
    bool approveRelayTunnel(const std::string& node_id);
    bool rejectRelayTunnel(const std::string& node_id, const std::string& reason = "rejected by owner");
    bool cancelRelayTunnel(const std::string& node_id);
    bool closeRelayTunnel(const std::string& node_id);
    bool allowRelayPeer(const std::string& node_id);
    bool revokeRelayPermission(const std::string& node_id);
    std::vector<RelayTunnelInfo> relayTunnels() const;
    std::vector<ForwardingCapability> forwardingCapabilities() const;
    std::string autoSelectForwardingExit() const;
    bool useForwardingSocksExit(const std::string& node_id, int local_port = 1080);
    void stopForwardingSocks();

    std::vector<MailListItem> list_mail(const std::string& folder) const;
    MailReadResult read_mail(const std::string& id) const;
    bool send_mail(
        const std::string& to,
        const std::string& text,
        const std::vector<MailObject>& objects = {});
    bool retry_mail(const std::string& id);
    int retry_all_mail();
    bool delete_mail(const std::string& id);

    bool startBootstrap(int seconds);
    std::string startLookup(const std::string& node_id, const std::string& purpose = "mail");
    std::string startResolve(const std::string& node_id);
    std::string startPunch(const std::string& node_id);
    bool startSeedHttp();
    bool startBluetoothSeedBeacon();
    void stopBluetoothSeedBeacon();
    BluetoothSeedStatus bluetoothSeedStatus() const;
    bool startLanSeedBeacon();
    void stopLanSeedBeacon();
    LanSeedStatus lanSeedStatus() const;
    bool generateSeedFiles();

    std::vector<Peer> peers() const;
    NodeRouteStatus routes() const;

    std::string seedUrl() const;

private:
    bool ensureNetworkReady();
    void cleanupNetwork();
    bool writeSeedFiles(bool start_http);

    mutable std::mutex mutex_;
    std::unique_ptr<Node> node_;
    std::unique_ptr<SeedManager> seed_;
    bool network_ready_ = false;
};
