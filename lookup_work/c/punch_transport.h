#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <ctime>
#include <functional>
#include <iomanip>
#include <memory>
#include <mutex>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "crypto_envelope.h"
#include "net_platform.h"
#include "packet.h"
#include "peer.h"
#include "peer_knowledge.h"
#include "serializer.h"

struct PunchObservation { std::string ip; int port = 0; std::string ticket; };

class PunchTransport {
    struct Endpoint { std::string ip; int port = 0; };
    struct Ticket { std::string node_id; Endpoint endpoint; std::uint64_t expires_at = 0; };
    struct DiscoveryWait {
        Endpoint representative; PunchObservation result; bool ready = false;
        std::condition_variable condition;
    };
    struct Route {
        std::string punch_id, peer_node_id; Endpoint endpoint;
        bool direct = false; std::uint64_t created_ms = 0, last_probe_ms = 0;
        std::uint64_t last_received = 0, last_sent = 0;
    };

    static constexpr const char* magic = "2P2-PUNCH/1";
    socket_t socket_ = INVALID_SOCKET_FD;
    std::atomic<bool> running_{ false };
    std::thread receive_thread_, maintenance_thread_;
    std::string node_id_;
    std::function<void(Packet)> on_packet_;
    std::function<void(const std::string&, const std::string&)> log_;
    std::mutex mutex_;
    std::unordered_map<std::string, Ticket> tickets_;
    std::unordered_map<std::string, std::shared_ptr<DiscoveryWait>> discoveries_;
    std::unordered_map<std::string, std::shared_ptr<Route>> routes_by_id_, routes_by_peer_;
    std::atomic<std::uint64_t> attempt_seconds_{ 30 }, keepalive_seconds_{ 15 };

