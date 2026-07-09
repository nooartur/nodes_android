#pragma once

#include <cstdint>
#include <string>

struct LanSeedStatus
{
    bool broadcasting = false;
    std::string state = "stopped";
    std::string last_error;
    std::string seed_url;
    std::string card;
    std::string last_received_card;
    std::string last_received_from;
    uint64_t broadcasts_sent = 0;
    uint64_t cards_received = 0;
    uint64_t nearby_devices = 0;
    int port = 40228;
};

std::string build_lan_seed_card(
    const std::string& node_id,
    const std::string& seed_url);

bool start_lan_seed_advertising(
    const std::string& seed_url);

void stop_lan_seed_advertising();

LanSeedStatus get_lan_seed_status();
