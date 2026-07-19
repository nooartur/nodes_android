#include "NodeController.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>

#include "node.h"
#include "routemanager.h"
#include "seed.h"
#include "bluetooth_seed.h"
#include "lan_seed.h"
#include "local_credential.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <netdb.h>
#endif

namespace
{
    std::string detect_seed_ip()
    {
        char hostname[256];

        if (gethostname(hostname, sizeof(hostname)) != 0) {
            return "127.0.0.1";
        }

        addrinfo hints;
        std::memset(&hints, 0, sizeof(hints));
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;

        addrinfo* result = nullptr;

        if (getaddrinfo(hostname, nullptr, &hints, &result) != 0) {
            return "127.0.0.1";
        }

        std::string fallback = "127.0.0.1";

        for (addrinfo* p = result; p != nullptr; p = p->ai_next) {
            sockaddr_in* addr =
                reinterpret_cast<sockaddr_in*>(p->ai_addr);

            char ip[INET_ADDRSTRLEN] = {};

            if (!inet_ntop(AF_INET, &addr->sin_addr, ip, sizeof(ip))) {
                continue;
            }

            std::string candidate = ip;

            if (candidate.rfind("127.", 0) != 0) {
                freeaddrinfo(result);
                return candidate;
            }

            fallback = candidate;
        }

        freeaddrinfo(result);
        return fallback;
    }

    void add_or_update_seed_node(
        std::vector<SeedBootstrapNode>& nodes,
        const SeedBootstrapNode& self)
    {
        for (auto& node : nodes) {
            if (node.node_id == self.node_id) {
                node.ip = self.ip;
                node.port = self.port;
                node.http_port = self.http_port;
                node.seed_url = self.seed_url;
                node.bootstrap_json_url = self.bootstrap_json_url;
                return;
            }
        }

        nodes.push_back(self);
    }

    std::size_t count_soft_routes()
    {
        std::ifstream in("softpeers.dat");
        std::string line;
        std::size_t count = 0;

        while (std::getline(in, line)) {
            std::stringstream ss(line);
            std::string node_id;
            std::string ip;
            int port = 0;

            ss >> node_id >> ip >> port;

            if (!node_id.empty() && !ip.empty() && port != 0) {
                ++count;
            }
        }

        return count;
    }

    std::string normalize_mail_folder(std::string folder)
    {
        for (char& ch : folder) {
            ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        }

        if (folder == "inbox" ||
            folder == "outbox" ||
            folder == "sent" ||
            folder == "receipts" ||
            folder == "relay")
        {
            return folder;
        }

        return "inbox";
    }

    MailListItem make_mail_item(
        const std::string& folder,
        const MailMessage& mail)
    {
        MailListItem item;
        item.folder = folder;
        item.id = mail.id;
        item.created = mail.created;
        item.from = mail.from;
        item.to = mail.to;
        item.subject = mail.subject;
        item.attempts = mail.attempts;

        if (folder == "outbox") {
            item.status = "queued";
        }
        else if (folder == "sent") {
            item.status = "sent";
        }
        else if (folder == "relay") {
            item.status = "held";
        }
        else {
            item.status = "received";
        }

        return item;
    }

    MailListItem make_receipt_item(const MailReceipt& receipt)
    {
        MailListItem item;
        item.folder = "receipts";
        item.id = receipt.id;
        item.created = receipt.created;
        item.from = receipt.from;
        item.to = receipt.to;
        item.subject = receipt.mail_id;
        item.status = receipt.status;
        return item;
    }
}

NodeController::NodeController() = default;

NodeController::~NodeController()
{
    stopNode();
    cleanupNetwork();
}

bool NodeController::startNode(bool bootstrap_mode, bool start_seed_http)
{
    std::lock_guard<std::mutex> lock(mutex_);

    if (!LocalCredential::instance().is_unlocked()) {
        return false;
    }

    if (node_ && node_->node_running) {
        return true;
    }

    if (!ensureNetworkReady()) {
        return false;
    }

    node_ = std::make_unique<Node>(bootstrap_mode);
    seed_ = std::make_unique<SeedManager>();
    seed_->set_distribution_guard([this]() {
        return node_ && node_->bootstrap_mode.load();
        });

    node_->start();
    writeSeedFiles(start_seed_http);

    return true;
}

