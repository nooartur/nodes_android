#include <iostream>
#include "node.h"
#include <cstdlib>
#include <cstring>
#include <atomic>
#include <chrono>
#include <csignal>
#include <thread>
#include <sstream>
#include <string>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <vector>

#include "artifact_store.h"
#include "artifact.h"
#include "mail_service.h"
#include "seed.h"
#include "bluetooth_seed.h"
#include "lan_seed.h"
#include "local_credential.h"
#include "crypto_state.h"
#include "node_backup_service.h"

#include "net_platform.h"

volatile std::sig_atomic_t g_shutdown_requested = 0;

void handle_shutdown_signal(int) {
    g_shutdown_requested = 1;
}

#ifdef _WIN32
void configure_console_utf8() {
    SetConsoleCP(CP_UTF8);
    SetConsoleOutputCP(CP_UTF8);
}
#else
void configure_console_utf8() {}
#endif

#ifdef _WIN32
#include <windows.h>
#include <wininet.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "wininet.lib")
#else
#include <netdb.h>
#endif

#ifdef _WIN32
std::string wide_to_utf8(const std::wstring& text) {
    if (text.empty()) {
        return "";
    }

    int size = WideCharToMultiByte(
        CP_UTF8,
        0,
        text.c_str(),
        static_cast<int>(text.size()),
        nullptr,
        0,
        nullptr,
        nullptr);

    if (size <= 0) {
        return "";
    }

    std::string result(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(
        CP_UTF8,
        0,
        text.c_str(),
        static_cast<int>(text.size()),
        result.data(),
        size,
        nullptr,
        nullptr);

    return result;
}

std::string read_local_credential(const char* prompt) {
    std::cout << prompt << std::flush;
    HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode = 0;
    const bool has_mode = input != INVALID_HANDLE_VALUE && GetConsoleMode(input, &mode);
    if (has_mode) SetConsoleMode(input, mode & ~ENABLE_ECHO_INPUT);
    std::wstring value;
    if (has_mode) {
        wchar_t buffer[4096] = {};
        DWORD read = 0;
        if (ReadConsoleW(input, buffer, static_cast<DWORD>(_countof(buffer) - 1), &read, nullptr)) {
            value.assign(buffer, buffer + read);
            while (!value.empty() && (value.back() == L'\r' || value.back() == L'\n')) value.pop_back();
        }
    }
    else {
        std::getline(std::wcin, value);
    }
    if (has_mode) SetConsoleMode(input, mode);
    std::cout << "\n";
    return wide_to_utf8(value);
}

bool change_local_credential_interactive(LocalCredential& lock) {
    for (;;) {
        auto current = read_local_credential("Current local credential: ");
        auto first = read_local_credential("New local credential (empty disables prompt): ");
        auto second = read_local_credential("Repeat local credential: ");
        if (first != second) {
            std::cout << "Credentials do not match.\n";
            SecureZeroMemory(current.data(), current.size());
            SecureZeroMemory(first.data(), first.size());
            SecureZeroMemory(second.data(), second.size());
            continue;
        }
        auto result = lock.change(current, first);
        SecureZeroMemory(current.data(), current.size());
        SecureZeroMemory(first.data(), first.size());
        SecureZeroMemory(second.data(), second.size());
        std::cout << result.message;
        if (result.retry_seconds) std::cout << "; try again in " << result.retry_seconds << " seconds";
        std::cout << "\n";
        return result.success;
    }
}

bool unlock_local_node(bool set_credential) {
    auto& lock = LocalCredential::instance();
    const auto initial = lock.initialize();
    if (initial == LocalCredentialState::Damaged) {
        std::cerr << "Local credential storage is missing, damaged, or does not match identity.dat.\n";
        return false;
    }

    while (!lock.is_unlocked()) {
        auto retry = lock.retry_seconds();
        if (retry > 0) {
            std::cout << "Try again in " << retry << " seconds.\n";
            std::this_thread::sleep_for(std::chrono::seconds(retry));
        }
        auto value = read_local_credential("Local credential: ");
        auto result = lock.unlock(value);
        SecureZeroMemory(value.data(), value.size());
        if (!result.success) std::cout << result.message << "\n";
    }

    if (set_credential) {
        return change_local_credential_interactive(lock);
    }
    return true;
}

bool restore_backup_interactive(const std::filesystem::path& archive) {
    std::cout << "Restoring node backup: " << archive.string() << "\n";
    auto result = NodeBackupService::restore(archive);
    if (!result.success) {
        std::cerr << "Backup restore failed: " << result.message << "\n";
        return false;
    }

    std::cout << "Backup restored for node " << result.node_id << ".\n";
    LocalCredential::instance().initialize();
    if (!unlock_local_node(false)) {
        std::cerr << "Backup restored, but restored local credential was not unlocked.\n";
        return false;
    }

    std::cout << "Restored node unlocked.\n";
    return true;
}
#else
std::string read_local_credential(const char* prompt) {
    std::cout << prompt << std::flush;
    std::string value;
    std::getline(std::cin, value);
    return value;
}

void secure_erase(std::string& value) {
    std::fill(value.begin(), value.end(), '\0');
}

bool change_local_credential_interactive(LocalCredential& lock) {
    for (;;) {
        auto current = read_local_credential("Current local credential: ");
        auto first = read_local_credential("New local credential (empty disables prompt): ");
        auto second = read_local_credential("Repeat local credential: ");
        if (first != second) {
            std::cout << "Credentials do not match.\n";
            secure_erase(current);
            secure_erase(first);
            secure_erase(second);
            continue;
        }
        auto result = lock.change(current, first);
        secure_erase(current);
        secure_erase(first);
        secure_erase(second);
        std::cout << result.message;
        if (result.retry_seconds) std::cout << "; try again in " << result.retry_seconds << " seconds";
        std::cout << "\n";
        return result.success;
    }
}

bool unlock_local_node(bool set_credential) {
    auto& lock = LocalCredential::instance();
    const auto initial = lock.initialize();
    if (initial == LocalCredentialState::Damaged) {
        std::cerr << "Local credential storage is missing, damaged, or does not match identity.dat.\n";
        return false;
    }

    while (!lock.is_unlocked()) {
        auto retry = lock.retry_seconds();
        if (retry > 0) {
            std::cout << "Try again in " << retry << " seconds.\n";
            std::this_thread::sleep_for(std::chrono::seconds(retry));
        }
        auto value = read_local_credential("Local credential: ");
        auto result = lock.unlock(value);
        secure_erase(value);
        if (!result.success) std::cout << result.message << "\n";
    }

    if (set_credential) {
        return change_local_credential_interactive(lock);
    }
    return true;
}

bool restore_backup_interactive(const std::filesystem::path& archive) {
    std::cerr << "Backup restore is only implemented on Windows in this build: " << archive.string() << "\n";
    return false;
}
#endif

#ifdef _WIN32
struct ConsoleBrowserProxySnapshot {
    bool captured = false;
    bool proxy_enable_exists = false;
    DWORD proxy_enable = 0;
    bool proxy_server_exists = false;
    std::wstring proxy_server;
    bool proxy_override_exists = false;
    std::wstring proxy_override;
};

ConsoleBrowserProxySnapshot g_browser_proxy_snapshot;
bool g_browser_proxy_managed = false;
std::map<std::filesystem::path, std::string> g_firefox_pref_snapshots;

bool read_reg_dword(HKEY key, const wchar_t* name, DWORD& value, bool& exists) {
    DWORD type = 0;
    DWORD size = sizeof(value);
    LONG rc = RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<LPBYTE>(&value), &size);
    exists = rc == ERROR_SUCCESS && type == REG_DWORD;
    return rc == ERROR_SUCCESS || rc == ERROR_FILE_NOT_FOUND;
}