    static std::uint64_t now_seconds() { return static_cast<std::uint64_t>(std::time(nullptr)); }
    static std::uint64_t now_ms() {
        return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
    }
    static std::string random_hex(std::size_t bytes) {
        static const char* hex = "0123456789abcdef";
        thread_local std::mt19937 generator{ std::random_device{}() };
        std::uniform_int_distribution<int> distribution(0, 255);
        std::string result; result.reserve(bytes * 2);
        for (std::size_t i = 0; i < bytes; ++i) { const int v = distribution(generator); result += hex[v >> 4]; result += hex[v & 15]; }
        return result;
    }
    static std::unordered_map<std::string, std::string> parse_fields(const std::string& header) {
        std::unordered_map<std::string, std::string> result; std::stringstream input(header); std::string line;
        std::getline(input, line); if (line != magic) return {};
        while (std::getline(input, line)) { const auto p = line.find('='); if (p != std::string::npos && p != 0) result.emplace(line.substr(0, p), line.substr(p + 1)); }
        return result;
    }
    static std::string value(const std::unordered_map<std::string, std::string>& fields, const char* key) {
        const auto it = fields.find(key); return it == fields.end() ? std::string{} : it->second;
    }
    static bool parse_int(const std::string& text, int& value_out) {
        std::stringstream input(text); return static_cast<bool>(input >> value_out) && input.eof();
    }
    static Endpoint endpoint_from(const sockaddr_in& address) {
        char ip[INET_ADDRSTRLEN]{}; inet_ntop(AF_INET, &address.sin_addr, ip, sizeof(ip));
        return { ip, static_cast<int>(ntohs(address.sin_port)) };
    }
    bool send_datagram(const Endpoint& endpoint,
        const std::unordered_map<std::string, std::string>& fields, const std::string& body = {}) {
        if (socket_ == INVALID_SOCKET_FD) return false;
        std::ostringstream header; header << magic << '\n';
        for (const auto& item : fields) header << item.first << '=' << item.second << '\n';
        header << "payload_size=" << body.size() << "\n\n";
        const std::string data = header.str() + body;
        sockaddr_in target{}; target.sin_family = AF_INET; target.sin_port = htons(static_cast<std::uint16_t>(endpoint.port));
        if (inet_pton(AF_INET, endpoint.ip.c_str(), &target.sin_addr) != 1) return false;
        return sendto(socket_, data.data(), static_cast<int>(data.size()), 0,
            reinterpret_cast<sockaddr*>(&target), sizeof(target)) == static_cast<int>(data.size());
    }
    std::unordered_map<std::string, std::string> signal(const char* kind, const Route& route) const {
        return { {"kind",kind},{"punch_id",route.punch_id},{"from",node_id_},{"to",route.peer_node_id} };
    }
    void mark_direct(const std::shared_ptr<Route>& route) {
        if (!route->direct) { route->direct = true; if (log_) log_("PUNCH_DIRECT", "id=" + route->punch_id + " peer=" + route->peer_node_id + " endpoint=" + route->endpoint.ip + ":" + std::to_string(route->endpoint.port)); }
    }
    void receive_loop() {
        std::vector<char> buffer(65536);
        while (running_) {
            sockaddr_in sender{};
#ifdef _WIN32
            int sender_size = sizeof(sender);
#else
            socklen_t sender_size = sizeof(sender);
#endif
            const int received = recvfrom(socket_, buffer.data(), static_cast<int>(buffer.size()), 0,
                reinterpret_cast<sockaddr*>(&sender), &sender_size);
            if (!running_) break;
            if (received <= 0) continue;
            const std::string data(buffer.data(), buffer.data() + received);
            const auto split = data.find("\n\n"); if (split == std::string::npos) continue;
            const auto fields = parse_fields(data.substr(0, split)); if (fields.empty()) continue;
            int payload_size = -1; if (!parse_int(value(fields, "payload_size"), payload_size) || payload_size < 0 || static_cast<std::size_t>(payload_size) != data.size() - split - 2) continue;
            const std::string body = data.substr(split + 2); const Endpoint source = endpoint_from(sender);
            const std::string kind = value(fields, "kind");
            if (kind == "DISCOVER") handle_discover(fields, source);
            else if (kind == "OBSERVED") handle_observed(fields, source);
            else if (kind == "PROBE" || kind == "PROBE_ACK" || kind == "KEEPALIVE") handle_signal(kind, fields, source);
            else if (kind == "DATA") handle_data(fields, body, source);
        }
    }
    void handle_discover(const std::unordered_map<std::string, std::string>& fields, const Endpoint& source) {
        const auto node = value(fields, "node_id"), nonce = value(fields, "nonce");
        if (node.size() != 32 || nonce.size() < 16 || nonce.size() > 160) return;
        const auto ticket = random_hex(32);
        {
            std::lock_guard<std::mutex> guard(mutex_);
            tickets_[ticket] = { node, source, now_seconds() + 30 };
        }
        send_datagram(source, { {"kind","OBSERVED"},{"nonce",nonce},{"ticket",ticket},{"ip",source.ip},{"port",std::to_string(source.port)} });
    }
    void handle_observed(const std::unordered_map<std::string, std::string>& fields, const Endpoint& source) {
        const auto nonce = value(fields, "nonce");
        int port = 0;
        if (!parse_int(value(fields, "port"), port) || port <= 0 || port > 65535) return;
        std::shared_ptr<DiscoveryWait> pending;
        bool accepted = false;
        {
            std::lock_guard<std::mutex> guard(mutex_);
            const auto it = discoveries_.find(nonce);
            if (it != discoveries_.end() &&
                it->second->representative.ip == source.ip &&
                it->second->representative.port == source.port) {
                pending = it->second;
                pending->result = { value(fields, "ip"), port, value(fields, "ticket") };
                pending->ready = true;
                accepted = true;
            }
        }
        if (!accepted) return;
        pending->condition.notify_all();
    }
    void handle_signal(const std::string& kind,
        const std::unordered_map<std::string, std::string>& fields, const Endpoint& source) {
        std::shared_ptr<Route> route;
        bool accepted = false;
        {
            std::lock_guard<std::mutex> guard(mutex_);
            const auto it = routes_by_id_.find(value(fields, "punch_id"));
            if (it != routes_by_id_.end() &&
                value(fields, "to") == node_id_ &&
                value(fields, "from") == it->second->peer_node_id) {
                route = it->second;
                route->endpoint = source;
                route->last_received = now_seconds();
                if (kind == "PROBE" || kind == "PROBE_ACK") mark_direct(route);
                accepted = true;
            }
        }
        if (!accepted) return;
        if (kind == "PROBE") send_datagram(source, signal("PROBE_ACK", *route));
    }
    void handle_data(const std::unordered_map<std::string, std::string>& fields,
        const std::string& body, const Endpoint& source) {
        std::shared_ptr<Route> route;
        bool accepted = false;
        {
            std::lock_guard<std::mutex> guard(mutex_);
            const auto it = routes_by_id_.find(value(fields, "punch_id"));
            if (it != routes_by_id_.end() && it->second->direct &&
                value(fields, "to") == node_id_ &&
                value(fields, "from") == it->second->peer_node_id) {
                route = it->second;
                route->endpoint = source;
                route->last_received = now_seconds();
                accepted = true;
            }
        }
        if (!accepted) return;
        try {
            CryptoUnwrapResult unwrap = crypto_unwrap_packet_ex(deserialize(body)); if (unwrap.recovery_required || !on_packet_) return;
            if (unwrap.packet.from != route->peer_node_id || unwrap.packet.to != node_id_) return;
            unwrap.packet.from_ip = source.ip; unwrap.packet.from_port = source.port; unwrap.packet.listen_port = source.port;
            on_packet_(std::move(unwrap.packet));
        }
        catch (...) { if (log_) log_("PUNCH_DATAGRAM_REJECT", "invalid encrypted payload"); }
    }
    void maintenance_loop() {
        while (running_) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            const auto ms = now_ms(), seconds = now_seconds(); std::vector<std::pair<Endpoint,std::unordered_map<std::string,std::string>>> sends;
            { std::lock_guard<std::mutex> lock(mutex_);
              for (auto it = routes_by_peer_.begin(); it != routes_by_peer_.end();) {
                auto route = it->second;
                if (!route->direct && ms > route->created_ms + attempt_seconds_.load() * 1000) { routes_by_id_.erase(route->punch_id); if (log_) log_("PUNCH_FAILED", "id="+route->punch_id+" peer="+route->peer_node_id); it = routes_by_peer_.erase(it); continue; }
                if (route->direct && route->last_received + std::max<std::uint64_t>(15, keepalive_seconds_.load() * 3) < seconds) { routes_by_id_.erase(route->punch_id); if (log_) log_("PUNCH_EXPIRED", "id="+route->punch_id+" peer="+route->peer_node_id); it = routes_by_peer_.erase(it); continue; }
                if (!route->direct && ms >= route->last_probe_ms + 500) { route->last_probe_ms = ms; sends.push_back({route->endpoint,signal("PROBE",*route)}); }
                else if (route->direct && route->last_sent + keepalive_seconds_.load() <= seconds) { route->last_sent = seconds; sends.push_back({route->endpoint,signal("KEEPALIVE",*route)}); }
                ++it;
              }
              for (auto it=tickets_.begin();it!=tickets_.end();) if(it->second.expires_at<seconds) it=tickets_.erase(it); else ++it; }
            for (const auto& item : sends) send_datagram(item.first, item.second);
        }
    }