void NodeController::stopNode()
{
    std::lock_guard<std::mutex> lock(mutex_);

    stop_bluetooth_seed_advertising();
    stop_lan_seed_advertising();

    if (seed_) {
        seed_->disable_seed_mode();
    }

    if (node_) {
        node_->shutdown();
    }

    seed_.reset();
    node_.reset();
}

bool NodeController::isRunning() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return node_ && node_->node_running;
}

NodeStatus NodeController::getStatus() const
{
    std::lock_guard<std::mutex> lock(mutex_);

    NodeStatus status;

    if (!node_) {
        return status;
    }

    status.running = node_->node_running;
    status.node_id = node_->node_id;
    status.port = node_->transport.port;
    status.bootstrap_mode = node_->bootstrap_mode;
    status.known_nodes = node_->peers.size();
    status.runtime_routes = ::routes.runtime_count();

    if (seed_) {
        status.seed_url = seed_->get_seed_url();
    }

    return status;
}

bool NodeController::sendChat(
    const std::string& node_id,
    const std::string& message)
{
    std::lock_guard<std::mutex> lock(mutex_);

    if (!node_ || !node_->node_running || node_id.empty()) {
        return false;
    }

    node_->send(node_id, message);
    return true;
}

bool NodeController::sendCryptoOffer(const std::string& node_id)
{
    std::lock_guard<std::mutex> lock(mutex_);

    if (!node_ || !node_->node_running || node_id.empty()) {
        return false;
    }

    return node_->send_crypto_offer(node_id);
}

bool NodeController::sendCryptoBlock(const std::string& node_id, std::uint64_t block_seconds)
{
    std::lock_guard<std::mutex> lock(mutex_);

    if (!node_ || !node_->node_running || node_id.empty() || block_seconds == 0) {
        return false;
    }

    return node_->send_crypto_block(node_id, block_seconds);
}

bool NodeController::requestRelayTunnel(const std::string& node_id)
{
    std::lock_guard<std::mutex> lock(mutex_);
    return node_ && node_->node_running && node_->relay.request_tunnel(node_id);
}

bool NodeController::startRelayConsent()
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (!node_ || !node_->node_running) return false;
    node_->relay.start();
    return true;
}

void NodeController::stopRelayConsent()
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (node_) node_->relay.stop();
}

bool NodeController::isRelayConsentRunning() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return node_ && node_->relay.is_running();
}

bool NodeController::approveRelayTunnel(const std::string& node_id)
{
    std::lock_guard<std::mutex> lock(mutex_);
    return node_ && node_->node_running &&
        (node_->relay.approve_tunnel(node_id) ||
            node_->relay.allow_permission(node_id));
}

bool NodeController::rejectRelayTunnel(const std::string& node_id, const std::string& reason)
{
    std::lock_guard<std::mutex> lock(mutex_);
    return node_ && node_->node_running &&
        (node_->relay.reject_tunnel(node_id, reason) ||
            node_->relay.revoke_permission(node_id));
}

bool NodeController::cancelRelayTunnel(const std::string& node_id)
{
    std::lock_guard<std::mutex> lock(mutex_);
    return node_ && node_->node_running && node_->relay.cancel_tunnel(node_id);
}

bool NodeController::closeRelayTunnel(const std::string& node_id)
{
    std::lock_guard<std::mutex> lock(mutex_);
    return node_ && node_->node_running &&
        (node_->relay.close_tunnel(node_id, RelayDirection::UsePeerAsRelay) ||
            node_->relay.close_tunnel(node_id, RelayDirection::AllowPeerToUseThisNode));
}

bool NodeController::allowRelayPeer(const std::string& node_id)
{
    std::lock_guard<std::mutex> lock(mutex_);
    return node_ && node_->node_running && node_->relay.allow_permission(node_id);
}

bool NodeController::revokeRelayPermission(const std::string& node_id)
{
    std::lock_guard<std::mutex> lock(mutex_);
    return node_ && node_->node_running && node_->relay.revoke_permission(node_id);
}