bool read_reg_string(HKEY key, const wchar_t* name, std::wstring& value, bool& exists) {
    DWORD type = 0;
    DWORD size = 0;
    LONG rc = RegQueryValueExW(key, name, nullptr, &type, nullptr, &size);
    if (rc == ERROR_FILE_NOT_FOUND) {
        exists = false;
        value.clear();
        return true;
    }
    if (rc != ERROR_SUCCESS || type != REG_SZ) {
        exists = false;
        value.clear();
        return rc == ERROR_SUCCESS;
    }
    std::wstring buffer(size / sizeof(wchar_t), L'\0');
    rc = RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<LPBYTE>(buffer.data()), &size);
    if (rc != ERROR_SUCCESS) return false;
    if (!buffer.empty() && buffer.back() == L'\0') buffer.pop_back();
    value = std::move(buffer);
    exists = true;
    return true;
}

void notify_browser_proxy_changed() {
    InternetSetOptionW(nullptr, INTERNET_OPTION_SETTINGS_CHANGED, nullptr, 0);
    InternetSetOptionW(nullptr, INTERNET_OPTION_REFRESH, nullptr, 0);
}

bool capture_browser_proxy_settings() {
    if (g_browser_proxy_snapshot.captured) return true;
    HKEY key = nullptr;
    LONG rc = RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings", 0, KEY_QUERY_VALUE | KEY_SET_VALUE, &key);
    if (rc != ERROR_SUCCESS) return false;

    ConsoleBrowserProxySnapshot snapshot;
    bool ok =
        read_reg_dword(key, L"ProxyEnable", snapshot.proxy_enable, snapshot.proxy_enable_exists) &&
        read_reg_string(key, L"ProxyServer", snapshot.proxy_server, snapshot.proxy_server_exists) &&
        read_reg_string(key, L"ProxyOverride", snapshot.proxy_override, snapshot.proxy_override_exists);
    RegCloseKey(key);
    if (!ok) return false;

    snapshot.captured = true;
    g_browser_proxy_snapshot = std::move(snapshot);
    return true;
}

