#include "android_core.h"

#include <algorithm>
#include <ctime>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#ifndef _WIN32
#include <unistd.h>
#endif

#include "../identity.h"

namespace p2p::android
{
namespace
{
std::mutex state_mutex;
std::string storage_path;
std::vector<std::string> event_log;

std::vector<std::string> read_lines(const std::string& filename)
{
    std::ifstream in(filename);
    std::vector<std::string> lines;
    std::string line;

    while (std::getline(in, line))
    {
        if (!line.empty())
        {
            lines.push_back(line);
        }
    }

    return lines;
}

std::string join_path(const std::string& dir, const std::string& file)
{
    if (dir.empty())
    {
        return file;
    }

    const char last = dir.back();
    if (last == '/' || last == '\\')
    {
        return dir + file;
    }

    return dir + "/" + file;
}

void push_event_locked(const std::string& event)
{
    event_log.push_back(event);
    if (event_log.size() > 200)
    {
        event_log.erase(event_log.begin(), event_log.begin() + 50);
    }
}
}

bool set_storage_path(const std::string& path)
{
    std::lock_guard<std::mutex> lock(state_mutex);
    storage_path = path;

#ifndef _WIN32
    if (!storage_path.empty() && chdir(storage_path.c_str()) != 0)
    {
        push_event_locked("storage chdir failed: " + storage_path);
        return false;
    }
#endif

    push_event_locked("storage path: " + storage_path);
    return true;
}

CoreSnapshot snapshot()
{
    std::lock_guard<std::mutex> lock(state_mutex);

    Identity identity = load_or_create_identity();

    CoreSnapshot result;
    result.node_id = identity.node_id;
    result.status = "ANDROID NODE STARTED";
    result.storage_path = storage_path;
    result.log_path = join_path(storage_path, node_log_filename());
    result.bootstrap_peers = read_lines("bootstrap.dat");
    result.peers = read_lines("peers.dat");

    if (result.bootstrap_peers.empty())
    {
        result.bootstrap_peers.push_back("bootstrap.dat is empty or missing");
    }

    if (result.peers.empty())
    {
        result.peers.push_back("peers.dat is empty or missing");
    }

    std::stringstream ss;
    ss << "snapshot "
       << static_cast<unsigned long long>(std::time(nullptr))
       << " node_id=" << result.node_id;
    push_event_locked(ss.str());

    result.events = event_log;
    return result;
}

void append_event(const std::string& event)
{
    std::lock_guard<std::mutex> lock(state_mutex);
    push_event_locked(event);
}
}
