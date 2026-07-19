#pragma once

#include "packet.h"

struct CryptoUnwrapResult {
    Packet packet;
    bool recovery_required = false;
};

Packet crypto_wrap_packet(const Packet& packet);
Packet crypto_wrap_packet_force_weak(const Packet& packet);
Packet crypto_unwrap_packet(const Packet& packet);
CryptoUnwrapResult crypto_unwrap_packet_ex(const Packet& packet);