std::vector<RelayTunnelInfo> NodeController::relayTunnels() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (!node_) return {};

    std::vector<RelayTunnelInfo> result = node_->relay.tunnels();
    std::map<std::string, bool> has_visible_permission;
    for (const RelayTunnelInfo& tunnel : result) {
        if (tunnel.direction == RelayDirection::AllowPeerToUseThisNode &&
            (tunnel.state == RelayTunnelState::RequestReceived ||
                tunnel.state == RelayTunnelState::TunnelApproved ||
                tunnel.state == RelayTunnelState::TunnelActive)) {
            has_visible_permission[tunnel.peer_node_id] = true;
        }
    }

    for (const std::string& peer : node_->relay.permitted_clients()) {
        if (peer.empty() || peer == node_->node_id || has_visible_permission[peer]) continue;
        RelayTunnelInfo permission;
        permission.peer_node_id = peer;
        permission.relay_id = "permission:" + peer;
        permission.direction = RelayDirection::AllowPeerToUseThisNode;
        permission.client_node_id = peer;
        permission.exit_node_id = node_->node_id;
        permission.state = RelayTunnelState::TunnelApproved;
        permission.reason = "got permission";
        result.push_back(permission);
    }

    return result;
}

std::vector<ForwardingCapability> NodeController::forwardingCapabilities() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    std::map<std::string, ForwardingCapability> by_peer;

    auto touch = [&](const std::string& node_id) -> ForwardingCapability& {
        auto& cap = by_peer[node_id];
        cap.peer_node_id = node_id;
        return cap;
    };

    if (!node_) return {};

    for (const Peer& peer : node_->peers) {
        if (peer.node_id.empty() || peer.node_id == node_->node_id) continue;
        auto& cap = touch(peer.node_id);
        cap.online = cap.online || peer.sockets > 0;
    }

    for (const RouteRecord& route : ::routes.all_routes()) {
        if (route.node_id.empty() || route.node_id == node_->node_id) continue;
        auto& cap = touch(route.node_id);
        cap.route_available = true;
        cap.online = cap.online || route.sock != INVALID_SOCKET_FD || route.source == KnowledgeSource::RUNTIME;
    }

    const std::vector<RelayTunnelInfo> tunnels = node_->relay.tunnels();
    for (const RelayTunnelInfo& tunnel : tunnels) {
        if (tunnel.peer_node_id.empty()) continue;
        auto& cap = touch(tunnel.peer_node_id);
        const bool active = tunnel.state == RelayTunnelState::TunnelActive ||
            tunnel.state == RelayTunnelState::TunnelApproved;
        if (tunnel.direction == RelayDirection::UsePeerAsRelay) {
            cap.tunnel_out_approved = cap.tunnel_out_approved || active;
            cap.exit_enabled_by_peer = cap.exit_enabled_by_peer || active;
        }
        else {
            cap.tunnel_in_approved = cap.tunnel_in_approved || active;
        }
    }

    for (const std::string& peer : node_->relay.permitted_clients()) {
        if (peer.empty() || peer == node_->node_id) continue;
        auto& cap = touch(peer);
        cap.tunnel_in_approved = true;
    }

    const bool socks_running = node_->relay.socks5_running();
    const std::string socks_exit = node_->relay.socks5_exit_node_id();
    const int socks_port = node_->relay.socks5_port();
    for (auto& item : by_peer) {
        ForwardingCapability& cap = item.second;
        cap.local_exit_enabled = node_->relay.exit_enabled();
        cap.socks_available = socks_running && cap.peer_node_id == socks_exit;
        cap.socks_port = cap.socks_available ? socks_port : 0;
        RelayPeerStats stats = node_->relay.peer_stats(cap.peer_node_id);
        cap.active_sessions = stats.active_sessions;
        cap.bytes_in = stats.bytes_in;
        cap.bytes_out = stats.bytes_out;
    }

    std::vector<ForwardingCapability> result;
    result.reserve(by_peer.size());
    for (const auto& item : by_peer) result.push_back(item.second);

    std::sort(result.begin(), result.end(), [](const ForwardingCapability& left, const ForwardingCapability& right) {
        if (left.socks_available != right.socks_available) return left.socks_available > right.socks_available;
        if (left.tunnel_out_approved != right.tunnel_out_approved) return left.tunnel_out_approved > right.tunnel_out_approved;
        if (left.online != right.online) return left.online > right.online;
        if (left.route_available != right.route_available) return left.route_available > right.route_available;
        return left.peer_node_id < right.peer_node_id;
    });
    return result;
}

std::string NodeController::autoSelectForwardingExit() const
{
    const auto caps = forwardingCapabilities();
    for (const ForwardingCapability& cap : caps) {
        if (cap.tunnel_out_approved && cap.online && cap.route_available) {
            return cap.peer_node_id;
        }
    }
    for (const ForwardingCapability& cap : caps) {
        if (cap.tunnel_out_approved && cap.route_available) {
            return cap.peer_node_id;
        }
    }
    return {};
}

