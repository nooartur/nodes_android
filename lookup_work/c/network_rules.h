#pragma once

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

struct NetworkRules {
    std::uint64_t soft_probe_limit = 10;
    std::uint64_t bootstrap_successes = 8;
    std::uint64_t bootstrap_stable_hours = 48;
    std::uint64_t peer_failures = 8;
    std::uint64_t peer_failure_hours = 48;
    std::uint64_t lookup_cycles_before_demotion = 3;
    std::uint64_t probe_timeout_seconds = 6;
    std::uint64_t lookup_forward_limit = 5;
    std::uint64_t punch_attempt_seconds = 30;
    std::uint64_t punch_keepalive_seconds = 15;
    bool force_relay = false;

    static NetworkRules load(const std::string& path = "network_rules.dat") {
        NetworkRules rules;
        std::ifstream input(path);
        if (!input.good()) {
            rules.save(path);
            return rules;
        }
        std::string line;
        while (std::getline(input, line)) {
            const auto split = line.find('=');
            if (split == std::string::npos) continue;
            const auto key = line.substr(0, split);
            std::uint64_t value = 0;
            std::stringstream parser(line.substr(split + 1));
            if (!(parser >> value)) continue;
            if (key == "soft_probe_limit") rules.soft_probe_limit = value;
            else if (key == "bootstrap_successes") rules.bootstrap_successes = value;
            else if (key == "bootstrap_stable_hours") rules.bootstrap_stable_hours = value;
            else if (key == "peer_failures") rules.peer_failures = value;
            else if (key == "peer_failure_hours") rules.peer_failure_hours = value;
            else if (key == "lookup_cycles_before_demotion") rules.lookup_cycles_before_demotion = value;
            else if (key == "probe_timeout_seconds") rules.probe_timeout_seconds = value;
            else if (key == "lookup_forward_limit") rules.lookup_forward_limit = value;
            else if (key == "punch_attempt_seconds") rules.punch_attempt_seconds = value;
            else if (key == "punch_keepalive_seconds") rules.punch_keepalive_seconds = value;
            else if (key == "force_relay") rules.force_relay = value != 0;
        }
        rules.bootstrap_successes = std::max<std::uint64_t>(8, rules.bootstrap_successes);
        rules.bootstrap_stable_hours = std::max<std::uint64_t>(48, rules.bootstrap_stable_hours);
        rules.peer_failures = std::max<std::uint64_t>(8, rules.peer_failures);
        rules.peer_failure_hours = std::max<std::uint64_t>(48, rules.peer_failure_hours);
        rules.lookup_cycles_before_demotion = std::max<std::uint64_t>(3, rules.lookup_cycles_before_demotion);
        rules.probe_timeout_seconds = std::max<std::uint64_t>(1, rules.probe_timeout_seconds);
        rules.lookup_forward_limit = std::min<std::uint64_t>(8, rules.lookup_forward_limit);
        rules.punch_attempt_seconds = std::clamp<std::uint64_t>(rules.punch_attempt_seconds, 5, 120);
        rules.punch_keepalive_seconds = std::clamp<std::uint64_t>(rules.punch_keepalive_seconds, 5, 60);
        return rules;
    }

    void save(const std::string& path = "network_rules.dat") const {
        std::ofstream output(path + ".tmp", std::ios::trunc);
        output << "soft_probe_limit=" << soft_probe_limit << '\n'
            << "bootstrap_successes=" << std::max<std::uint64_t>(8, bootstrap_successes) << '\n'
            << "bootstrap_stable_hours=" << std::max<std::uint64_t>(48, bootstrap_stable_hours) << '\n'
            << "peer_failures=" << std::max<std::uint64_t>(8, peer_failures) << '\n'
            << "peer_failure_hours=" << std::max<std::uint64_t>(48, peer_failure_hours) << '\n'
            << "lookup_cycles_before_demotion=" << std::max<std::uint64_t>(3, lookup_cycles_before_demotion) << '\n'
            << "probe_timeout_seconds=" << std::max<std::uint64_t>(1, probe_timeout_seconds) << '\n';
        output << "lookup_forward_limit=" << std::min<std::uint64_t>(8, lookup_forward_limit) << '\n'
            << "punch_attempt_seconds=" << std::clamp<std::uint64_t>(punch_attempt_seconds, 5, 120) << '\n'
            << "punch_keepalive_seconds=" << std::clamp<std::uint64_t>(punch_keepalive_seconds, 5, 60) << '\n'
            << "force_relay=" << (force_relay ? 1 : 0) << '\n';
        output.close();
        const std::string temporary = path + ".tmp";
        if (!output) {
            const int cleanup_result = std::remove(temporary.c_str());
            (void)cleanup_result;
            return;
        }
        errno = 0;
        const int remove_result = std::remove(path.c_str());
        if (remove_result != 0 && errno != ENOENT) {
            const int cleanup_result = std::remove(temporary.c_str());
            (void)cleanup_result;
            return;
        }
        const int rename_result = std::rename(temporary.c_str(), path.c_str());
        if (rename_result != 0) {
            const int cleanup_result = std::remove(temporary.c_str());
            (void)cleanup_result;
        }
    }
};
