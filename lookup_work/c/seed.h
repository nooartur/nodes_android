#pragma once

#include <string>
#include <vector>
#include <cstdint>
#include <atomic>
#include <thread>
#include <functional>

#include "net_platform.h"

struct SeedBootstrapNode {
    std::string node_id;
    std::string ip;
    int port = 0;
    int http_port = 40227;
    std::string seed_url;
    std::string bootstrap_json_url;
};

struct SeedArtifact {
    std::string os;        // windows, linux, freebsd, android
    std::string arch;      // x64, x86, arm64
    std::string name;      // nodes.exe, node, node.apk
    std::string version;   // 0.1
    std::string hash;
    std::string url;
    uint64_t size = 0;
};

class SeedManager {
public:
    SeedManager();
    ~SeedManager();

    
        // Main entry point.
        // Reads bootstrap.dat and artifact database,
        // generates seed.html and bootstrap.json,
        // optionally starts a tiny HTTP server.
        bool enable_seed_mode();

    // Stops HTTP seed server if it is running.
    void disable_seed_mode();

    // Reads bootstrap.dat and converts it into structured bootstrap list.
    std::vector<SeedBootstrapNode> load_bootstrap_nodes(const std::string& path);

    // Reads local artifact/museum database and prepares downloadable builds.
    std::vector<SeedArtifact> load_artifacts(const std::string& path);

    // Later GUI will render this URL as QR code.
    std::string get_seed_url() const;

    // Bootstrap nodes advertise their own HTTP endpoint. Ordinary nodes
    // advertise a bootstrap endpoint and never pretend to be distributors.
    void use_self_seed_url();
    bool use_bootstrap_seed_url(const std::vector<SeedBootstrapNode>& nodes);
    void set_distribution_guard(std::function<bool()> guard);

    // Later GUI or platform layer may share this file through Bluetooth/NFC/Nearby Share.
    std::string get_seed_file_path() const;

    void set_self_node(
        const std::string& node_id,
        const std::string& ip,
        int port,
        int http_port = 40227
    );

    // Generates standalone seed.html.
    // This file must work both:
    // 1. as local file opened by double click;
    // 2. as HTTP page served from / or /seed.html.
    std::string generate_seed_html_string(
        const std::vector<SeedBootstrapNode>& bootstrap_nodes,
        const std::vector<SeedArtifact>& artifacts
    );

    bool generate_seed_html(
        const std::string& output_path,
        const std::vector<SeedBootstrapNode>& bootstrap_nodes,
        const std::vector<SeedArtifact>& artifacts
    );

    // Generates machine-readable bootstrap.json.
    std::string generate_bootstrap_json_string(
        const std::vector<SeedBootstrapNode>& bootstrap_nodes,
        const std::vector<SeedArtifact>& artifacts
    );

    bool generate_bootstrap_json(
        const std::string& output_path,
        const std::vector<SeedBootstrapNode>& bootstrap_nodes,
        const std::vector<SeedArtifact>& artifacts
    );

    bool write_file_if_changed(
        const std::string& path,
        const std::string& content
    );

    // Starts minimal HTTP server.
    // Endpoints:
    //   /
    //   /seed.html
    //   /bootstrap.json
    //   /bootstrap.dat
    bool start_http_server(const std::string& bind_ip, int port);

    // Optional LAN announcement.
    // Sends UDP broadcast:
    // 2P2_SEED_AVAILABLE <url>
    bool broadcast_seed_url();
    

private:
    std::atomic<bool> http_running_{ false };
    socket_t http_socket_ = INVALID_SOCKET_FD;
    std::thread http_thread_;
    int http_port_ = 0;
    std::string seed_url_;
    std::string seed_file_path;
    SeedBootstrapNode self_node_;
    bool has_self_node_ = false;
    std::function<bool()> distribution_guard_;

    void wake_http_listener();
    void http_server_loop();
    std::string build_runtime_bootstrap_dat();
    bool artifact_distribution_allowed() const;
};

