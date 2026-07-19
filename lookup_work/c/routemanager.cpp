#include "routemanager.h"
#include <algorithm>

RouteManager routes;

bool RouteManager::is_self_node(const std::string& node_id) const
{
    return !self_node_id_.empty() && node_id == self_node_id_;
}

void RouteManager::set_self_node_id(const std::string& node_id)
{
    std::lock_guard<std::mutex> lock(mutex_);
    self_node_id_ = node_id;

    auto remove_self = [this](std::vector<RouteRecord>& list) {
        list.erase(
            std::remove_if(
                list.begin(),
                list.end(),
                [this](const RouteRecord& route) {
                    return is_self_node(route.node_id);
                }),
            list.end());
    };

    remove_self(bootstrap_routes_);
    remove_self(hard_routes_);
    remove_self(soft_routes_);
    remove_self(runtime_routes_);
}

RouteManager::RouteManager()
{
}

void RouteManager::clear()
{
    std::lock_guard<std::mutex> lock(mutex_);

    bootstrap_routes_.clear();
    hard_routes_.clear();
    soft_routes_.clear();
    runtime_routes_.clear();
}

void RouteManager::load_bootstrap(
    const std::vector<BootstrapEntry>& list)
{
    std::lock_guard<std::mutex> lock(mutex_);

    bootstrap_routes_.clear();

    for (const auto& b : list)
    {
        if (is_self_node(b.node_id)) {
            continue;
        }
        RouteRecord rec;

        rec.node_id = b.node_id;
        rec.ip = b.ip;
        rec.port = (uint16_t)b.port;

        rec.source =
            KnowledgeSource::BOOTSTRAP;

        bootstrap_routes_.push_back(rec);
    }
}

void RouteManager::load_hard(
    const std::vector<Peer>& peers)
{
    std::lock_guard<std::mutex> lock(mutex_);

    hard_routes_.clear();

    for (const auto& p : peers)
    {
        if (is_self_node(p.node_id)) {
            continue;
        }
        RouteRecord rec;

        rec.node_id = p.node_id;
        rec.ip = p.ip;
        rec.port = p.port;

        rec.source =
            KnowledgeSource::HARD;

        hard_routes_.push_back(rec);
    }
}

void RouteManager::load_soft(
    const std::vector<RouteRecord>& routes)
{
    std::lock_guard<std::mutex> lock(mutex_);

    soft_routes_.clear();

    for (const auto& route : routes)
    {
        if (!is_self_node(route.node_id)) {
            soft_routes_.push_back(route);
        }
    }
}

std::vector<RouteRecord> RouteManager::bootstrap_routes() const
{
    std::lock_guard<std::mutex> lock(mutex_);

    return bootstrap_routes_;
}

std::vector<RouteRecord> RouteManager::all_routes() const
{
    std::lock_guard<std::mutex> lock(mutex_);

    std::vector<RouteRecord> result;
    result.reserve(
        runtime_routes_.size() +
        bootstrap_routes_.size() +
        hard_routes_.size() +
        soft_routes_.size());

    result.insert(result.end(), runtime_routes_.begin(), runtime_routes_.end());
    result.insert(result.end(), bootstrap_routes_.begin(), bootstrap_routes_.end());
    result.insert(result.end(), hard_routes_.begin(), hard_routes_.end());
    result.insert(result.end(), soft_routes_.begin(), soft_routes_.end());

    return result;
}

bool RouteManager::get_bootstrap_candidate(
    RouteRecord& result) const
{
    std::lock_guard<std::mutex> lock(mutex_);

    if (bootstrap_routes_.empty())
        return false;

    result = bootstrap_routes_.front();

    return true;
}

bool RouteManager::get_hard_candidate(
    RouteRecord& result) const
{
    std::lock_guard<std::mutex> lock(mutex_);

    if (hard_routes_.empty())
        return false;

    result = hard_routes_.front();

    return true;
}

bool RouteManager::find_node(
    const std::string& node_id,
    RouteRecord& result) const
{
    std::lock_guard<std::mutex> lock(mutex_);

    for (const auto& r : runtime_routes_)
    {
        if (r.node_id == node_id)
        {
            result = r;
            return true;
        }
    }

    for (const auto& r : bootstrap_routes_)
    {
        if (r.node_id == node_id)
        {
            result = r;
            return true;
        }
    }

    for (const auto& r : hard_routes_)
    {
        if (r.node_id == node_id)
        {
            result = r;
            return true;
        }
    }

    for (const auto& r : soft_routes_)
    {
        if (r.node_id == node_id)
        {
            result = r;
            return true;
        }
    }

    return false;
}