std::vector<std::filesystem::path> firefox_pref_files() {
    wchar_t* appdata_raw = nullptr;
    std::vector<std::filesystem::path> result;
    if (_wdupenv_s(&appdata_raw, nullptr, L"APPDATA") != 0 || !appdata_raw) return result;
    std::filesystem::path profiles = std::filesystem::path(appdata_raw) / L"Mozilla" / L"Firefox" / L"Profiles";
    free(appdata_raw);
    std::error_code ec;
    if (!std::filesystem::exists(profiles, ec)) return result;
    for (const auto& item : std::filesystem::directory_iterator(profiles, ec)) {
        if (ec) break;
        if (!item.is_directory(ec)) continue;
        std::filesystem::path prefs = item.path() / L"prefs.js";
        if (std::filesystem::exists(prefs, ec)) result.push_back(prefs);
    }
    return result;
}

bool is_firefox_proxy_pref_line(const std::string& line) {
    return line.find("user_pref(\"network.proxy.type\"") != std::string::npos ||
        line.find("user_pref(\"network.proxy.socks\"") != std::string::npos ||
        line.find("user_pref(\"network.proxy.socks_port\"") != std::string::npos ||
        line.find("user_pref(\"network.proxy.socks_version\"") != std::string::npos ||
        line.find("user_pref(\"network.proxy.socks_remote_dns\"") != std::string::npos;
}

void apply_firefox_system_proxy_mode() {
    for (const std::filesystem::path& prefs : firefox_pref_files()) {
        std::ifstream input(prefs, std::ios::binary);
        if (!input) continue;
        std::string original((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
        if (!g_firefox_pref_snapshots.count(prefs)) g_firefox_pref_snapshots[prefs] = original;

        std::stringstream in(original);
        std::string filtered;
        std::string line;
        while (std::getline(in, line)) {
            if (is_firefox_proxy_pref_line(line)) continue;
            filtered += line;
            filtered += "\n";
        }
        filtered += "user_pref(\"network.proxy.type\", 5);\n";
        filtered += "user_pref(\"network.proxy.socks_remote_dns\", true);\n";

        std::ofstream output(prefs, std::ios::binary | std::ios::trunc);
        if (output) output.write(filtered.data(), static_cast<std::streamsize>(filtered.size()));
    }
}

bool set_browser_proxy_value(HKEY key, const wchar_t* name, const std::wstring& value, bool exists) {
    if (!exists) {
        RegDeleteValueW(key, name);
        return true;
    }
    return RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()), static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}

bool apply_browser_socks_proxy(int port) {
    if (port <= 0 || port > 65535) return false;
    if (!capture_browser_proxy_settings()) return false;

    HKEY key = nullptr;
    LONG rc = RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings", 0, KEY_SET_VALUE, &key);
    if (rc != ERROR_SUCCESS) return false;

    DWORD enable = 1;
    std::wstring proxy = L"socks=127.0.0.1:" + std::to_wstring(port);
    bool ok =
        RegSetValueExW(key, L"ProxyEnable", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&enable), sizeof(enable)) == ERROR_SUCCESS &&
        RegSetValueExW(key, L"ProxyServer", 0, REG_SZ, reinterpret_cast<const BYTE*>(proxy.c_str()), static_cast<DWORD>((proxy.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
    RegCloseKey(key);
    if (!ok) return false;

    g_browser_proxy_managed = true;
    notify_browser_proxy_changed();
    return true;
}

void restore_firefox_proxy_settings() {
    for (const auto& item : g_firefox_pref_snapshots) {
        std::ofstream output(item.first, std::ios::binary | std::ios::trunc);
        if (output) output.write(item.second.data(), static_cast<std::streamsize>(item.second.size()));
    }
    g_firefox_pref_snapshots.clear();
}

void restore_browser_proxy_settings() {
    restore_firefox_proxy_settings();
    HKEY key = nullptr;
    LONG rc = RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings", 0, KEY_SET_VALUE, &key);
    if (rc != ERROR_SUCCESS) return;

    if (g_browser_proxy_managed && g_browser_proxy_snapshot.captured && g_browser_proxy_snapshot.proxy_enable_exists) {
        RegSetValueExW(key, L"ProxyEnable", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&g_browser_proxy_snapshot.proxy_enable), sizeof(g_browser_proxy_snapshot.proxy_enable));
    }
    else {
        DWORD disabled = 0;
        RegSetValueExW(key, L"ProxyEnable", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&disabled), sizeof(disabled));
    }
    if (g_browser_proxy_managed && g_browser_proxy_snapshot.captured) {
        set_browser_proxy_value(key, L"ProxyServer", g_browser_proxy_snapshot.proxy_server, g_browser_proxy_snapshot.proxy_server_exists);
        set_browser_proxy_value(key, L"ProxyOverride", g_browser_proxy_snapshot.proxy_override, g_browser_proxy_snapshot.proxy_override_exists);
    }
    else {
        RegDeleteValueW(key, L"ProxyServer");
    }
    RegCloseKey(key);

    g_browser_proxy_managed = false;
    notify_browser_proxy_changed();
}
#else
bool apply_browser_socks_proxy(int) { return false; }
void restore_browser_proxy_settings() {}
#endif

std::string trim_line_end(std::string line) {
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) {
        line.pop_back();
    }

    return line;
}