public:
    ~PunchTransport() { stop(); }
    void configure(std::uint64_t attempt_seconds, std::uint64_t keepalive_seconds) {
        attempt_seconds_ = std::clamp<std::uint64_t>(attempt_seconds, 5, 120);
        keepalive_seconds_ = std::clamp<std::uint64_t>(keepalive_seconds, 5, 60);
    }
    bool start(const std::string& node_id, int port, std::function<void(Packet)> on_packet,
        std::function<void(const std::string&,const std::string&)> logger) {
        if (running_) return true; node_id_ = node_id; on_packet_ = std::move(on_packet); log_ = std::move(logger);
        socket_ = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP); if (socket_ == INVALID_SOCKET_FD) return false;
        sockaddr_in local{}; local.sin_family=AF_INET; local.sin_port=htons(static_cast<std::uint16_t>(port)); local.sin_addr.s_addr=INADDR_ANY;
        if (bind(socket_,reinterpret_cast<sockaddr*>(&local),sizeof(local))<0){CLOSE_SOCKET(socket_);socket_=INVALID_SOCKET_FD;return false;}
#ifdef _WIN32
        DWORD timeout=1000; setsockopt(socket_,SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<const char*>(&timeout),sizeof(timeout));
#else
        timeval timeout{1,0}; setsockopt(socket_,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof(timeout));
