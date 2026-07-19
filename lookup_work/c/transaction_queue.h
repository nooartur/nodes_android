#pragma once

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#include "base64.h"
#include "packet.h"
#include "serializer.h"

struct PersistentTransaction {
    Packet packet;
    std::uint64_t created_at = 0;
    std::uint64_t next_attempt = 0;
    int attempts = 0;
    bool force_weak = false;
};

class TransactionQueue {
    std::filesystem::path root_{ "transactions" };
    std::mutex mutex_;
    static constexpr std::uint64_t lifetime_seconds_ = 30ull * 24 * 60 * 60;

    static bool safe_id(const std::string& value) {
        return !value.empty() && value.size() <= 128 &&
            std::all_of(value.begin(), value.end(), [](unsigned char c) {
                return std::isalnum(c) || c == '-' || c == '_';
            });
    }

    static bool durable(const Packet& packet) {
        if (packet.category == "DATA" || packet.category == "MAIL" || packet.category == "PACKAGE") return true;
        if (packet.category != "RELAY" || !packet.session_id.empty()) return false;
        return packet.type == "RELAY_REQUEST" || packet.type == "RELAY_APPROVE" ||
            packet.type == "RELAY_REJECT" || packet.type == "RELAY_CANCEL" || packet.type == "RELAY_CLOSE";
    }

    std::filesystem::path path_for(const std::string& id) const { return root_ / (id + ".txn"); }

    bool read_unlocked(const std::filesystem::path& path, PersistentTransaction& item) const {
        try {
            std::ifstream in(path, std::ios::binary);
            if (!in) return false;
            std::unordered_map<std::string, std::string> values;
            std::string line;
            while (std::getline(in, line)) {
                const auto pos = line.find('=');
                if (pos != std::string::npos) values[line.substr(0, pos)] = line.substr(pos + 1);
            }
            if (!values.count("payload")) return false;
            item.created_at = std::strtoull(values["created_at"].c_str(), nullptr, 10);
            item.next_attempt = std::strtoull(values["next_attempt"].c_str(), nullptr, 10);
            item.attempts = std::atoi(values["attempts"].c_str());
            item.force_weak = values["force_weak"] == "1";
            item.packet = deserialize(base64_decode(values["payload"]));
            return safe_id(item.packet.id) && durable(item.packet);
        }
        catch (...) { return false; }
    }

    void write_unlocked(const std::filesystem::path& path, const PersistentTransaction& item) const {
        std::filesystem::create_directories(root_);
        const auto temp = path.string() + ".tmp";
        const std::string wire = serialize(item.packet);
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        out << "version=1\n"
            << "created_at=" << item.created_at << "\n"
            << "next_attempt=" << item.next_attempt << "\n"
            << "attempts=" << item.attempts << "\n"
            << "force_weak=" << (item.force_weak ? 1 : 0) << "\n"
            << "payload=" << base64_encode(reinterpret_cast<const unsigned char*>(wire.data()), wire.size()) << "\n";
        out.close();
        std::error_code ec;
        std::filesystem::remove(path, ec);
        ec.clear();
        std::filesystem::rename(temp, path, ec);
        if (ec) std::filesystem::remove(temp, ec);
    }

    std::vector<PersistentTransaction> load_unlocked(
        const std::string& target, std::uint64_t now, std::size_t limit, bool due_only) {
        std::vector<PersistentTransaction> result;
        if (!std::filesystem::exists(root_)) return result;
        for (const auto& entry : std::filesystem::directory_iterator(root_)) {
            if (!entry.is_regular_file() || entry.path().extension() != ".txn") continue;
            PersistentTransaction item;
            if (!read_unlocked(entry.path(), item)) continue;
            if (now >= item.created_at && now - item.created_at >= lifetime_seconds_) {
                std::error_code ec;
                std::filesystem::remove(entry.path(), ec);
                continue;
            }
            if ((!target.empty() && item.packet.to != target) || (due_only && item.next_attempt > now)) continue;
            result.push_back(std::move(item));
        }
        std::sort(result.begin(), result.end(), [](const auto& a, const auto& b) {
            return a.next_attempt == b.next_attempt ? a.created_at < b.created_at : a.next_attempt < b.next_attempt;
        });
        if (result.size() > limit) result.resize(limit);
        return result;
    }

public:
    bool enqueue(const Packet& packet, bool force_weak = false) {
        if (!durable(packet) || !safe_id(packet.id)) return false;
        std::lock_guard<std::mutex> lock(mutex_);
        std::filesystem::create_directories(root_);
        const auto path = path_for(packet.id);
        if (std::filesystem::exists(path)) return true;
        const auto now = static_cast<std::uint64_t>(std::time(nullptr));
        write_unlocked(path, { packet, now, now, 0, force_weak });
        return true;
    }

    std::vector<PersistentTransaction> due(std::uint64_t now, std::size_t limit = 20) {
        std::lock_guard<std::mutex> lock(mutex_);
        return load_unlocked({}, now, limit, true);
    }

    std::vector<PersistentTransaction> for_target(const std::string& target, std::size_t limit = 50) {
        std::lock_guard<std::mutex> lock(mutex_);
        return load_unlocked(target, static_cast<std::uint64_t>(std::time(nullptr)), limit, false);
    }

    void mark_attempt(const std::string& id) {
        if (!safe_id(id)) return;
        std::lock_guard<std::mutex> lock(mutex_);
        PersistentTransaction item;
        const auto path = path_for(id);
        if (!read_unlocked(path, item)) return;
        ++item.attempts;
        const auto attempts = static_cast<std::uint64_t>(item.attempts);
        item.next_attempt = static_cast<std::uint64_t>(std::time(nullptr)) + std::min<std::uint64_t>(3600, 10 * attempts * attempts);
        write_unlocked(path, item);
    }

    bool complete(const std::string& id) {
        if (!safe_id(id)) return false;
        std::lock_guard<std::mutex> lock(mutex_);
        std::error_code ec;
        return std::filesystem::remove(path_for(id), ec);
    }
};
