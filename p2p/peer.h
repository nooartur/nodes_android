#pragma once
#include <string>

struct Peer {
    std::string node_id;
    std::string ip;
    int port = 0;
    int sockets = 0;
};