bool read_command_line(std::string& line) {
#ifdef _WIN32
    HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode = 0;

    if (input != INVALID_HANDLE_VALUE && GetConsoleMode(input, &mode)) {
        wchar_t buffer[4096] = {};
        DWORD read = 0;

        if (!ReadConsoleW(input, buffer, static_cast<DWORD>(_countof(buffer) - 1), &read, nullptr)) {
            return false;
        }

        std::wstring wide(buffer, buffer + read);

        while (!wide.empty() && (wide.back() == L'\r' || wide.back() == L'\n')) {
            wide.pop_back();
        }

        line = wide_to_utf8(wide);
        return true;
    }
#endif

    if (!std::getline(std::cin, line)) {
        return false;
    }

    line = trim_line_end(line);
    return true;
}
//int port = 0; // Р±РѕР»СЊС€Рµ РЅРµ СЃРїСЂР°С€РёРІР°РµРј
//Node node(port);

std::string detect_seed_ip() {
    char hostname[256];

    if (gethostname(hostname, sizeof(hostname)) != 0) {
        return "127.0.0.1";
    }

    addrinfo hints;
    std::memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    addrinfo* result = nullptr;

    if (getaddrinfo(hostname, nullptr, &hints, &result) != 0) {
        return "127.0.0.1";
    }

    std::string fallback = "127.0.0.1";

    for (addrinfo* p = result; p != nullptr; p = p->ai_next) {
        sockaddr_in* addr =
            reinterpret_cast<sockaddr_in*>(p->ai_addr);

        char ip[INET_ADDRSTRLEN] = {};

        if (!inet_ntop(AF_INET, &addr->sin_addr, ip, sizeof(ip))) {
            continue;
        }

        std::string candidate = ip;

        if (candidate.rfind("127.", 0) != 0) {
            freeaddrinfo(result);
            return candidate;
        }

        fallback = candidate;
    }

    freeaddrinfo(result);
    return fallback;
}

void add_or_update_seed_node(
    std::vector<SeedBootstrapNode>& nodes,
    const SeedBootstrapNode& self
) {
    for (auto& node : nodes) {
        if (node.node_id == self.node_id) {
            node.ip = self.ip;
            node.port = self.port;
            node.http_port = self.http_port;
            node.seed_url = self.seed_url;
            node.bootstrap_json_url = self.bootstrap_json_url;
            return;
        }
    }

    nodes.push_back(self);
}

void generate_seed_files(Node& node, SeedManager& seed, bool start_http) {
    const std::string seed_ip = detect_seed_ip();

    seed.set_self_node(
        node.node_id,
        seed_ip,
        node.transport.port,
        40227);

    auto bootstrap_nodes =
        seed.load_bootstrap_nodes("bootstrap.dat");

    for (const auto& peer : node.runtime_bootstraps()) {
        add_or_update_seed_node(
            bootstrap_nodes,
            SeedBootstrapNode{ peer.node_id, peer.ip, peer.port });
    }

    const bool distributes_artifacts = node.bootstrap_mode.load();
    if (distributes_artifacts) {
        add_or_update_seed_node(
            bootstrap_nodes,
            SeedBootstrapNode{
                node.node_id,
                seed_ip,
                node.transport.port
            });
        seed.use_self_seed_url();
    }
    else {
        seed.use_bootstrap_seed_url(bootstrap_nodes);
    }

    auto artifacts = distributes_artifacts
        ? seed.load_artifacts("artifacts.dat")
        : std::vector<SeedArtifact>{};

    bool html_ok =
        seed.generate_seed_html(
            "seed.html",
            bootstrap_nodes,
            artifacts);

    bool json_ok =
        seed.generate_bootstrap_json(
            "bootstrap.json",
            bootstrap_nodes,
            artifacts);

    if (html_ok && json_ok && start_http && distributes_artifacts) {
        if (seed.start_http_server(seed_ip, 40227)) {
            std::cout
                << "[SEED] HTTP server: "
                << seed.get_seed_url()
                << "\n";
        }
        else {
            std::cout
                << "[SEED] failed to start HTTP server on port 40227\n";
        }
    }
    else if (!html_ok || !json_ok) {
        std::cout
            << "[SEED] failed to generate seed files\n";
    }
}