bool NodeController::useForwardingSocksExit(const std::string& node_id, int local_port)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (!node_ || !node_->node_running || node_id.empty()) return false;
    if (!node_->relay.is_running()) node_->relay.start();
    bool approved = false;
    for (const RelayTunnelInfo& tunnel : node_->relay.tunnels()) {
        if (tunnel.peer_node_id == node_id &&
            tunnel.direction == RelayDirection::UsePeerAsRelay &&
            tunnel.state == RelayTunnelState::TunnelActive) {
            approved = true;
            break;
        }
    }
    if (!approved) {
        if (node_->relay.socks5_running()) node_->relay.stop_socks5();
        const bool socks_started = node_->relay.start_socks5(node_id, local_port);
        const bool requested = node_->relay.request_tunnel(node_id);
        return socks_started && requested;
    }
    if (node_->relay.socks5_running()) node_->relay.stop_socks5();
    return node_->relay.start_socks5(node_id, local_port);
}

void NodeController::stopForwardingSocks()
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (node_) node_->relay.stop_socks5();
}

std::vector<MailListItem> NodeController::list_mail(const std::string& folder) const
{
    std::lock_guard<std::mutex> lock(mutex_);

    const std::string normalized = normalize_mail_folder(folder);
    std::vector<MailListItem> result;

    if (normalized == "receipts") {
        for (const MailReceipt& receipt : load_receipts()) {
            result.push_back(make_receipt_item(receipt));
        }

        return result;
    }

    for (const MailMessage& mail : load_mail_folder(normalized)) {
        result.push_back(make_mail_item(normalized, mail));
    }

    return result;
}

MailReadResult NodeController::read_mail(const std::string& id) const
{
    std::lock_guard<std::mutex> lock(mutex_);

    MailReadResult result;

    if (auto mail = ::read_mail(id)) {
        result.found = true;
        result.id = mail->id;
        result.created = mail->created;
        result.from = mail->from;
        result.to = mail->to;
        result.subject = mail->subject;
        result.body = mail->body;
        result.attempts = mail->attempts;
        result.objects = mail->attachments;

        for (const MailReceipt& receipt : load_receipts()) {
            if (receipt.mail_id == mail->id) {
                result.receipts.push_back(receipt);
            }
        }

        return result;
    }

    if (auto receipt = ::read_receipt(id)) {
        result.found = true;
        result.is_receipt = true;
        result.folder = "receipts";
        result.id = receipt->id;
        result.created = receipt->created;
        result.from = receipt->from;
        result.to = receipt->to;
        result.subject = receipt->mail_id;
        result.status = receipt->status;
    }

    return result;
}

bool NodeController::send_mail(
    const std::string& to,
    const std::string& text,
    const std::vector<MailObject>& objects)
{
    std::lock_guard<std::mutex> lock(mutex_);

    if (!node_ || !node_->node_running || to.empty()) {
        return false;
    }

    return node_->send_mail(to, text, objects);
}

bool NodeController::retry_mail(const std::string& id)
{
    std::lock_guard<std::mutex> lock(mutex_);

    if (!node_ || !node_->node_running || id.empty()) {
        return false;
    }

    return node_->retry_mail(id);
}

int NodeController::retry_all_mail()
{
    std::lock_guard<std::mutex> lock(mutex_);

    if (!node_ || !node_->node_running) {
        return 0;
    }

    return node_->retry_all_mail();
}

bool NodeController::delete_mail(const std::string& id)
{
    std::lock_guard<std::mutex> lock(mutex_);
    return delete_mail_object(id);
}

bool NodeController::startBootstrap(int seconds)
{
    std::lock_guard<std::mutex> lock(mutex_);

    if (!node_ || !node_->node_running || seconds <= 0) {
        return false;
    }

    node_->enable_bootstrap(seconds);
    writeSeedFiles(true);
    return true;
}

std::string NodeController::startLookup(const std::string& node_id, const std::string& purpose)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (!node_ || !node_->node_running) return {};
    return node_->start_lookup(node_id, purpose);
}

std::string NodeController::startResolve(const std::string& node_id)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (!node_ || !node_->node_running) return {};
    return node_->start_resolve(node_id);
}

