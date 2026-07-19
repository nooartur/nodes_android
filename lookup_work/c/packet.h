#pragma once
#include <string>
#include <sstream>
#include <cstdint>

struct Packet {

    // =========================
    // NETWORK META
    // =========================

    std::string from_ip;

  //  std::string from_id;

    int from_port = 0;

    // =========================
    // PROTOCOL V2
    // =========================

    int version = 2;

    std::string id;

    std::string from;
    std::string to;

    std::string category;
    std::string type;

    uint64_t timestamp = 0;

    int ttl = 0;
    int hops = 0;

    int source_port = 0;
    int listen_port = 0;

    size_t payload_size = 0;

    std::string payload;

    std::string reply_to;

    // Reserved relay envelope fields.  They make a relay session explicit and
    // prevent future data forwarding from being guessed from peer identity.
    std::string relay_id;
    std::string client_node_id;
    std::string exit_node_id;
    int hop_count = 0;
    std::string direction;
    std::string session_id;
    std::string destination_host;
    int destination_port = 0;
    std::string reason;

};