int main(int argc, char* argv[]) {

    configure_console_utf8();


#ifdef _WIN32
    WSADATA wsaData;
    if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) {
        std::cout << "WSAStartup failed\n";
        return 1;
    }
#endif

    std::signal(SIGINT, handle_shutdown_signal);
    std::signal(SIGTERM, handle_shutdown_signal);
#ifndef _WIN32
    std::signal(SIGPIPE, SIG_IGN);
#endif

    extern RouteManager routes;

    bool is_bootstrap = false;
    bool generate_seed_on_start = false;
    bool start_bluetooth_seed_on_start = false;
    bool start_lan_seed_on_start = false;
    bool set_local_credential = false;
    std::filesystem::path restore_backup_path;
    bool restored_backup_unlocked = false;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--bootstrap") {
            is_bootstrap = true;
        }
        if (arg == "--seed" || arg == "--seed-http") {
            generate_seed_on_start = true;
        }
        if (arg == "--bluetooth-seed") {
            start_bluetooth_seed_on_start = true;
            generate_seed_on_start = true;
        }
        if (arg == "--lan-seed") {
            start_lan_seed_on_start = true;
            generate_seed_on_start = true;
        }
        if (arg == "--set-local-credential") {
            set_local_credential = true;
        }
        if ((arg == "--restore-backup" || arg == "--find-myself") && i + 1 < argc) {
            restore_backup_path = argv[++i];
        }
    }

#ifdef _WIN32
    if (!restore_backup_path.empty() && !restore_backup_interactive(restore_backup_path)) {
        WSACleanup();
        return 2;
    }
    restored_backup_unlocked = !restore_backup_path.empty();
