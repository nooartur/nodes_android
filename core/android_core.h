#pragma once

#include <string>
#include <vector>

namespace p2p::android
{
struct CoreSnapshot
{
    std::string node_id;
    std::string status;
    std::string storage_path;
    std::string log_path;
    std::vector<std::string> bootstrap_peers;
    std::vector<std::string> peers;
    std::vector<std::string> events;
};

bool set_storage_path(const std::string& path);
CoreSnapshot snapshot();
void append_event(const std::string& event);
}
