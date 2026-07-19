#pragma once

#include <cstdint>
#include <string>

struct BluetoothSeedStatus
{
    bool supported = false;
    bool broadcasting = false;
    std::string state = "unavailable";
    std::string last_error;
    std::string seed_url;
    std::string card;
    // The complete card may be longer than one legacy BLE advertising frame.
    std::string broadcast_payload;
    uint64_t cards_sent = 0;
    uint64_t cards_received = 0;
    uint64_t nearby_devices = 0;
    std::string last_received_card;
};

struct BluetoothSeedDiagnostics
{
    bool adapter_found = false;
    bool low_energy_supported = false;
    bool peripheral_role_supported = false;
    bool central_role_supported = false;
    bool publisher_start_ok = false;
    std::string adapter_id;
    std::string publisher_status;
    std::string error;
};

std::string build_bluetooth_seed_card(
    const std::string& node_id,
    const std::string& seed_url);

bool get_bluetooth_supported();

bool start_bluetooth_seed_advertising(
    const std::string& seed_url);

void stop_bluetooth_seed_advertising();

BluetoothSeedStatus get_bluetooth_seed_status();

BluetoothSeedDiagnostics get_bluetooth_seed_diagnostics();