void RouteManager::remember_runtime(
    const RouteRecord& route)
{
    std::lock_guard<std::mutex> lock(mutex_);

    if (is_self_node(route.node_id))
    {
        return;
    }

    for (auto& r : runtime_routes_)
    {
        if (r.node_id == route.node_id)
        {
            socket_t existing_sock = r.sock;

            r = route;

            if (route.sock == INVALID_SOCKET_FD &&
                existing_sock != INVALID_SOCKET_FD)
            {
                r.sock = existing_sock;
            }

            return;
        }
    }

    runtime_routes_.push_back(route);

}

void RouteManager::remember_runtime(
    const std::string& node_id,
    const std::string& ip,
    uint16_t port,
    socket_t sock)
{
    RouteRecord rec;

    rec.node_id = node_id;
    rec.ip = ip;
    rec.port = port;
    rec.sock = sock;

    rec.source =
        KnowledgeSource::RUNTIME;

    remember_runtime(rec);

}

void RouteManager::dump_runtime() const
{
    std::lock_guard<std::mutex> lock(mutex_);

    printf(
        "\n[ROUTES] runtime routes (%u)\n",
        (unsigned)runtime_routes_.size());

    for (const auto& r : runtime_routes_)
    {
        printf(
            "  %s %s:%u sock=%lld\n",
            r.node_id.c_str(),
            r.ip.c_str(),
            (unsigned)r.port,
            (long long)r.sock
        );
    }
}

void RouteManager::dump_routes() const
{
    std::lock_guard<std::mutex> lock(mutex_);

    printf("\n");
    printf("[ROUTES]\n");

    printf(
        "BOOTSTRAP: %u\n",
        (unsigned)bootstrap_routes_.size());

    printf(
        "HARD:      %u\n",
        (unsigned)hard_routes_.size());

    printf(
        "SOFT:      %u\n",
        (unsigned)soft_routes_.size());

    printf(
        "RUNTIME:   %u\n",
        (unsigned)runtime_routes_.size());

    printf("\n");

    if (!bootstrap_routes_.empty())
    {
        printf("[BOOTSTRAP ROUTES]\n");

        for (const auto& r : bootstrap_routes_)
        {
            printf(
                "  %s %s:%u\n",
                r.node_id.c_str(),
                r.ip.c_str(),
                (unsigned)r.port);
        }

        printf("\n");
    }

    if (!hard_routes_.empty())
    {
        printf("[HARD ROUTES]\n");

        for (const auto& r : hard_routes_)
        {
            printf(
                "  %s %s:%u\n",
                r.node_id.c_str(),
                r.ip.c_str(),
                (unsigned)r.port);
        }

        printf("\n");
    }

    if (!runtime_routes_.empty())
    {
        printf("[RUNTIME ROUTES]\n");

        for (const auto& r : runtime_routes_)
        {
            printf(
                "  %s %s:%u sock=%lld\n",
                r.node_id.c_str(),
                r.ip.c_str(),
                (unsigned)r.port,
                (long long)r.sock);
        }

        printf("\n");
    }

 //   printf(
  //      "[ROUTES INSTANCE] %p\n",
 //       (void*)this
 //   );

}

size_t RouteManager::bootstrap_count() const
{
    std::lock_guard<std::mutex> lock(mutex_);

    return bootstrap_routes_.size();
}

size_t RouteManager::runtime_count() const
{
    std::lock_guard<std::mutex> lock(mutex_);

    return runtime_routes_.size();
}

size_t RouteManager::hard_count() const
{
    std::lock_guard<std::mutex> lock(mutex_);

    return hard_routes_.size();
}

void RouteManager::forget_socket(socket_t sock)
{
    std::lock_guard<std::mutex> lock(mutex_);


    for (auto& r : runtime_routes_)
    {
        if (r.sock == sock)
        {
            r.sock = INVALID_SOCKET_FD;
        }
    }
}

bool RouteManager::find_runtime_socket(
    const std::string& node_id,
    socket_t& sock
) const
{
    std::lock_guard<std::mutex> lock(mutex_);

    for (const auto& r : runtime_routes_)
    {
        if (r.node_id == node_id &&
            r.sock != INVALID_SOCKET_FD)
        {
            sock = r.sock;
            return true;
        }
    }

    return false;
}

bool RouteManager::find_runtime_route(
    const std::string& node_id,
    RouteRecord& rec
) const
{
    std::lock_guard<std::mutex> lock(mutex_);

    for (const auto& r : runtime_routes_)
    {
        if (r.node_id == node_id)
        {
            rec = r;
            return true;
        }
    }

    return false;
}
