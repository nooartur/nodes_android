#pragma once

#include <string>
#include <vector>
#include <mutex>
#include <cstdint>

#include "net_platform.h"
#include "peer.h"
#include "bootstrap.h"

enum class KnowledgeSource
{
    BOOTSTRAP,
    HARD,
    SOFT,
    RUNTIME
};


struct RouteRecord
{
    std::string node_id;

    std::string ip;
    uint16_t port = 0;

    socket_t sock = INVALID_SOCKET_FD;

    KnowledgeSource source =
        KnowledgeSource::SOFT;

    int evidence = 0;
    int hops = 1;

    uint64_t timestamp = 0;
    uint64_t last_seen = 0;
};

class RouteManager
{
private:

    mutable std::mutex mutex_;

    std::vector<RouteRecord> bootstrap_routes_;
    std::vector<RouteRecord> hard_routes_;
    std::vector<RouteRecord> soft_routes_;
    std::vector<RouteRecord> runtime_routes_;
    std::string self_node_id_;

    bool is_self_node(const std::string& node_id) const;

public:

    RouteManager();

    void clear();
    void set_self_node_id(const std::string& node_id);

    size_t runtime_count() const;
    size_t hard_count() const;

    void dump_runtime() const;
    void dump_routes() const;
    void forget_socket(socket_t sock);

    //
    // bootstrap.h -> RouteManager
    //
    void load_bootstrap(
        const std::vector<BootstrapEntry>& list);

    void load_hard(
        const std::vector<Peer>& peers);

    void load_soft(
        const std::vector<RouteRecord>& routes);

    std::vector<RouteRecord> bootstrap_routes() const;
    std::vector<RouteRecord> all_routes() const;

    bool get_bootstrap_candidate(
        RouteRecord& result) const;

    bool get_hard_candidate(
        RouteRecord& result) const;

    bool find_node(
        const std::string& node_id,
        RouteRecord& result) const;

    //
    // runtime record
    //
    void remember_runtime(
        const RouteRecord& route);

    void remember_runtime(
        const std::string& node_id,
        const std::string& ip,
        uint16_t port,
        socket_t sock = INVALID_SOCKET_FD);

    size_t bootstrap_count() const;

    bool find_runtime_socket(
        const std::string& node_id,
        socket_t& sock
    ) const;

    bool find_runtime_route(
        const std::string& node_id,
        RouteRecord& rec
    ) const;
};

//void dump_runtime() const;

extern RouteManager routes;