#endif
        running_=true; receive_thread_=std::thread([this]{receive_loop();}); maintenance_thread_=std::thread([this]{maintenance_loop();});
        if(log_)log_("PUNCH_UDP_LISTEN","port="+std::to_string(port)); return true;
    }
    void stop() {
        if(!running_.exchange(false))return; if(socket_!=INVALID_SOCKET_FD){CLOSE_SOCKET(socket_);socket_=INVALID_SOCKET_FD;}
        if(receive_thread_.joinable())receive_thread_.join(); if(maintenance_thread_.joinable())maintenance_thread_.join();
        std::lock_guard<std::mutex> lock(mutex_); tickets_.clear(); discoveries_.clear(); routes_by_id_.clear(); routes_by_peer_.clear();
    }
    bool discover(const Peer& representative, PunchObservation& result) {
        if(!running_||!peer_endpoint_valid(representative))return false; const auto nonce=random_hex(16); auto pending=std::make_shared<DiscoveryWait>(); pending->representative={representative.ip,representative.port};
        {std::lock_guard<std::mutex>lock(mutex_);discoveries_[nonce]=pending;}
        send_datagram(pending->representative,{{"kind","DISCOVER"},{"node_id",node_id_},{"nonce",nonce}});
        std::unique_lock<std::mutex> lock(mutex_); const bool ready=pending->condition.wait_for(lock,std::chrono::seconds(5),[&]{return pending->ready||!running_;});
        discoveries_.erase(nonce); if(!ready||!pending->ready)return false; result=pending->result; return true;
    }
    bool validate_ticket(const std::string& ticket,const std::string& node,const std::string& ip,int port){
        std::lock_guard<std::mutex>lock(mutex_);const auto it=tickets_.find(ticket);if(it==tickets_.end())return false;const auto value=it->second;tickets_.erase(it);
        return value.expires_at>=now_seconds()&&value.node_id==node&&value.endpoint.ip==ip&&value.endpoint.port==port;
    }
    void prepare(const std::string& punch_id,const std::string& peer,const std::string& ip,int port){
        auto route=std::make_shared<Route>();route->punch_id=punch_id;route->peer_node_id=peer;route->endpoint={ip,port};route->created_ms=now_ms();route->last_received=now_seconds();
        std::lock_guard<std::mutex>lock(mutex_);routes_by_id_[punch_id]=route;routes_by_peer_[peer]=route;if(log_)log_("PUNCH_PROBING","id="+punch_id+" peer="+peer+" endpoint="+ip+":"+std::to_string(port));
    }
    bool has_direct(const std::string& peer){std::lock_guard<std::mutex>lock(mutex_);const auto it=routes_by_peer_.find(peer);return it!=routes_by_peer_.end()&&it->second->direct&&it->second->last_received+45>=now_seconds();}
    bool try_send(const std::string& peer,const Packet& packet,bool force_weak=false){
        std::shared_ptr<Route> route;{std::lock_guard<std::mutex>lock(mutex_);const auto it=routes_by_peer_.find(peer);if(it==routes_by_peer_.end()||!it->second->direct)return false;route=it->second;}
        const std::string body=serialize(force_weak?crypto_wrap_packet_force_weak(packet):crypto_wrap_packet(packet));if(body.size()>1050)return false;
        const bool sent=send_datagram(route->endpoint,{{"kind","DATA"},{"punch_id",route->punch_id},{"from",node_id_},{"to",peer}},body);if(sent){std::lock_guard<std::mutex>lock(mutex_);route->last_sent=now_seconds();}return sent;
    }
};
