#pragma once

#include "net_platform.h"

#include <atomic>
#include <chrono>
#include <functional>
#include <iostream>
#include <string>
#include <thread>

#include "peer.h"
#include "routemanager.h"

class Discovery {
public:
    int port;

    std::atomic<bool> listener_running{ false };
    std::atomic<bool> broadcast_running{ false };
    socket_t listener_socket = INVALID_SOCKET_FD;
    socket_t broadcast_socket = INVALID_SOCKET_FD;
    std::thread listener_thread;
    std::thread broadcast_thread;

    Discovery(int p) : port(p) {}

    ~Discovery() {
        stop();
    }

    void wake_listener() {
        socket_t sock = socket(AF_INET, SOCK_DGRAM, 0);

        if (sock == INVALID_SOCKET_FD) {
            return;
        }

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);

        const char msg[] = "shutdown:0";

        sendto(
            sock,
            msg,
            (int)(sizeof(msg) - 1),
            0,
            (sockaddr*)&addr,
            sizeof(addr));

        CLOSE_SOCKET(sock);
    }

    void stop() {
        listener_running = false;
        broadcast_running = false;
        wake_listener();

        if (listener_socket != INVALID_SOCKET_FD) {
            CLOSE_SOCKET(listener_socket);
            listener_socket = INVALID_SOCKET_FD;
        }

        if (broadcast_socket != INVALID_SOCKET_FD) {
            CLOSE_SOCKET(broadcast_socket);
            broadcast_socket = INVALID_SOCKET_FD;
        }

        if (listener_thread.joinable()) {
            listener_thread.detach();
        }

        if (broadcast_thread.joinable()) {
            broadcast_thread.detach();
        }
    }

    void start_listener(std::function<void(Peer)> on_peer) {
        const int discovery_port = port;
        listener_running = true;

        listener_thread = std::thread([this, discovery_port, on_peer]() {
            socket_t sock = socket(AF_INET, SOCK_DGRAM, 0);

            if (sock == INVALID_SOCKET_FD) {
                listener_running = false;
                return;
            }

            sockaddr_in addr{};
            addr.sin_family = AF_INET;
            addr.sin_port = htons(discovery_port);
            addr.sin_addr.s_addr = INADDR_ANY;

            if (bind(sock, (sockaddr*)&addr, sizeof(addr)) < 0) {
                CLOSE_SOCKET(sock);
                listener_running = false;
                return;
            }

            listener_socket = sock;

            std::cout << "[DISCOVERY] Listening on " << discovery_port << std::endl;

            while (listener_running) {
                char buffer[256] = { 0 };

#ifdef _WIN32
                int addrlen = sizeof(addr);
#else
                socklen_t addrlen = sizeof(addr);
#endif

                sockaddr_in sender{};

                int bytes = recvfrom(
                    sock,
                    buffer,
                    sizeof(buffer),
                    0,
                    (sockaddr*)&sender,
                    &addrlen);

                if (!listener_running) {
                    break;
                }

                if (bytes <= 0) {
                    continue;
                }

                std::string data(buffer, bytes);

                if (data == "shutdown:0") {
                    continue;
                }

                size_t pos = data.find(":");
                if (pos == std::string::npos) {
                    continue;
                }

                Peer p;
                p.node_id = data.substr(0, pos);
                std::string port_str = data.substr(pos + 1);
                p.port = port_str.empty() ? 0 : std::atoi(port_str.c_str());

                if (p.node_id.empty() || p.port == 0) {
                    continue;
                }

                char ip[INET_ADDRSTRLEN];
                inet_ntop(AF_INET, &sender.sin_addr, ip, sizeof(ip));
                p.ip = ip;

                on_peer(p);
            }

            if (listener_socket == sock) {
                listener_socket = INVALID_SOCKET_FD;
                CLOSE_SOCKET(sock);
            }
        });
    }

    void start_broadcast(const std::string& node_id, int node_port) {
        const int discovery_port = port;
        broadcast_running = true;

        broadcast_thread = std::thread([this, discovery_port, node_id, node_port]() {
            socket_t sock = socket(AF_INET, SOCK_DGRAM, 0);

            if (sock == INVALID_SOCKET_FD) {
                broadcast_running = false;
                return;
            }

            int broadcastEnable = 1;
            setsockopt(
                sock,
                SOL_SOCKET,
                SO_BROADCAST,
                (char*)&broadcastEnable,
                sizeof(broadcastEnable));

            broadcast_socket = sock;

            sockaddr_in addr{};
            addr.sin_family = AF_INET;
            addr.sin_port = htons(discovery_port);
            addr.sin_addr.s_addr = INADDR_BROADCAST;

            std::string msg = node_id + ":" + std::to_string(node_port);

            while (broadcast_running) {
                sendto(
                    sock,
                    msg.c_str(),
                    (int)msg.size(),
                    0,
                    (sockaddr*)&addr,
                    sizeof(addr));

                for (int i = 0; i < 50 && broadcast_running; ++i) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                }
            }

            if (broadcast_socket == sock) {
                broadcast_socket = INVALID_SOCKET_FD;
                CLOSE_SOCKET(sock);
            }
        });
    }
};
