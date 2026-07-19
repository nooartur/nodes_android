#pragma once
#include <vector>
#include <string>
#include <fstream>
#include <sstream>
#include <iostream>
#include <cstdlib>

struct BootstrapEntry {
    std::string node_id;
    std::string ip;
    int port = 0;
};

inline std::vector<BootstrapEntry> load_bootstrap() {
    std::vector<BootstrapEntry> list;

    std::ifstream in("bootstrap.dat");

    if (!in.good()) {
        std::ofstream out("bootstrap.dat");
        return list;
    }

    std::string line;

    while (std::getline(in, line)) {
        std::stringstream ss(line);

        BootstrapEntry b;
        std::string addr;

        ss >> b.node_id >> addr;

        size_t pos = addr.find(":");
        if (pos == std::string::npos) continue;

        b.ip = addr.substr(0, pos);
        std::string port_str = addr.substr(pos + 1);
        b.port = port_str.empty() ? 0 : std::atoi(port_str.c_str());

        if (b.port != 0)
            list.push_back(b);
    }

    return list;
}

inline void add_bootstrap_entry(const BootstrapEntry& entry) {
    std::ifstream in("bootstrap.dat");
    std::vector<BootstrapEntry> list;

    std::string line;
    while (std::getline(in, line)) {
        std::stringstream ss(line);

        BootstrapEntry b;
        std::string addr;

        ss >> b.node_id >> addr;

        size_t pos = addr.find(":");
        if (pos == std::string::npos) continue;

        b.ip = addr.substr(0, pos);
        // ИСПРАВЛЕНО: используем atoi вместо stoi
        std::string port_str = addr.substr(pos + 1);
        b.port = port_str.empty() ? 0 : std::atoi(port_str.c_str());

        if (!b.node_id.empty())
            list.push_back(b);
    }

    bool updated = false;

    for (auto& b : list) {
        if (b.node_id == entry.node_id) {
            b.ip = entry.ip;
            b.port = entry.port;
            updated = true;
        }
    }

    if (!updated) {
        list.push_back(entry);
    }

    std::ofstream out("bootstrap.dat", std::ios::trunc);

    for (auto& b : list) {
        out << b.node_id << " "
            << b.ip << ":" << b.port << "\n";
    }
}