#endif

    if (!restored_backup_unlocked && !unlock_local_node(set_local_credential)) {
#ifdef _WIN32
        WSACleanup();
#endif
        return 2;
    }

    Node node(is_bootstrap);
    SeedManager seed;
    seed.set_distribution_guard([&node]() {
        return node.bootstrap_mode.load();
        });

    std::cout << "Node ID: " << node.node_id << "\n";
    std::cout << "Port: " << node.transport.port << "\n";

    node.start();

    generate_seed_files(node, seed, generate_seed_on_start);

    if (start_bluetooth_seed_on_start) {
        if (seed.get_seed_url().empty()) {
            generate_seed_files(node, seed, true);
        }
        start_bluetooth_seed_advertising(seed.get_seed_url());
    }

    if (start_lan_seed_on_start) {
        if (seed.get_seed_url().empty()) {
            generate_seed_files(node, seed, true);
        }
        start_lan_seed_advertising(seed.get_seed_url());
    }

    std::thread command_thread([&]() {
        std::string line;

        while (!g_shutdown_requested && read_command_line(line)) {
            if (g_shutdown_requested) {
                break;
            }

            if (line.empty()) {
                continue;
            }

            std::stringstream input(line);
            std::string cmd;
            input >> cmd;

            if (cmd == "exit" || cmd == "quit") {
                g_shutdown_requested = 1;
                break;
            }

            if (cmd == "send") {
                std::string to;
                input >> to;

                std::string msg;
                std::getline(input, msg);

                while (!msg.empty() && (msg.front() == ' ' || msg.front() == '\t')) {
                    msg.erase(msg.begin());
                }

                if (!to.empty() && !msg.empty()) {
                    node.send(to, msg);
                }
            }

            if (cmd == "lookup") {
                std::string target;
                std::string purpose = "mail";
                input >> target >> purpose;
                const auto query = node.start_lookup(target, purpose);
                std::cout << (query.empty() ? "usage: lookup <node_id> [purpose]" : "lookup started: " + query) << "\n";
            }

            if (cmd == "resolve") {
                std::string target;
                input >> target;
                const auto result = node.start_resolve(target);
                std::cout << (result.empty() ? "usage: resolve <node_id>" : result) << "\n";
            }

            if (cmd == "punch") {
                std::string target;
                input >> target;
                const auto result = node.start_punch(target);
                std::cout << (result.empty() ? "usage: punch <node_id>" : result) << "\n";
            }

            if (cmd == "mail") {
                std::string to;
                input >> to;

                if (to == "status" ||
                    to == "inbox" ||
                    to == "outbox" ||
                    to == "sent" ||
                    to == "receipts" ||
                    to == "relay")
                {
                    if (to == "status") {
                        const std::vector<std::string> folders = {
                            "inbox",
                            "outbox",
                            "sent",
                            "receipts",
                            "relay"
                        };

                        for (const std::string& folder : folders) {
                            std::size_t count =
                                folder == "receipts"
                                ? load_receipts().size()
                                : load_mail_folder(folder).size();

                            std::cout
                                << folder
                                << ": "
                                << count
                                << "\n";
                        }
                    }
                    else if (to == "receipts") {
                        for (const MailReceipt& receipt : load_receipts()) {
                            std::cout
                                << receipt.id
                                << " mail=" << receipt.mail_id
                                << " from=" << receipt.from
                                << " status=" << receipt.status
                                << "\n";
                        }
                    }
                    else {
                        for (const MailMessage& mail : load_mail_folder(to)) {
                            std::cout
                                << mail.id
                                << " from=" << mail.from
                                << " to=" << mail.to
                                << " subject=" << mail.subject
                                << " attempts=" << mail.attempts
                                << "\n";
                        }
                    }

                    continue;
                }

                if (to == "read") {
                    std::string id;
                    input >> id;

                    if (auto mail = read_mail(id)) {
                        std::cout
                            << "id: " << mail->id << "\n"
                            << "from: " << mail->from << "\n"
                            << "to: " << mail->to << "\n"
                            << "subject: " << mail->subject << "\n"
                            << "attempts: " << mail->attempts << "\n"
                            << "body:\n" << mail->body << "\n";
                    }
                    else if (auto receipt = read_receipt(id)) {
                        std::cout
                            << "id: " << receipt->id << "\n"
                            << "mail: " << receipt->mail_id << "\n"
                            << "from: " << receipt->from << "\n"
                            << "to: " << receipt->to << "\n"
                            << "status: " << receipt->status << "\n";
                    }
                    else {
                        std::cout << "[MAIL NOT FOUND]\n";
                    }

                    continue;
                }

                if (to == "retry") {
                    std::string id;
                    input >> id;

                    if (id.empty()) {
                        int started = node.retry_all_mail();
                        std::cout << "[MAIL RETRY ALL] " << started << "\n";
                    }
                    else {
                        std::cout
                            << (node.retry_mail(id) ? "[MAIL RETRY]\n" : "[MAIL RETRY SKIPPED]\n");
                    }

                    continue;
                }

                if (to == "delete") {
                    std::string id;
                    input >> id;
                    std::cout
                        << (delete_mail_object(id) ? "[MAIL DELETED]\n" : "[MAIL DELETE FAILED]\n");
                    continue;
                }

                std::vector<MailObject> objects;
                std::vector<std::string> body_parts;
                std::string token;

                while (input >> token) {
                    if (token == "-a") {
                        std::string filepath;
                        input >> filepath;

                        if (!filepath.empty()) {
                            MailObject item;
                            item.kind = "file";
                            item.value = filepath;
                            item.name = std::filesystem::path(filepath).filename().string();
                            item.hash = item.name;

                            std::error_code ec;
                            uintmax_t size =
                                std::filesystem::file_size(filepath, ec);

                            if (!ec) {
                                item.size = static_cast<uint64_t>(size);
                                item.hash += "_" + std::to_string(item.size);
                            }

                            objects.push_back(item);
                        }
                    }
                    else if (token == "-l") {
                        std::string link;
                        input >> link;

                        if (!link.empty()) {
                            MailObject item;
                            item.kind = "link";
                            item.name = link;
                            item.value = link;
                            objects.push_back(item);
                        }
                    }
                    else {
                        body_parts.push_back(token);
                    }
                }

                std::stringstream body;

                for (size_t i = 0; i < body_parts.size(); ++i) {
                    if (i != 0) {
                        body << " ";
                    }

                    body << body_parts[i];
                }

                if (!to.empty()) {
                    bool delivered =
                        node.send_mail(
                            to,
                            body.str(),
                            objects);

                    std::cout
                        << (delivered ? "[MAIL SENT]\n" : "[MAIL QUEUED]\n");
                }
            }

            if (cmd == "peers") {
                std::cout << "=== PEERS ===\n";
                for (auto& p : node.peers) {
                    std::cout << p.node_id << " " << p.ip << ":" << p.port << "\n";
                }
            }

            if (cmd == "bootstrap") {
                int t = 0;
                input >> t;
                if (t > 0) {
                    node.enable_bootstrap(t);
                    generate_seed_files(node, seed, true);
                }
            }

            if (cmd == "status") {
                std::cout << "bootstrap_mode: "
                    << (node.bootstrap_mode ? "ON" : "OFF") << "\n";
                std::cout << "income: " << node.income << "\n";
            }

            if (cmd == "local-security" || cmd == "local-credential") {
                std::string action;
                input >> action;
                if (action.empty() || action == "status") {
                    const auto state = LocalCredential::instance().state();
                    std::cout << "local_security: "
                        << (state == LocalCredentialState::Disabled ? "empty credential" :
                            state == LocalCredentialState::Unlocked ? "unlocked" : "locked")
                        << "\n";
                }
                else if (action == "set" || action == "change") {
                    change_local_credential_interactive(LocalCredential::instance());
                }
                else {
                    std::cout << "usage: local-security [status|change]\n";
                }
                continue;
            }

            if (cmd == "secret") {
                std::string peer;
                std::string word;
                std::uint64_t block_seconds = 0;
                input >> peer >> word >> block_seconds;
                if (!crypto_valid_node_id(peer) || word.empty()) {
                    std::cout << "usage: secret <node_id> <secret_word> <blocking_time>\n";
                }
                else if (CryptoState::instance().set_secret_word(peer, word, block_seconds)) {
                    std::cout << CryptoState::instance().status_line(peer) << "\n";
                    if (node.send_crypto_offer(peer)) {
                        std::cout << "crypto offer sent\n";
                    }
                    else {
                        std::cout << "crypto offer pending: no runtime route\n";
                    }
                    if (block_seconds > 0) {
                        std::cout << (node.send_crypto_block(peer, block_seconds)
                            ? "crypto block request sent\n"
                            : "crypto block pending: no runtime route\n");
                    }
                }
                else {
                    std::cout << "[CRYPTO] cannot save secret state\n";
                }
                continue;
            }

            if (cmd == "secret-block") {
                std::string peer;
                std::uint64_t block_seconds = 0;
                input >> peer >> block_seconds;
                if (!crypto_valid_node_id(peer) || block_seconds == 0) {
                    std::cout << "usage: secret-block <node_id> <blocking_time>\n";
                }
                else if (node.send_crypto_block(peer, block_seconds)) {
                    std::cout << "crypto block request sent\n";
                }
                else {
                    std::cout << "crypto block pending: no runtime route\n";
                }
                continue;
            }

            if (cmd == "topsecure-for-all" || cmd == "topsecret-for-all") {
                std::string mode;
                input >> mode;
                if (mode != "on" && mode != "off") {
                    std::cout << "usage: " << cmd << " on|off\n";
                }
                else {
                    CryptoState::instance().set_global_topsecure(mode == "on");
                    std::cout << "global_topsecure=" << mode << "\n";
                }
                continue;
            }

            if (cmd == "topsecure" || cmd == "topsecret") {
                std::string peer;
                std::string mode;
                input >> peer >> mode;
                if (!crypto_valid_node_id(peer)) {
                    std::cout << "usage: " << cmd << " <node_id> on|off|default\n";
                }
                else if (mode.empty() || mode == "status") {
                    std::cout << CryptoState::instance().status_line(peer) << "\n";
                }
                else if (mode == "on" || mode == "off" || mode == "default") {
                    std::optional<bool> value;
                    if (mode == "on") value = true;
                    else if (mode == "off") value = false;
                    CryptoState::instance().set_topsecure_override(peer, value);
                    std::cout << CryptoState::instance().status_line(peer) << "\n";
                }
                else {
                    std::cout << "usage: " << cmd << " <node_id> on|off|default\n";
                }
                continue;
            }

            if (cmd == "relay") {
                std::string action;
                std::string peer;
                input >> action >> peer;

                bool ok = false;
                if (action == "start") { node.relay.start(); ok = true; }
                else if (action == "stop") { restore_browser_proxy_settings(); node.relay.stop(); ok = true; }
                else if (action == "request") ok = node.relay.request_tunnel(peer);
                else if (action == "tcp") {
                    std::string host;
                    int port = 0;
                    input >> host >> port;
                    ok = node.relay.open_tcp(peer, host, port);
                }
                else if (action == "data") {
                    std::string payload;
                    std::getline(input, payload);
                    ok = node.relay.send_data(peer, payload);
                }
                else if (action == "socks") {
                    if (peer == "stop") {
                        node.relay.stop_socks5();
                        restore_browser_proxy_settings();
                        ok = true;
                    } else {
                        int port = 1080;
                        input >> port;
                        ok = node.relay.start_socks5(peer, port);
                        if (ok) std::cout << "[RELAY] SOCKS listening on 127.0.0.1:" << port << "\n";
                    }
                }
                else if (action == "approve") ok = node.relay.approve_tunnel(peer);
                else if (action == "allow") ok = node.relay.allow_permission(peer);
                else if (action == "reject") ok = node.relay.reject_tunnel(peer);
                else if (action == "revoke") ok = node.relay.revoke_permission(peer);
                else if (action == "cancel") ok = node.relay.cancel_tunnel(peer);
                else if (action == "close") {
                    // relay close use <node_id> / relay close allow <node_id>
                    RelayDirection direction = RelayDirection::UsePeerAsRelay;
                    if (peer == "allow") {
                        direction = RelayDirection::AllowPeerToUseThisNode;
                        input >> peer;
                    }
                    else if (peer == "use") {
                        input >> peer;
                    }
                    ok = node.relay.close_tunnel(peer, direction);
                }
                else if (action == "list") {
                    for (const RelayTunnelInfo& tunnel : node.relay.tunnels()) {
                        std::cout << "[RELAY] " << tunnel.peer_node_id
                            << " direction=" << relay_direction_name(tunnel.direction)
                            << " " << relay_tunnel_state_name(tunnel.state)
                            << " id=" << tunnel.relay_id;
                        if (!tunnel.reason.empty()) std::cout << " reason=" << tunnel.reason;
                        std::cout << "\n";
                    }
                    continue;
                }

                std::cout << (ok ? "[RELAY] updated\n" : "[RELAY] unavailable or invalid state\n");
            }

            if (cmd == "browser") {
                std::string area;
                std::string action;
                input >> area >> action;
                bool ok = false;
                if (area == "proxy" && (action == "on" || action == "socks")) {
                    int port = 1080;
                    input >> port;
                    ok = apply_browser_socks_proxy(port);
                    if (ok) std::cout << "[BROWSER] proxy socks=127.0.0.1:" << port << "\n";
                }
                else if (area == "proxy" && (action == "off" || action == "restore")) {
                    restore_browser_proxy_settings();
                    ok = true;
                    std::cout << "[BROWSER] proxy restored\n";
                }
                if (!ok) std::cout << "[BROWSER] proxy unavailable or invalid command\n";
            }

            if (cmd == "seed") {
                std::string mode;
                input >> mode;
                bool start_http = (mode.empty() ||
                    mode == "http" ||
                    mode == "on" ||
                    mode == "start" ||
                    mode == "--http");
                generate_seed_files(node, seed, start_http);
            }

            if (cmd == "bluetooth-seed") {
                std::string mode;
                input >> mode;

                if (mode == "on" || mode == "start") {
                    if (seed.get_seed_url().empty()) {
                        generate_seed_files(node, seed, true);
                    }
                    start_bluetooth_seed_advertising(seed.get_seed_url());
                }
                else if (mode == "off" || mode == "stop") {
                    stop_bluetooth_seed_advertising();
                }
                else {
                    BluetoothSeedStatus bt = get_bluetooth_seed_status();
                    std::cout << "bluetooth_seed: " << bt.state
                        << " sent=" << bt.cards_sent
                        << " received=" << bt.cards_received
                        << " nearby=" << bt.nearby_devices
                        << " last=" << bt.last_received_card
                        << " seed_url=" << bt.seed_url << "\n";
                }
            }

            if (cmd == "lan-seed") {
                std::string mode;
                input >> mode;

                if (mode == "on" || mode == "start") {
                    if (seed.get_seed_url().empty()) {
                        generate_seed_files(node, seed, true);
                    }
                    start_lan_seed_advertising(seed.get_seed_url());
                }
                else if (mode == "off" || mode == "stop") {
                    stop_lan_seed_advertising();
                }
                else {
                    LanSeedStatus lan = get_lan_seed_status();
                    std::cout << "lan_seed: " << lan.state
                        << " sent=" << lan.broadcasts_sent
                        << " received=" << lan.cards_received
                        << " nearby=" << lan.nearby_devices
                        << " seed_url=" << lan.seed_url << "\n";
                }
            }

            if (cmd == "artifact") {
                Artifact a;

                input >> a.hash;
                input >> a.name;
                input >> a.size;
                input >> a.platform;
                input >> a.architecture;

                a.timestamp = (uint64_t)std::time(nullptr);

                save_artifact(a);

                node.send_artifact_announce(a);

                std::cout << "[ARTIFACT ADDED]\n";
            }
        }
    });

    while (!g_shutdown_requested) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    node.node_running = false;
    node.bootstrap_mode = false;
    restore_browser_proxy_settings();
    node.transport.stop();
    node.discovery.stop();
    stop_bluetooth_seed_advertising();
    stop_lan_seed_advertising();
    seed.disable_seed_mode();
    node.shutdown();

    if (command_thread.joinable()) {
        command_thread.detach();
    }

#ifdef _WIN32
    WSACleanup();
#endif

    return 0;
}