std::string NodeController::startPunch(const std::string& node_id)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (!node_ || !node_->node_running) return {};
    return node_->start_punch(node_id);
}

bool NodeController::startSeedHttp()
{
    std::lock_guard<std::mutex> lock(mutex_);
    return writeSeedFiles(true);
}

bool NodeController::startBluetoothSeedBeacon()
{
    std::lock_guard<std::mutex> lock(mutex_);

    if (!node_ || !node_->node_running) {
        return false;
    }

    if (!seed_ || seed_->get_seed_url().empty()) {
        if (!writeSeedFiles(true)) {
            return false;
        }
    }

    return start_bluetooth_seed_advertising(seed_->get_seed_url());
}

void NodeController::stopBluetoothSeedBeacon()
{
    stop_bluetooth_seed_advertising();
}

BluetoothSeedStatus NodeController::bluetoothSeedStatus() const
{
    return get_bluetooth_seed_status();
}

bool NodeController::startLanSeedBeacon()
{
    std::lock_guard<std::mutex> lock(mutex_);

    if (!node_ || !node_->node_running) {
        return false;
    }

    if (!seed_ || seed_->get_seed_url().empty()) {
        if (!writeSeedFiles(true)) {
            return false;
        }
    }

    return start_lan_seed_advertising(seed_->get_seed_url());
}

void NodeController::stopLanSeedBeacon()
{
    stop_lan_seed_advertising();
}

LanSeedStatus NodeController::lanSeedStatus() const
{
    return get_lan_seed_status();
}
bool NodeController::generateSeedFiles()
{
    std::lock_guard<std::mutex> lock(mutex_);
    return writeSeedFiles(false);
}

std::vector<Peer> NodeController::peers() const
{
    std::lock_guard<std::mutex> lock(mutex_);

    if (!node_) {
        return {};
    }

    return node_->peers;
}

NodeRouteStatus NodeController::routes() const
{
    std::lock_guard<std::mutex> lock(mutex_);

    NodeRouteStatus status;
    status.bootstrap_routes = ::routes.bootstrap_count();
    status.hard_routes = ::routes.hard_count();
    status.runtime_routes = ::routes.runtime_count();

    status.soft_routes = count_soft_routes();

    return status;
}

std::string NodeController::seedUrl() const
{
    std::lock_guard<std::mutex> lock(mutex_);

    if (!seed_) {
        return {};
    }

    return seed_->get_seed_url();
}

bool NodeController::ensureNetworkReady()
{
#ifdef _WIN32
    if (network_ready_) {
        return true;
    }

    WSADATA wsaData;
    if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) {
        return false;
    }

    network_ready_ = true;
#endif

    return true;
}

void NodeController::cleanupNetwork()
{
#ifdef _WIN32
    if (network_ready_) {
        WSACleanup();
        network_ready_ = false;
    }
#endif
}

bool NodeController::writeSeedFiles(bool start_http)
{
    if (!node_ || !seed_) {
        return false;
    }

    const std::string seed_ip = detect_seed_ip();

    seed_->set_self_node(
        node_->node_id,
        seed_ip,
        node_->transport.port,
        40227);

    auto bootstrap_nodes =
        seed_->load_bootstrap_nodes("bootstrap.dat");

    for (const auto& peer : node_->runtime_bootstraps()) {
        add_or_update_seed_node(
            bootstrap_nodes,
            SeedBootstrapNode{ peer.node_id, peer.ip, peer.port });
    }

    const bool distributes_artifacts = node_->bootstrap_mode.load();
    if (distributes_artifacts) {
        add_or_update_seed_node(
            bootstrap_nodes,
            SeedBootstrapNode{
                node_->node_id,
                seed_ip,
                node_->transport.port
            });
        seed_->use_self_seed_url();
    }
    else {
        seed_->use_bootstrap_seed_url(bootstrap_nodes);
    }

    auto artifacts = distributes_artifacts
        ? seed_->load_artifacts("artifacts.dat")
        : std::vector<SeedArtifact>{};

    bool html_ok =
        seed_->generate_seed_html(
            "seed.html",
            bootstrap_nodes,
            artifacts);

    bool json_ok =
        seed_->generate_bootstrap_json(
            "bootstrap.json",
            bootstrap_nodes,
            artifacts);

    if (!html_ok || !json_ok) {
        return false;
    }

    if (start_http && distributes_artifacts) {
        return seed_->start_http_server(seed_ip, 40227);
    }

    return true;
}
