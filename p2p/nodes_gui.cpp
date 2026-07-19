#define NOMINMAX
#define WIN32_LEAN_AND_MEAN

#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <wininet.h>
#include <objidl.h>
#include <propidl.h>
#include <gdiplus.h>
#include "resource.h"
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "wininet.lib")
#pragma comment(lib, "gdiplus.lib")

#include <algorithm>
#include <unordered_map>
#include <map>
#include <array>
#include <chrono>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <cwctype>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "NodeController.h"
#include "identity.h"
#include "picture_identity.h"

namespace
{
    constexpr int IDC_NODE_ID = 1001;
    constexpr int IDC_PORT = 1002;
    constexpr int IDC_BOOTSTRAP = 1003;
    constexpr int IDC_SEED_URL = 1004;
    constexpr int IDC_START = 1005;
    constexpr int IDC_STOP = 1006;
    constexpr int IDC_LOG = 1007;
    constexpr int IDC_STATUS = 1008;
    constexpr int IDC_COMMAND = 1009;
    constexpr int IDC_RUN_COMMAND = 1010;
    constexpr int IDC_COPY_NODE_ID = 1011;
    constexpr int IDC_COPY_SEED_URL = 1012;
    constexpr int IDC_SERVICE = 1013;
    constexpr int IDC_CHAT = 1014;
    constexpr int IDC_MAIL = 1015;
    constexpr int IDC_PROGRAMS = 1016;
    constexpr int IDC_FILES = 1017;
    constexpr int IDC_CHAT_BACK = 1100;
    constexpr int IDC_CHAT_MESSAGES = 1101;
    constexpr int IDC_CHAT_INPUT = 1102;
    constexpr int IDC_CHAT_SEND = 1103;
    constexpr int IDC_ROUTE_BOOTSTRAP = 1104;
    constexpr int IDC_ROUTE_HARD = 1105;
    constexpr int IDC_ROUTE_SOFT = 1106;
    constexpr int IDC_ROUTE_RUNTIME = 1107;
    constexpr int IDC_SERVICE_BACK = 1700;
    constexpr int IDC_BT_TOGGLE = 1701;
    constexpr int IDC_BT_STATUS = 1702;
    constexpr int IDC_BT_SEED_URL = 1703;
    constexpr int IDC_BT_SENT = 1704;
    constexpr int IDC_BT_NEARBY = 1705;
    constexpr int IDC_BT_ADAPTER = 1706;
    constexpr int IDC_BT_BLE = 1707;
    constexpr int IDC_BT_PERIPHERAL = 1708;
    constexpr int IDC_BT_PUBLISHER = 1709;
    constexpr int IDC_BT_ERROR = 1710;
    constexpr int IDC_BT_RECEIVED = 1711;
    constexpr int IDC_BT_LAST = 1712;
    constexpr int IDC_LAN_TOGGLE = 1720;
    constexpr int IDC_LAN_STATUS = 1721;
    constexpr int IDC_LAN_SEED_URL = 1722;
    constexpr int IDC_LAN_SENT = 1723;
    constexpr int IDC_LAN_RECEIVED = 1724;
    constexpr int IDC_LAN_NEARBY = 1725;
    constexpr int IDC_LAN_LAST = 1726;
    constexpr int IDC_PROGRAMS_BACK = 1730;
    constexpr int IDC_PROGRAM_BLE = 1731;
    constexpr int IDC_PROGRAM_LAN = 1732;
    constexpr int IDC_PROGRAM_BLE_BACK = 1733;
    constexpr int IDC_PROGRAM_LAN_BACK = 1734;
    constexpr int IDC_PROGRAM_RELAY = 1735;
    constexpr int IDC_PROGRAM_RELAY_BACK = 1736;
    constexpr int IDC_RELAY_PEER = 1740;
    constexpr int IDC_RELAY_REQUEST = 1741;
    constexpr int IDC_RELAY_APPROVE = 1742;
    constexpr int IDC_RELAY_REJECT = 1743;
    constexpr int IDC_RELAY_CANCEL = 1744;
    constexpr int IDC_RELAY_CLOSE = 1745;
    constexpr int IDC_RELAY_TUNNELS = 1746;
    constexpr int IDC_RELAY_TOGGLE = 1747;
    constexpr int IDC_RELAY_CONTACT_BASE = 3500;
    constexpr int IDC_RELAY_CONTACT_LIMIT = 3820;
    constexpr int IDC_RELAY_REQUESTS = 1748;
    constexpr int IDC_RELAY_REVOKE = 1749;
    constexpr int IDC_RELAY_SOCKS_USE = 1750;
    constexpr int IDC_RELAY_SOCKS_STOP = 1751;
    constexpr int IDC_RELAY_AUTO_EXIT = 1752;
    constexpr int IDC_RELAY_DETAILS = 1753;
    constexpr int IDC_RELAY_CAPABILITIES = 1754;
    constexpr int IDC_RELAY_ALLOW_PEER = 1755;
    constexpr int IDC_RELAY_BROWSER_OPEN = 1756;
    constexpr int IDC_RELAY_BROWSER_PROXY = 1757;
    constexpr int IDC_MAIL_BACK = 1800;
    constexpr int IDC_MAIL_FOLDER_INBOX = 1801;
    constexpr int IDC_MAIL_FOLDER_OUTBOX = 1802;
    constexpr int IDC_MAIL_FOLDER_SENT = 1803;
    constexpr int IDC_MAIL_FOLDER_RECEIPTS = 1804;
    constexpr int IDC_MAIL_FOLDER_RELAY = 1805;
    constexpr int IDC_MAIL_LIST = 1806;
    constexpr int IDC_MAIL_VIEW = 1807;
    constexpr int IDC_MAIL_TO = 1808;
    constexpr int IDC_MAIL_BODY = 1809;
    constexpr int IDC_MAIL_NEW = 1810;
    constexpr int IDC_MAIL_SEND = 1811;
    constexpr int IDC_MAIL_RETRY_ALL = 1812;
    constexpr int IDC_MAIL_RETRY_SELECTED = 1813;
    constexpr int IDC_MAIL_REFRESH = 1814;
    constexpr int IDC_MAIL_DELETE = 1815;
    constexpr int IDC_MAIL_ATTACH = 1816;
    constexpr int IDC_MAIL_LINK = 1817;
    constexpr int IDC_MAIL_ATTACH_BROWSE = 1818;
    constexpr int IDC_FILES_BACK = 1900;
    constexpr int IDC_FILES_LIST = 1901;
    constexpr int IDC_PICTURE_PREVIEW = 1950;
    constexpr int IDC_SERVICE_PICTURE = 1951;
    constexpr int IDC_PICTURE_BACK = 1952;
    constexpr int IDC_PICTURE_RECREATE = 1953;
    constexpr int IDC_PICTURE_SIMULATE = 1954;
    constexpr int IDC_PICTURE_NODE_ID = 1955;
    constexpr int IDC_PICTURE_LOG_BYTES = 1956;
    constexpr int IDC_PICTURE_IMAGE = 1957;
    constexpr int IDC_PICTURE_STATUS = 1958;
    constexpr int IDC_CONTACT_BASE = 1200;
    constexpr int IDC_CONTACT_LIMIT = 1520;
    constexpr int IDC_MAIL_CONTACT_BASE = 3000;
    constexpr int IDC_MAIL_CONTACT_LIMIT = 3320;
    constexpr int IDC_MAIL_OBJECT_BASE = 3400;
    constexpr int IDC_MAIL_OBJECT_LIMIT = 3440;
    constexpr int IDC_LANE_SCROLL_BASE = 1600;
    constexpr UINT_PTR STATUS_TIMER = 1;

    NodeController g_controller;

    HWND g_main_hwnd = nullptr;
    HWND g_node_id = nullptr;
    HWND g_port = nullptr;
    HWND g_bootstrap = nullptr;
    HWND g_seed_url = nullptr;
    HWND g_status = nullptr;
    HWND g_start = nullptr;
    HWND g_stop = nullptr;
    HWND g_log = nullptr;
    HWND g_command = nullptr;
    HWND g_run_command = nullptr;
    HWND g_picture_preview = nullptr;
    HWND g_picture_image = nullptr;
    HWND g_picture_node_id = nullptr;
    HWND g_picture_log_bytes = nullptr;
    HWND g_picture_status = nullptr;
    HBITMAP g_picture_preview_bitmap = nullptr;
    HBITMAP g_picture_large_bitmap = nullptr;

    HWND g_chat_bootstrap = nullptr;
    HWND g_chat_hard = nullptr;
    HWND g_chat_soft = nullptr;
    HWND g_chat_runtime = nullptr;
    HWND g_chat_messages = nullptr;
    HWND g_chat_input = nullptr;
    HWND g_bt_toggle = nullptr;
    HWND g_bt_status = nullptr;
    HWND g_bt_seed_url = nullptr;
    HWND g_bt_sent = nullptr;
    HWND g_bt_received = nullptr;
    HWND g_bt_nearby = nullptr;
    HWND g_bt_last = nullptr;
    HWND g_bt_adapter = nullptr;
    HWND g_bt_ble = nullptr;
    HWND g_bt_peripheral = nullptr;
    HWND g_bt_publisher = nullptr;
    HWND g_bt_error = nullptr;
    HWND g_lan_toggle = nullptr;
    HWND g_lan_status = nullptr;
    HWND g_lan_seed_url = nullptr;
    HWND g_lan_sent = nullptr;
    HWND g_lan_received = nullptr;
    HWND g_lan_nearby = nullptr;
    HWND g_lan_last = nullptr;
    HWND g_relay_peer = nullptr;
    HWND g_relay_tunnels = nullptr;
    HWND g_relay_toggle = nullptr;
    HWND g_relay_requests = nullptr;
    HWND g_relay_capabilities = nullptr;
    HWND g_relay_browser_proxy = nullptr;
    std::vector<ForwardingCapability> g_forwarding_capabilities;
    HWND g_mail_list = nullptr;
    HWND g_mail_view = nullptr;
    HWND g_mail_to = nullptr;
    HWND g_mail_body = nullptr;
    HWND g_mail_attach = nullptr;
    HWND g_mail_link = nullptr;
    HWND g_files_list = nullptr;
    std::vector<HBITMAP> g_program_bitmaps;
    BluetoothSeedDiagnostics g_bt_diagnostics;
    std::chrono::steady_clock::time_point g_bt_diagnostics_at{};

    bool g_chat_visible = false;
    bool g_service_visible = false;
    bool g_mail_visible = false;
    bool g_files_visible = false;
    bool g_programs_visible = false;
    bool g_picture_visible = false;
    enum class ProgramExecution
    {
        None,
        BluetoothBeacon,
        LanBeacon,
        Relay
    };
    ProgramExecution g_program_execution = ProgramExecution::None;
    void refresh_relay_program();
    void render_relay_contacts();
    std::vector<HWND> g_main_controls;
    std::vector<HWND> g_chat_controls;
    std::vector<HWND> g_service_controls;
    std::vector<HWND> g_mail_controls;
    std::vector<HWND> g_files_controls;
    std::vector<HWND> g_programs_controls;
    std::vector<HWND> g_ble_program_controls;
    std::vector<HWND> g_lan_program_controls;
    std::vector<HWND> g_relay_program_controls;
    std::vector<HWND> g_picture_controls;
    std::string g_mail_folder = "inbox";
    std::vector<MailListItem> g_mail_items;
    std::vector<std::filesystem::path> g_files_items;
    enum class ContactLane
    {
        Bootstrap = 0,
        Hard = 1,
        Soft = 2,
        Runtime = 3
    };

    struct ContactButton
    {
        HWND hwnd = nullptr;
        std::string node_id;
        ContactLane lane = ContactLane::Hard;
        bool online = false;
        bool active_gateway = false;
        uint64_t last_success = 0;
    };

    std::vector<ContactButton> g_contact_buttons;
    std::vector<ContactButton> g_mail_contact_buttons;
    std::vector<ContactButton> g_relay_contact_buttons;
    std::vector<HWND> g_mail_object_links;
    std::array<HWND, 4> g_lane_scrollbars{};
    std::array<int, 4> g_lane_offsets{};
    HWND g_tooltip = nullptr;
    std::vector<std::wstring> g_tooltip_texts;

    int selected_mail_index();
    void render_mail_contacts();

    std::wstring to_wide_with_codepage(const std::string& text, UINT codepage, DWORD flags)
    {
        if (text.empty()) {
            return L"";
        }

        int size = MultiByteToWideChar(codepage, flags, text.c_str(), -1, nullptr, 0);

        if (size <= 0) {
            return L"";
        }

        std::wstring result(static_cast<std::size_t>(size - 1), L'\0');
        MultiByteToWideChar(codepage, flags, text.c_str(), -1, result.data(), size);
        return result;
    }

    std::wstring to_wide(const std::string& text)
    {
        std::wstring utf8 = to_wide_with_codepage(text, CP_UTF8, MB_ERR_INVALID_CHARS);

        if (!utf8.empty() || text.empty()) {
            return utf8;
        }

        return to_wide_with_codepage(text, CP_ACP, 0);
    }

    std::string to_utf8(const std::wstring& text)
    {
        if (text.empty()) {
            return "";
        }

        int size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, nullptr, 0, nullptr, nullptr);

        if (size <= 0) {
            return "";
        }

        std::string result(static_cast<std::size_t>(size - 1), '\0');
        WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, result.data(), size, nullptr, nullptr);
        return result;
    }

    std::string trim(const std::string& text)
    {
        const char* whitespace = " \t\r\n";
        std::size_t first = text.find_first_not_of(whitespace);

        if (first == std::string::npos) {
            return "";
        }

        std::size_t last = text.find_last_not_of(whitespace);
        return text.substr(first, last - first + 1);
    }

    void set_text(HWND hwnd, const std::wstring& text)
    {
        SetWindowTextW(hwnd, text.c_str());
    }

    std::wstring get_window_text(HWND hwnd)
    {
        int length = GetWindowTextLengthW(hwnd);
        std::wstring buffer(static_cast<std::size_t>(length) + 1, L'\0');

        if (length > 0) {
            GetWindowTextW(hwnd, buffer.data(), length + 1);
        }

        buffer.resize(static_cast<std::size_t>(length));
        return buffer;
    }

    bool copy_to_clipboard(HWND owner, const std::wstring& text)
    {
        if (text.empty() || text == L"-") {
            return false;
        }

        if (!OpenClipboard(owner)) {
            return false;
        }

        EmptyClipboard();

        const SIZE_T bytes = (text.size() + 1) * sizeof(wchar_t);
        HGLOBAL data = GlobalAlloc(GMEM_MOVEABLE, bytes);

        if (!data) {
            CloseClipboard();
            return false;
        }

        void* target = GlobalLock(data);

        if (!target) {
            GlobalFree(data);
            CloseClipboard();
            return false;
        }

        memcpy(target, text.c_str(), bytes);
        GlobalUnlock(data);

        if (!SetClipboardData(CF_UNICODETEXT, data)) {
            GlobalFree(data);
            CloseClipboard();
            return false;
        }

        CloseClipboard();
        return true;
    }

    void write_node_log(const std::string& action, const std::string& detail)
    {
        write_project_log(action, detail);
    }

    struct BrowserProxySnapshot
    {
        bool captured = false;
        bool proxy_enable_exists = false;
        DWORD proxy_enable = 0;
        bool proxy_server_exists = false;
        std::wstring proxy_server;
        bool proxy_override_exists = false;
        std::wstring proxy_override;
    };

    BrowserProxySnapshot g_browser_proxy_snapshot;
    bool g_browser_proxy_managed = false;
    std::map<std::filesystem::path, std::string> g_firefox_pref_snapshots;

    bool read_internet_settings_dword(HKEY key, const wchar_t* name, DWORD& value, bool& exists)
    {
        DWORD type = 0;
        DWORD size = sizeof(value);
        LONG rc = RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<LPBYTE>(&value), &size);
        exists = rc == ERROR_SUCCESS && type == REG_DWORD;
        return rc == ERROR_SUCCESS || rc == ERROR_FILE_NOT_FOUND;
    }

    bool read_internet_settings_string(HKEY key, const wchar_t* name, std::wstring& value, bool& exists)
    {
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

    void notify_browser_proxy_changed()
    {
        InternetSetOptionW(nullptr, INTERNET_OPTION_SETTINGS_CHANGED, nullptr, 0);
        InternetSetOptionW(nullptr, INTERNET_OPTION_REFRESH, nullptr, 0);
    }

    std::vector<std::filesystem::path> firefox_pref_files()
    {
        wchar_t* appdata_raw = nullptr;
        std::vector<std::filesystem::path> result;
        if (_wdupenv_s(&appdata_raw, nullptr, L"APPDATA") != 0 || !appdata_raw) {
            return result;
        }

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

    bool is_firefox_proxy_pref_line(const std::string& line)
    {
        return line.find("user_pref(\"network.proxy.type\"") != std::string::npos ||
            line.find("user_pref(\"network.proxy.socks\"") != std::string::npos ||
            line.find("user_pref(\"network.proxy.socks_port\"") != std::string::npos ||
            line.find("user_pref(\"network.proxy.socks_version\"") != std::string::npos ||
            line.find("user_pref(\"network.proxy.socks_remote_dns\"") != std::string::npos;
    }

    void apply_firefox_system_proxy_mode()
    {
        for (const std::filesystem::path& prefs : firefox_pref_files()) {
            std::ifstream input(prefs, std::ios::binary);
            if (!input) continue;
            std::string original((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());

            if (!g_firefox_pref_snapshots.count(prefs)) {
                g_firefox_pref_snapshots[prefs] = original;
            }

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

        if (!g_firefox_pref_snapshots.empty()) {
            write_node_log("GUI_BROWSER_PROXY", "firefox system-proxy profiles=" + std::to_string(g_firefox_pref_snapshots.size()));
        }
    }

    void restore_firefox_proxy_settings()
    {
        for (const auto& item : g_firefox_pref_snapshots) {
            std::ofstream output(item.first, std::ios::binary | std::ios::trunc);
            if (output) output.write(item.second.data(), static_cast<std::streamsize>(item.second.size()));
        }

        if (!g_firefox_pref_snapshots.empty()) {
            write_node_log("GUI_BROWSER_PROXY", "firefox restored");
        }
        g_firefox_pref_snapshots.clear();
    }

    bool capture_browser_proxy_settings()
    {
        if (g_browser_proxy_snapshot.captured) return true;

        HKEY key = nullptr;
        LONG rc = RegOpenKeyExW(
            HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings",
            0,
            KEY_QUERY_VALUE | KEY_SET_VALUE,
            &key);
        if (rc != ERROR_SUCCESS) return false;

        BrowserProxySnapshot snapshot;
        bool ok =
            read_internet_settings_dword(key, L"ProxyEnable", snapshot.proxy_enable, snapshot.proxy_enable_exists) &&
            read_internet_settings_string(key, L"ProxyServer", snapshot.proxy_server, snapshot.proxy_server_exists) &&
            read_internet_settings_string(key, L"ProxyOverride", snapshot.proxy_override, snapshot.proxy_override_exists);

        RegCloseKey(key);
        if (!ok) return false;

        snapshot.captured = true;
        g_browser_proxy_snapshot = std::move(snapshot);
        return true;
    }

    bool set_browser_proxy_value(HKEY key, const wchar_t* name, const std::wstring& value, bool exists)
    {
        if (!exists) {
            RegDeleteValueW(key, name);
            return true;
        }
        return RegSetValueExW(
            key,
            name,
            0,
            REG_SZ,
            reinterpret_cast<const BYTE*>(value.c_str()),
            static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
    }

    bool apply_browser_socks_proxy(int port)
    {
        if (port <= 0 || port > 65535) return false;
        if (!capture_browser_proxy_settings()) return false;

        HKEY key = nullptr;
        LONG rc = RegOpenKeyExW(
            HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings",
            0,
            KEY_SET_VALUE,
            &key);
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
        write_node_log("GUI_BROWSER_PROXY", "socks 127.0.0.1:" + std::to_string(port));
        return true;
    }

    std::wstring browser_proxy_status_text()
    {
        HKEY key = nullptr;
        LONG rc = RegOpenKeyExW(
            HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings",
            0,
            KEY_QUERY_VALUE,
            &key);
        if (rc != ERROR_SUCCESS) return L"System proxy: unknown";

        DWORD enable = 0;
        bool enable_exists = false;
        std::wstring server;
        bool server_exists = false;
        read_internet_settings_dword(key, L"ProxyEnable", enable, enable_exists);
        read_internet_settings_string(key, L"ProxyServer", server, server_exists);
        RegCloseKey(key);

        if (!enable_exists || enable == 0) return L"System proxy: OFF";
        if (!server_exists || server.empty()) return L"System proxy: ON, server empty";
        return L"System proxy: " + server;
    }

    void restore_browser_proxy_settings()
    {
        restore_firefox_proxy_settings();
        HKEY key = nullptr;
        LONG rc = RegOpenKeyExW(
            HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings",
            0,
            KEY_SET_VALUE,
            &key);
        if (rc != ERROR_SUCCESS) return;

        if (g_browser_proxy_managed && g_browser_proxy_snapshot.captured && g_browser_proxy_snapshot.proxy_enable_exists) {
            RegSetValueExW(
                key,
                L"ProxyEnable",
                0,
                REG_DWORD,
                reinterpret_cast<const BYTE*>(&g_browser_proxy_snapshot.proxy_enable),
                sizeof(g_browser_proxy_snapshot.proxy_enable));
        }
        else {
            DWORD disabled = 0;
            RegSetValueExW(
                key,
                L"ProxyEnable",
                0,
                REG_DWORD,
                reinterpret_cast<const BYTE*>(&disabled),
                sizeof(disabled));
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
        write_node_log("GUI_BROWSER_PROXY", "restored");
    }

    std::wstring quote_arg(const std::wstring& value)
    {
        return L"\"" + value + L"\"";
    }

    std::wstring lower_wide(std::wstring value)
    {
        std::transform(value.begin(), value.end(), value.begin(), [](wchar_t ch) {
            return static_cast<wchar_t>(std::towlower(ch));
        });
        return value;
    }

    std::wstring default_browser_executable()
    {
        DWORD chars = 0;
        HRESULT hr = AssocQueryStringW(
            ASSOCF_NONE,
            ASSOCSTR_EXECUTABLE,
            L"https",
            L"open",
            nullptr,
            &chars);

        if (hr != S_FALSE || chars == 0) {
            return {};
        }

        std::wstring path(chars, L'\0');
        hr = AssocQueryStringW(
            ASSOCF_NONE,
            ASSOCSTR_EXECUTABLE,
            L"https",
            L"open",
            path.data(),
            &chars);

        if (FAILED(hr)) return {};
        if (!path.empty() && path.back() == L'\0') path.pop_back();
        return path;
    }

    std::wstring managed_browser_profile_path(const std::wstring& browser_tag)
    {
        wchar_t temp[MAX_PATH]{};
        GetTempPathW(_countof(temp), temp);
        std::filesystem::path profile = std::filesystem::path(temp) / (L"2p2-managed-browser-" + browser_tag);
        std::error_code ec;
        std::filesystem::create_directories(profile, ec);
        return profile.wstring();
    }

    void write_firefox_proxy_profile(const std::wstring& profile)
    {
        std::filesystem::path prefs = std::filesystem::path(profile) / L"prefs.js";
        std::ofstream out(prefs, std::ios::binary | std::ios::trunc);
        if (!out) return;
        out
            << "user_pref(\"network.proxy.type\", 1);\n"
            << "user_pref(\"network.proxy.socks\", \"127.0.0.1\");\n"
            << "user_pref(\"network.proxy.socks_port\", 1080);\n"
            << "user_pref(\"network.proxy.socks_version\", 5);\n"
            << "user_pref(\"network.proxy.socks_remote_dns\", true);\n"
            << "user_pref(\"browser.shell.checkDefaultBrowser\", false);\n";
    }

    std::wstring managed_browser_arguments(const std::wstring& executable)
    {
        const std::wstring lower = lower_wide(std::filesystem::path(executable).filename().wstring());

        if (lower.find(L"firefox") != std::wstring::npos) {
            std::wstring profile = managed_browser_profile_path(L"firefox-profile");
            write_firefox_proxy_profile(profile);
            return L"-no-remote -profile " + quote_arg(profile) + L" https://example.com/";
        }

        std::wstring profile = managed_browser_profile_path(L"chromium-profile");
        return
            L"--user-data-dir=" + quote_arg(profile) +
            L" --proxy-server=" + quote_arg(L"socks5://127.0.0.1:1080") +
            L" --host-resolver-rules=" + quote_arg(L"MAP * ~NOTFOUND , EXCLUDE 127.0.0.1") +
            L" https://example.com/";
    }

    std::vector<std::wstring> browser_candidates()
    {
        std::vector<std::wstring> result;
        std::wstring default_browser = default_browser_executable();
        if (!default_browser.empty()) {
            result.push_back(default_browser);
        }

        wchar_t* program_files = nullptr;
        wchar_t* program_files_x86 = nullptr;
        wchar_t* local_appdata = nullptr;

        _wdupenv_s(&program_files, nullptr, L"ProgramFiles");
        _wdupenv_s(&program_files_x86, nullptr, L"ProgramFiles(x86)");
        _wdupenv_s(&local_appdata, nullptr, L"LOCALAPPDATA");

        auto add = [&](const wchar_t* root, const wchar_t* tail) {
            if (!root) return;
            result.push_back((std::filesystem::path(root) / tail).wstring());
        };

        add(program_files, L"Google\\Chrome\\Application\\chrome.exe");
        add(program_files_x86, L"Google\\Chrome\\Application\\chrome.exe");
        add(local_appdata, L"Google\\Chrome\\Application\\chrome.exe");
        add(program_files, L"Microsoft\\Edge\\Application\\msedge.exe");
        add(program_files_x86, L"Microsoft\\Edge\\Application\\msedge.exe");
        add(program_files, L"Opera\\launcher.exe");
        add(local_appdata, L"Programs\\Opera\\launcher.exe");
        add(program_files, L"Mozilla Firefox\\firefox.exe");
        add(program_files_x86, L"Mozilla Firefox\\firefox.exe");
        result.push_back(L"chrome.exe");
        result.push_back(L"msedge.exe");
        result.push_back(L"firefox.exe");

        free(program_files);
        free(program_files_x86);
        free(local_appdata);
        return result;
    }

    bool open_managed_proxy_browser()
    {
        for (const std::wstring& candidate : browser_candidates()) {
            std::wstring args = managed_browser_arguments(candidate);
            HINSTANCE rc = ShellExecuteW(
                g_main_hwnd,
                L"open",
                candidate.c_str(),
                args.c_str(),
                nullptr,
                SW_SHOWNORMAL);
            if (reinterpret_cast<INT_PTR>(rc) > 32) {
                write_node_log("GUI_BROWSER_OPEN", to_utf8(candidate));
                return true;
            }
        }

        write_node_log("GUI_BROWSER_OPEN", "failed");
        return false;
    }

    std::wstring format_log_line(const std::string& line)
    {
        std::stringstream ss(line);
        long long unix_time = 0;

        if (!(ss >> unix_time)) {
            return to_wide(line);
        }

        time_t value = static_cast<time_t>(unix_time);
        tm local_time{};
        localtime_s(&local_time, &value);

        wchar_t stamp[32]{};
        wcsftime(stamp, _countof(stamp), L"%d:%m:%Y %H:%M:%S", &local_time);

        std::string rest;
        std::getline(ss, rest);
        rest = trim(rest);

        std::wstring result = stamp;

        if (!rest.empty()) {
            result += L" ";
            result += to_wide(rest);
        }

        return result;
    }

    bool is_diagnostic_hex_line(const std::string& line)
    {
        return line.find("_HEX") != std::string::npos ||
            line.find("SEND_HEX") != std::string::npos ||
            line.find("MESSAGE_HEX") != std::string::npos ||
            line.find("MESSAGE_UTF8_HEX") != std::string::npos;
    }

    bool is_chat_log_line(const std::string& line)
    {
        if (is_diagnostic_hex_line(line)) {
            return false;
        }

        return line.find("CHAT") != std::string::npos ||
            line.find("SEND") != std::string::npos ||
            line.find("MESSAGE") != std::string::npos ||
            line.find("RECV") != std::string::npos ||
            line.find("GUI_CHAT") != std::string::npos;
    }

    void set_edit_text_and_scroll(HWND edit, const std::wstring& output)
    {
        set_text(edit, output);
        int length = GetWindowTextLengthW(edit);
        SendMessageW(edit, EM_SETSEL, length, length);
        SendMessageW(edit, EM_SCROLLCARET, 0, 0);
    }

    void set_edit_text_top(HWND edit, const std::wstring& output)
    {
        set_text(edit, output);
        SendMessageW(edit, EM_SETSEL, 0, 0);
        SendMessageW(edit, EM_SCROLLCARET, 0, 0);
    }

    std::wstring xml_escape(const std::wstring& text)
    {
        std::wstring out;

        for (wchar_t ch : text) {
            if (ch == L'&') {
                out += L"&amp;";
            }
            else if (ch == L'<') {
                out += L"&lt;";
            }
            else if (ch == L'>') {
                out += L"&gt;";
            }
            else if (ch == L'"') {
                out += L"&quot;";
            }
            else {
                out.push_back(ch);
            }
        }

        return out;
    }

    void refresh_log()
    {
        std::ifstream in(node_log_filename());
        std::string line;
        std::deque<std::string> lines;

        while (std::getline(in, line)) {
            if (line.empty() || is_diagnostic_hex_line(line)) {
                continue;
            }

            lines.push_back(line);

            if (lines.size() > 10) {
                lines.pop_front();
            }
        }

        std::wstring output;

        for (const auto& item : lines) {
            output += format_log_line(item);
            output += L"\r\n";
        }

        set_edit_text_and_scroll(g_log, output);
    }

    void refresh_chat_messages()
    {
        std::ifstream in(node_log_filename());
        std::string line;
        std::deque<std::string> lines;

        while (std::getline(in, line)) {
            if (line.empty() || !is_chat_log_line(line)) {
                continue;
            }

            lines.push_back(line);

            if (lines.size() > 40) {
                lines.pop_front();
            }
        }

        std::wstring output;

        for (const auto& item : lines) {
            output += format_log_line(item);
            output += L"\r\n";
        }

        set_edit_text_and_scroll(g_chat_messages, output);
    }

    HWND create_label(HWND parent, const wchar_t* text, int x, int y)
    {
        return CreateWindowExW(
            0,
            L"STATIC",
            text,
            WS_CHILD | WS_VISIBLE,
            x,
            y,
            130,
            22,
            parent,
            nullptr,
            GetModuleHandleW(nullptr),
            nullptr);
    }

    HWND create_value(HWND parent, int id, int x, int y, int width)
    {
        return CreateWindowExW(
            WS_EX_CLIENTEDGE,
            L"STATIC",
            L"-",
            WS_CHILD | WS_VISIBLE | SS_LEFTNOWORDWRAP,
            x,
            y,
            width,
            22,
            parent,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
            GetModuleHandleW(nullptr),
            nullptr);
    }

    HWND create_button(HWND parent, int id, const wchar_t* text, int x, int y)
    {
        return CreateWindowExW(
            0,
            L"BUTTON",
            text,
            WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            x,
            y,
            120,
            32,
            parent,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
            GetModuleHandleW(nullptr),
            nullptr);
    }

    HWND create_button_sized(HWND parent, int id, const wchar_t* text, int x, int y, int width, int height)
    {
        HWND button = create_button(parent, id, text, x, y);
        SetWindowPos(button, nullptr, x, y, width, height, SWP_NOZORDER);
        return button;
    }

    void add_main(HWND hwnd)
    {
        g_main_controls.push_back(hwnd);
    }

    void add_chat(HWND hwnd)
    {
        g_chat_controls.push_back(hwnd);
        ShowWindow(hwnd, SW_HIDE);
    }

    void add_service(HWND hwnd)
    {
        g_service_controls.push_back(hwnd);
        ShowWindow(hwnd, SW_HIDE);
    }

    void add_mail(HWND hwnd)
    {
        g_mail_controls.push_back(hwnd);
        ShowWindow(hwnd, SW_HIDE);
    }

    void add_files(HWND hwnd)
    {
        g_files_controls.push_back(hwnd);
        ShowWindow(hwnd, SW_HIDE);
    }

    void add_programs(HWND hwnd)
    {
        g_programs_controls.push_back(hwnd);
        ShowWindow(hwnd, SW_HIDE);
    }

    void add_ble_program(HWND hwnd)
    {
        g_ble_program_controls.push_back(hwnd);
        ShowWindow(hwnd, SW_HIDE);
    }

    void add_lan_program(HWND hwnd)
    {
        g_lan_program_controls.push_back(hwnd);
        ShowWindow(hwnd, SW_HIDE);
    }

    void add_relay_program(HWND hwnd)
    {
        g_relay_program_controls.push_back(hwnd);
        ShowWindow(hwnd, SW_HIDE);
    }

    void add_picture(HWND hwnd)
    {
        g_picture_controls.push_back(hwnd);
        ShowWindow(hwnd, SW_HIDE);
    }

    HBITMAP load_program_bitmap(int resource_id)
    {
        HRSRC resource = FindResourceW(nullptr, MAKEINTRESOURCEW(resource_id), RT_RCDATA);
        if (!resource) {
            return nullptr;
        }

        DWORD size = SizeofResource(nullptr, resource);
        const void* bytes = LoadResource(nullptr, resource);
        if (!bytes || size == 0) {
            return nullptr;
        }

        HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, size);
        if (!memory) {
            return nullptr;
        }

        void* copy = GlobalLock(memory);
        if (!copy) {
            GlobalFree(memory);
            return nullptr;
        }
        std::memcpy(copy, bytes, size);
        GlobalUnlock(memory);

        IStream* stream = nullptr;
        if (CreateStreamOnHGlobal(memory, TRUE, &stream) != S_OK) {
            GlobalFree(memory);
            return nullptr;
        }

        Gdiplus::Bitmap image(stream);
        HBITMAP bitmap = nullptr;
        if (image.GetLastStatus() == Gdiplus::Ok &&
            image.GetHBITMAP(Gdiplus::Color(255, 255, 255, 255), &bitmap) == Gdiplus::Ok) {
            g_program_bitmaps.push_back(bitmap);
        }
        stream->Release();
        return bitmap;
    }

    HBITMAP load_scaled_png(const std::filesystem::path& path, int width, int height)
    {
        Gdiplus::Bitmap source(path.c_str());
        if (source.GetLastStatus() != Gdiplus::Ok) return nullptr;
        Gdiplus::Bitmap target(width, height, PixelFormat32bppARGB);
        Gdiplus::Graphics graphics(&target);
        graphics.Clear(Gdiplus::Color(255, 255, 255, 255));
        graphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        graphics.DrawImage(&source, 0, 0, width, height);
        HBITMAP bitmap = nullptr;
        return target.GetHBITMAP(Gdiplus::Color(255, 255, 255, 255), &bitmap) == Gdiplus::Ok
            ? bitmap
            : nullptr;
    }

    void replace_static_bitmap(HWND control, HBITMAP& current, const std::filesystem::path& path, int width, int height)
    {
        HBITMAP next = load_scaled_png(path, width, height);
        if (!next) return;
        SendMessageW(control, STM_SETIMAGE, IMAGE_BITMAP, reinterpret_cast<LPARAM>(next));
        if (current) DeleteObject(current);
        current = next;
    }

    PictureIdentityArtifact refresh_own_picture_identity(bool force)
    {
        std::string node_id = read_identity_node_id();
        if (node_id.empty()) node_id = load_or_create_identity().node_id;
        const uint64_t bytes = picture_identity_log_bytes(node_id);
        PictureIdentityArtifact artifact = ensure_picture_identity(node_id, bytes, false, force);
        if (artifact.success) {
            replace_static_bitmap(g_picture_preview, g_picture_preview_bitmap, artifact.preview_path, 96, 96);
            if (g_picture_image) replace_static_bitmap(g_picture_image, g_picture_large_bitmap, artifact.large_path, 420, 420);
            if (g_picture_node_id) set_text(g_picture_node_id, to_wide(node_id));
            if (g_picture_log_bytes) set_text(g_picture_log_bytes, std::to_wstring(bytes));
            if (g_picture_status) set_text(g_picture_status,
                L"Own picture | " + std::to_wstring(bytes) + L" bytes | " + std::to_wstring(artifact.point_count) + L" points");
            write_node_log("PICTURE_IDENTITY", std::string(force ? "recreate " : "load ") + node_id +
                " bytes=" + std::to_string(bytes) + " points=" + std::to_string(artifact.point_count));
        }
        else if (g_picture_status) {
            set_text(g_picture_status, to_wide(artifact.error));
        }
        return artifact;
    }

    void simulate_picture_identity()
    {
        const std::string node_id = trim(to_utf8(get_window_text(g_picture_node_id)));
        const std::string bytes_text = trim(to_utf8(get_window_text(g_picture_log_bytes)));
        uint64_t bytes = 0;
        try { bytes = bytes_text.empty() ? 0 : std::stoull(bytes_text); }
        catch (...) { set_text(g_picture_status, L"Log size must be a non-negative integer"); return; }
        PictureIdentityArtifact artifact = ensure_picture_identity(node_id, bytes, true, true);
        if (!artifact.success) { set_text(g_picture_status, to_wide(artifact.error)); return; }
        replace_static_bitmap(g_picture_image, g_picture_large_bitmap, artifact.large_path, 420, 420);
        set_text(g_picture_status,
            L"SIMULATION | " + std::to_wstring(bytes) + L" bytes | " + std::to_wstring(artifact.point_count) + L" points");
        write_node_log("PICTURE_IDENTITY", "simulate " + node_id + " bytes=" + std::to_string(bytes));
    }

    HWND create_program_icon(HWND parent, int id, int resource_id, int x, int y)
    {
        HWND icon = CreateWindowExW(
            0,
            L"STATIC",
            L"",
            WS_CHILD | WS_VISIBLE | SS_BITMAP | SS_NOTIFY,
            x,
            y,
            80,
            80,
            parent,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
            GetModuleHandleW(nullptr),
            nullptr);
        HBITMAP bitmap = load_program_bitmap(resource_id);
        if (bitmap) {
            SendMessageW(icon, STM_SETIMAGE, IMAGE_BITMAP, reinterpret_cast<LPARAM>(bitmap));
        }
        return icon;
    }

    void set_controls_visible(const std::vector<HWND>& controls, bool visible)
    {
        for (HWND hwnd : controls) {
            ShowWindow(hwnd, visible ? SW_SHOW : SW_HIDE);
        }
    }

    void update_status()
    {
        NodeStatus status = g_controller.getStatus();

        set_text(g_status, status.running ? L"Running" : L"Stopped");
        set_text(g_node_id, status.node_id.empty() ? L"-" : to_wide(status.node_id));

        if (status.port > 0) {
            set_text(g_port, std::to_wstring(status.port));
        }
        else {
            set_text(g_port, L"-");
        }

        set_text(g_bootstrap, status.bootstrap_mode ? L"ON" : L"OFF");
        set_text(g_seed_url, status.seed_url.empty() ? L"-" : to_wide(status.seed_url));

        EnableWindow(g_start, status.running ? FALSE : TRUE);
        EnableWindow(g_stop, status.running ? TRUE : FALSE);
        EnableWindow(g_run_command, TRUE);
    }

    int lane_index(ContactLane lane)
    {
        return static_cast<int>(lane);
    }

    int lane_y(ContactLane lane)
    {
        switch (lane) {
        case ContactLane::Bootstrap: return 18;
        case ContactLane::Hard: return 53;
        case ContactLane::Soft: return 88;
        case ContactLane::Runtime: return 123;
        }

        return 53;
    }

    void clear_contact_buttons()
    {
        for (const auto& item : g_contact_buttons) {
            if (g_tooltip && item.hwnd) {
                TOOLINFOW ti{};
                ti.cbSize = sizeof(ti);
                ti.uFlags = TTF_IDISHWND;
                ti.hwnd = g_main_hwnd;
                ti.uId = reinterpret_cast<UINT_PTR>(item.hwnd);
                SendMessageW(g_tooltip, TTM_DELTOOLW, 0, reinterpret_cast<LPARAM>(&ti));
            }
            DestroyWindow(item.hwnd);
        }

        g_contact_buttons.clear();
        for (const auto& item : g_mail_contact_buttons) {
            if (g_tooltip && item.hwnd) {
                TOOLINFOW ti{};
                ti.cbSize = sizeof(ti);
                ti.uFlags = TTF_IDISHWND;
                ti.hwnd = g_main_hwnd;
                ti.uId = reinterpret_cast<UINT_PTR>(item.hwnd);
                SendMessageW(g_tooltip, TTM_DELTOOLW, 0, reinterpret_cast<LPARAM>(&ti));
            }
            DestroyWindow(item.hwnd);
        }
        g_mail_contact_buttons.clear();
        g_tooltip_texts.clear();
        g_tooltip_texts.reserve(512);
    }
    bool is_probable_node_id(const std::string& value)
    {
        if (value.size() < 16 || value.size() > 80) {
            return false;
        }

        for (char ch : value) {
            if (!std::isxdigit(static_cast<unsigned char>(ch))) {
                return false;
            }
        }

        return true;
    }

    void remember_contact(
        std::map<std::pair<int, std::string>, ContactButton>& contacts,
        ContactLane lane,
        const std::string& node_id,
        uint64_t last_success = 0)
    {
        if (!is_probable_node_id(node_id)) {
            return;
        }

        NodeStatus status = g_controller.getStatus();
        if (!status.node_id.empty() && node_id == status.node_id) {
            return;
        }

        auto key = std::make_pair(lane_index(lane), node_id);
        auto& contact = contacts[key];
        contact.node_id = node_id;
        contact.lane = lane;
        contact.last_success = std::max(contact.last_success, last_success);
        contact.online = contact.online || last_success != 0;
    }

    void load_contacts_file(
        std::map<std::pair<int, std::string>, ContactButton>& contacts,
        const std::string& path,
        ContactLane lane)
    {
        std::ifstream in(path);
        std::string line;

        while (std::getline(in, line)) {
            std::stringstream ss(line);
            std::string node_id;
            ss >> node_id;
            remember_contact(contacts, lane, node_id);
        }
    }

    std::unordered_map<std::string, uint64_t> load_success_times()
    {
        std::ifstream in(node_log_filename());
        std::string line;
        std::unordered_map<std::string, uint64_t> result;

        while (std::getline(in, line)) {
            std::stringstream ss(line);
            uint64_t ts = 0;
            ss >> ts;

            if (ts == 0) {
                continue;
            }

            std::string token;
            while (ss >> token) {
                const std::string prefix = "from=";
                if (token.rfind(prefix, 0) == 0) {
                    std::string node_id = token.substr(prefix.size());
                    if (is_probable_node_id(node_id)) {
                        result[node_id] = std::max(result[node_id], ts);
                    }
                }
            }
        }

        return result;
    }

    std::vector<ContactButton> collect_contacts(ContactLane lane)
    {
        std::map<std::pair<int, std::string>, ContactButton> contacts;
        auto success = load_success_times();

        if (lane == ContactLane::Bootstrap) {
            load_contacts_file(contacts, "bootstrap.dat", lane);
        }
        else if (lane == ContactLane::Hard) {
            for (const auto& peer : g_controller.peers()) {
                remember_contact(contacts, lane, peer.node_id);
            }
            load_contacts_file(contacts, "peers.dat", lane);
        }
        else if (lane == ContactLane::Soft) {
            load_contacts_file(contacts, "softpeers.dat", lane);
        }
        else if (lane == ContactLane::Runtime) {
            for (const auto& item : success) {
                remember_contact(contacts, lane, item.first, item.second);
            }
        }

        for (auto& item : contacts) {
            auto it = success.find(item.second.node_id);
            if (it != success.end()) {
                item.second.online = true;
                item.second.last_success = std::max(item.second.last_success, it->second);
            }
        }

        std::vector<ContactButton> result;
        for (const auto& item : contacts) {
            result.push_back(item.second);
        }

        std::sort(result.begin(), result.end(), [](const ContactButton& left, const ContactButton& right) {
            if (left.online != right.online) {
                return left.online > right.online;
            }
            if (left.last_success != right.last_success) {
                return left.last_success > right.last_success;
            }
            return left.node_id < right.node_id;
            });

        return result;
    }

    void add_tooltip(HWND target, const std::string& node_id)
    {
        if (!g_tooltip) {
            return;
        }

        g_tooltip_texts.push_back(to_wide(node_id));

        TOOLINFOW ti{};
        ti.cbSize = sizeof(ti);
        ti.uFlags = TTF_SUBCLASS | TTF_IDISHWND;
        ti.hwnd = g_main_hwnd;
        ti.uId = reinterpret_cast<UINT_PTR>(target);
        ti.lpszText = const_cast<LPWSTR>(g_tooltip_texts.back().c_str());
        GetClientRect(target, &ti.rect);

        SendMessageW(g_tooltip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&ti));
    }

    void render_contact_row(ContactLane lane, const std::vector<ContactButton>& contacts)
    {
        const int lane_id = lane_index(lane);
        const int offset = g_lane_offsets[lane_id];
        int x = 195 - offset;
        int y = lane_y(lane);

        for (const auto& contact : contacts) {
            if (x > 750) {
                break;
            }

            if (x + 32 >= 195) {
                std::wstring text = to_wide(contact.node_id.substr(0, std::min<std::size_t>(2, contact.node_id.size())));
                int id = IDC_CONTACT_BASE + static_cast<int>(g_contact_buttons.size());

                if (id >= IDC_CONTACT_LIMIT) {
                    break;
                }

                HWND button = CreateWindowExW(
                    0,
                    L"BUTTON",
                    text.c_str(),
                    WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                    x,
                    y,
                    32,
                    24,
                    g_main_hwnd,
                    reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                    GetModuleHandleW(nullptr),
                    nullptr);

                ShowWindow(button, g_chat_visible ? SW_SHOW : SW_HIDE);
                add_tooltip(button, contact.node_id);

                ContactButton copy = contact;
                copy.hwnd = button;
                g_contact_buttons.push_back(copy);
            }

            x += 36;
        }
        HWND scrollbar = g_lane_scrollbars[lane_id];
        if (scrollbar) {
            int content_width = static_cast<int>(contacts.size()) * 36;
            int max_offset = std::max(0, content_width - 555);
            SCROLLINFO si{};
            si.cbSize = sizeof(si);
            si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
            si.nMin = 0;
            si.nMax = max_offset;
            si.nPage = 60;
            si.nPos = std::min(g_lane_offsets[lane_id], max_offset);
            g_lane_offsets[lane_id] = si.nPos;
            SetScrollInfo(scrollbar, SB_CTL, &si, TRUE);
            ShowWindow(scrollbar, g_chat_visible && max_offset > 0 ? SW_SHOW : SW_HIDE);
        }
    }

    void refresh_route_rows()
    {
        NodeRouteStatus route_status = g_controller.routes();
        auto bootstrap = collect_contacts(ContactLane::Bootstrap);
        auto hard = collect_contacts(ContactLane::Hard);
        auto soft = collect_contacts(ContactLane::Soft);
        auto runtime = collect_contacts(ContactLane::Runtime);

        set_text(g_chat_bootstrap, std::to_wstring(std::max<std::size_t>(route_status.bootstrap_routes, bootstrap.size())));
        set_text(g_chat_hard, std::to_wstring(std::max<std::size_t>(route_status.hard_routes, hard.size())));
        set_text(g_chat_soft, std::to_wstring(std::max<std::size_t>(route_status.soft_routes, soft.size())));
        set_text(g_chat_runtime, std::to_wstring(std::max<std::size_t>(route_status.runtime_routes, runtime.size())));

        clear_contact_buttons();
        render_contact_row(ContactLane::Bootstrap, bootstrap);
        render_contact_row(ContactLane::Hard, hard);
        render_contact_row(ContactLane::Soft, soft);
        render_contact_row(ContactLane::Runtime, runtime);
    }

    void refresh_service_status()
    {
        BluetoothSeedStatus status = g_controller.bluetoothSeedStatus();
        LanSeedStatus lan_status = g_controller.lanSeedStatus();
        auto now = std::chrono::steady_clock::now();
        if (g_bt_diagnostics_at.time_since_epoch().count() == 0 ||
            now - g_bt_diagnostics_at > std::chrono::seconds(10)) {
            g_bt_diagnostics = get_bluetooth_seed_diagnostics();
            g_bt_diagnostics_at = now;
        }
        BluetoothSeedDiagnostics diagnostics = g_bt_diagnostics;
        std::string seed_url = status.seed_url;

        if (seed_url.empty()) {
            seed_url = g_controller.seedUrl();
        }

        std::string lan_seed_url = lan_status.seed_url;

        if (lan_seed_url.empty()) {
            lan_seed_url = seed_url;
        }

        if (g_lan_status) {
            set_text(g_lan_status, to_wide(lan_status.state.empty() ? "stopped" : lan_status.state));
            set_text(g_lan_seed_url, lan_seed_url.empty() ? L"-" : to_wide(lan_seed_url));
            set_text(g_lan_sent, std::to_wstring(lan_status.broadcasts_sent));
            set_text(g_lan_received, std::to_wstring(lan_status.cards_received));
            set_text(g_lan_nearby, std::to_wstring(lan_status.nearby_devices));
            set_text(g_lan_last, lan_status.last_received_card.empty() ? L"-" : to_wide(lan_status.last_received_from + " " + lan_status.last_received_card));
            set_text(g_lan_toggle, lan_status.broadcasting ? L"Stop LAN Seed Beacon" : L"Start LAN Seed Beacon");
        }

        set_text(g_bt_status, to_wide(status.state.empty() ? "unavailable" : status.state));
        set_text(g_bt_seed_url, seed_url.empty() ? L"-" : to_wide(seed_url));
        set_text(g_bt_sent, std::to_wstring(status.cards_sent));
        set_text(g_bt_received, std::to_wstring(status.cards_received));
        set_text(g_bt_nearby, std::to_wstring(status.nearby_devices));
        set_text(g_bt_last, status.last_received_card.empty() ? L"-" : to_wide(status.last_received_card));
        set_text(g_bt_adapter, diagnostics.adapter_found ? to_wide(diagnostics.adapter_id.empty() ? "found" : diagnostics.adapter_id) : L"not found");
        set_text(g_bt_ble, diagnostics.low_energy_supported ? L"supported" : L"unsupported");
        set_text(g_bt_peripheral, diagnostics.peripheral_role_supported ? L"supported" : L"unsupported");
        set_text(
            g_bt_publisher,
            to_wide((diagnostics.publisher_start_ok ? "start ok, " : "start failed, ") + diagnostics.publisher_status));
        set_text(g_bt_error, diagnostics.error.empty() ? L"-" : to_wide(diagnostics.error));
        set_text(g_bt_toggle, status.broadcasting ? L"Stop Bluetooth Seed Beacon" : L"Start Bluetooth Seed Beacon");
    }

    std::wstring format_mail_time(uint64_t unix_time)
    {
        if (unix_time == 0) {
            return L"-";
        }

        time_t value = static_cast<time_t>(unix_time);
        tm local_time{};
        localtime_s(&local_time, &value);

        wchar_t stamp[32]{};
        wcsftime(stamp, _countof(stamp), L"%d.%m %H:%M", &local_time);
        return stamp;
    }

    std::wstring format_mail_item(const MailListItem& item)
    {
        std::wstring line = format_mail_time(item.created);
        line += L" | ";
        line += to_wide(item.from.empty() ? "-" : item.from.substr(0, std::min<std::size_t>(8, item.from.size())));
        line += L" -> ";
        line += to_wide(item.to.empty() ? "-" : item.to.substr(0, std::min<std::size_t>(8, item.to.size())));
        line += L" | ";
        line += to_wide(item.subject.empty() ? item.id : item.subject);
        line += L" | ";
        line += to_wide(item.status);
        line += L" | attempts=";
        line += std::to_wstring(item.attempts);
        return line;
    }

    void show_mail_item(int index)
    {
        for (HWND link : g_mail_object_links) {
            DestroyWindow(link);
        }
        g_mail_object_links.clear();

        if (index < 0 || index >= static_cast<int>(g_mail_items.size())) {
            set_text(g_mail_view, L"");
            return;
        }

        const MailListItem& item = g_mail_items[static_cast<std::size_t>(index)];
        MailReadResult mail = g_controller.read_mail(item.id);

        if (!mail.found) {
            set_text(g_mail_view, L"Not found");
            return;
        }

        std::wstringstream out;
        out << L"id: " << to_wide(mail.id) << L"\r\n";
        out << L"from: " << to_wide(mail.from) << L"\r\n";
        out << L"to: " << to_wide(mail.to) << L"\r\n";
        out << L"subject: " << to_wide(mail.subject) << L"\r\n";
        out << L"status: " << to_wide(mail.status.empty() ? item.status : mail.status) << L"\r\n";
        out << L"attempts: " << mail.attempts << L"\r\n\r\n";

        if (!mail.body.empty()) {
            out << L"Body\r\n" << to_wide(mail.body) << L"\r\n\r\n";
        }

        if (!mail.objects.empty()) {
            out << L"Objects\r\n";

            for (const MailObject& object : mail.objects) {
                out
                    << to_wide(object.kind)
                    << L" "
                    << to_wide(object.name.empty() ? object.value : object.name)
                    << L" "
                    << to_wide(object.hash)
                    << L" size="
                    << object.size
                    << L"\r\n";
            }

            out << L"\r\n";
        }

        if (!mail.receipts.empty()) {
            out << L"Receipts\r\n";

            for (const MailReceipt& receipt : mail.receipts) {
                out
                    << to_wide(receipt.id)
                    << L" from="
                    << to_wide(receipt.from)
                    << L" status="
                    << to_wide(receipt.status)
                    << L"\r\n";
            }
        }

        set_edit_text_top(g_mail_view, out.str());

        int x = 20;
        int y = 354;
        int index_link = 0;

        for (const MailObject& object : mail.objects) {
            if (index_link >= IDC_MAIL_OBJECT_LIMIT - IDC_MAIL_OBJECT_BASE) {
                break;
            }

            if (object.kind != "file" && object.kind != "link") {
                continue;
            }

            std::wstring target = to_wide(object.value);
            std::wstring label =
                to_wide(
                    object.name.empty()
                    ? object.value
                    : object.name);

            if (target.empty()) {
                continue;
            }

            std::wstring markup =
                L"<a href=\"" +
                xml_escape(target) +
                L"\">" +
                xml_escape(label) +
                L"</a>";

            HWND link = CreateWindowExW(
                0,
                WC_LINK,
                markup.c_str(),
                WS_CHILD | WS_VISIBLE,
                x,
                y,
                230,
                22,
                g_main_hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_MAIL_OBJECT_BASE + index_link)),
                GetModuleHandleW(nullptr),
                nullptr);

            g_mail_object_links.push_back(link);
            x += 240;

            if (x + 230 > 750) {
                x = 20;
                y += 24;
            }

            ++index_link;
        }
    }

    void refresh_mail_view()
    {
        if (!g_mail_list) {
            return;
        }

        int old_index = selected_mail_index();
        std::string selected_id;

        if (old_index >= 0 &&
            old_index < static_cast<int>(g_mail_items.size()))
        {
            selected_id = g_mail_items[static_cast<std::size_t>(old_index)].id;
        }

        render_mail_contacts();
        SendMessageW(g_mail_list, LB_RESETCONTENT, 0, 0);
        g_mail_items = g_controller.list_mail(g_mail_folder);

        for (const MailListItem& item : g_mail_items) {
            std::wstring line = format_mail_item(item);
            SendMessageW(g_mail_list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(line.c_str()));
        }

        int selected_index = -1;

        if (!selected_id.empty()) {
            for (int i = 0; i < static_cast<int>(g_mail_items.size()); ++i) {
                if (g_mail_items[static_cast<std::size_t>(i)].id == selected_id) {
                    selected_index = i;
                    break;
                }
            }
        }

        if (selected_index >= 0) {
            SendMessageW(g_mail_list, LB_SETCURSEL, selected_index, 0);
            show_mail_item(selected_index);
        }
        else {
            SendMessageW(g_mail_list, LB_SETCURSEL, static_cast<WPARAM>(-1), 0);
            set_text(g_mail_view, L"");
            for (HWND link : g_mail_object_links) {
                DestroyWindow(link);
            }
            g_mail_object_links.clear();
        }
    }

    void browse_mail_attachment()
    {
        std::error_code cwd_ec;
        const std::filesystem::path original_directory =
            std::filesystem::current_path(cwd_ec);
        wchar_t file_name[MAX_PATH] = {};
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = g_main_hwnd;
        ofn.lpstrFile = file_name;
        ofn.nMaxFile = _countof(file_name);
        ofn.lpstrFilter = L"All files\0*.*\0";
        ofn.nFilterIndex = 1;
        ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_EXPLORER |
            OFN_NOCHANGEDIR;

        if (GetOpenFileNameW(&ofn)) {
            SetWindowTextW(g_mail_attach, file_name);
        }

        if (!cwd_ec) {
            std::error_code restore_ec;
            std::filesystem::current_path(original_directory, restore_ec);
            if (restore_ec) {
                write_node_log("GUI_MAIL_ATTACH", "working_directory_restore_failed");
            }
        }
    }

    void refresh_files_view()
    {
        if (!g_files_list) {
            return;
        }

        SendMessageW(g_files_list, LB_RESETCONTENT, 0, 0);
        g_files_items.clear();

        const std::filesystem::path dir =
            std::filesystem::path("mail") / "files";

        if (!std::filesystem::exists(dir)) {
            return;
        }

        std::error_code iter_ec;
        std::filesystem::directory_iterator it(dir, iter_ec);
        std::filesystem::directory_iterator end;

        for (; !iter_ec && it != end; it.increment(iter_ec))
        {
            const std::filesystem::directory_entry& entry = *it;
            std::error_code type_ec;

            if (!entry.is_regular_file(type_ec)) {
                continue;
            }

            g_files_items.push_back(entry.path());
        }

        std::sort(g_files_items.begin(), g_files_items.end());

        for (const std::filesystem::path& path : g_files_items) {
            std::error_code ec;
            uintmax_t size = std::filesystem::file_size(path, ec);

            std::wstring line =
                path.filename().wstring() +
                L"    " +
                (ec ? L"-" : std::to_wstring(size)) +
                L" bytes";

            SendMessageW(
                g_files_list,
                LB_ADDSTRING,
                0,
                reinterpret_cast<LPARAM>(line.c_str()));
        }
    }

    void open_selected_file()
    {
        if (!g_files_list) {
            return;
        }

        int index =
            static_cast<int>(
                SendMessageW(g_files_list, LB_GETCURSEL, 0, 0));

        if (index < 0 ||
            index >= static_cast<int>(g_files_items.size()))
        {
            return;
        }

        ShellExecuteW(
            g_main_hwnd,
            L"open",
            g_files_items[static_cast<std::size_t>(index)].c_str(),
            nullptr,
            nullptr,
            SW_SHOWNORMAL);
    }

    std::vector<ContactButton> collect_mail_contacts()
    {
        std::map<std::string, ContactButton> unique;

        for (ContactLane lane : {
            ContactLane::Bootstrap,
            ContactLane::Hard,
            ContactLane::Soft,
            ContactLane::Runtime
            })
        {
            for (const ContactButton& contact : collect_contacts(lane)) {
                auto& item = unique[contact.node_id];

                if (item.node_id.empty()) {
                    item = contact;
                }
                else {
                    item.online = item.online || contact.online;
                    item.last_success = std::max(item.last_success, contact.last_success);
                }
            }
        }

        std::vector<ContactButton> result;

        for (const auto& item : unique) {
            result.push_back(item.second);
        }

        std::sort(result.begin(), result.end(), [](const ContactButton& left, const ContactButton& right) {
            if (left.online != right.online) {
                return left.online > right.online;
            }
            if (left.last_success != right.last_success) {
                return left.last_success > right.last_success;
            }
            return left.node_id < right.node_id;
            });

        return result;
    }

    void render_mail_contacts()
    {
        for (const auto& item : g_mail_contact_buttons) {
            if (g_tooltip && item.hwnd) {
                TOOLINFOW ti{};
                ti.cbSize = sizeof(ti);
                ti.uFlags = TTF_IDISHWND;
                ti.hwnd = g_main_hwnd;
                ti.uId = reinterpret_cast<UINT_PTR>(item.hwnd);
                SendMessageW(g_tooltip, TTM_DELTOOLW, 0, reinterpret_cast<LPARAM>(&ti));
            }

            DestroyWindow(item.hwnd);
        }

        g_mail_contact_buttons.clear();

        const auto contacts = collect_mail_contacts();
        int x = 20;
        const int y = 58;

        for (const ContactButton& contact : contacts) {
            if (x + 32 > 750) {
                break;
            }

            int id = IDC_MAIL_CONTACT_BASE + static_cast<int>(g_mail_contact_buttons.size());

            if (id >= IDC_MAIL_CONTACT_LIMIT) {
                break;
            }

            std::wstring text = to_wide(contact.node_id.substr(0, std::min<std::size_t>(2, contact.node_id.size())));

            HWND button = CreateWindowExW(
                0,
                L"BUTTON",
                text.c_str(),
                WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                x,
                y,
                30,
                24,
                g_main_hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                GetModuleHandleW(nullptr),
                nullptr);

            add_tooltip(button, contact.node_id);

            ContactButton copy = contact;
            copy.hwnd = button;
            g_mail_contact_buttons.push_back(copy);

            x += 34;
        }
    }

    int selected_mail_index()
    {
        if (!g_mail_list) {
            return -1;
        }

        return static_cast<int>(SendMessageW(g_mail_list, LB_GETCURSEL, 0, 0));
    }

    void retry_selected_mail()
    {
        int index = selected_mail_index();

        if (index < 0 || index >= static_cast<int>(g_mail_items.size())) {
            return;
        }

        g_controller.retry_mail(g_mail_items[static_cast<std::size_t>(index)].id);
        refresh_mail_view();
    }

    void delete_selected_mail()
    {
        int index = selected_mail_index();

        if (index < 0 || index >= static_cast<int>(g_mail_items.size())) {
            return;
        }

        g_controller.delete_mail(g_mail_items[static_cast<std::size_t>(index)].id);
        refresh_mail_view();
    }

    void send_mail_from_fields()
    {
        std::string to = trim(to_utf8(get_window_text(g_mail_to)));
        std::string body = trim(to_utf8(get_window_text(g_mail_body)));
        std::string attach = trim(to_utf8(get_window_text(g_mail_attach)));
        std::string link = trim(to_utf8(get_window_text(g_mail_link)));

        if (to.empty() || body.empty()) {
            write_node_log("GUI_MAIL_SEND", "empty");
            return;
        }

        std::vector<MailObject> objects;

        if (!attach.empty()) {
            MailObject item;
            item.kind = "file";
            item.value = attach;
            item.name = std::filesystem::path(attach).filename().string();
            item.hash = item.name;

            std::error_code ec;
            uintmax_t size = std::filesystem::file_size(attach, ec);

            if (!ec) {
                item.size = static_cast<uint64_t>(size);
                item.hash += "_" + std::to_string(item.size);
            }

            objects.push_back(item);
        }

        if (!link.empty()) {
            MailObject item;
            item.kind = "link";
            item.name = link;
            item.value = link;
            objects.push_back(item);
        }

        if (g_controller.send_mail(to, body, objects)) {
            write_node_log("GUI_MAIL_SEND", to);
            SetWindowTextW(g_mail_body, L"");
            SetWindowTextW(g_mail_attach, L"");
            SetWindowTextW(g_mail_link, L"");
            g_mail_folder = "outbox";
        }
        else {
            write_node_log("GUI_MAIL_SEND", "queued_or_failed " + to);
        }

        refresh_mail_view();
    }

    void show_main_view()
    {
        for (HWND link : g_mail_object_links) {
            DestroyWindow(link);
        }
        g_mail_object_links.clear();

        g_chat_visible = false;
        g_service_visible = false;
        g_mail_visible = false;
        g_files_visible = false;
        g_programs_visible = false;
        g_picture_visible = false;
        g_program_execution = ProgramExecution::None;
        set_controls_visible(g_chat_controls, false);
        set_controls_visible(g_service_controls, false);
        set_controls_visible(g_mail_controls, false);
        set_controls_visible(g_files_controls, false);
        set_controls_visible(g_programs_controls, false);
        set_controls_visible(g_ble_program_controls, false);
        set_controls_visible(g_lan_program_controls, false);
        set_controls_visible(g_relay_program_controls, false);
        set_controls_visible(g_picture_controls, false);
        for (const auto& item : g_contact_buttons) {
            ShowWindow(item.hwnd, SW_HIDE);
        }
        for (const auto& item : g_mail_contact_buttons) {
            ShowWindow(item.hwnd, SW_HIDE);
        }
        for (HWND scrollbar : g_lane_scrollbars) {
            if (scrollbar) {
                ShowWindow(scrollbar, SW_HIDE);
            }
        }
        set_controls_visible(g_main_controls, true);
        update_status();
        refresh_log();
    }

    void show_chat_view()
    {
        for (HWND link : g_mail_object_links) {
            DestroyWindow(link);
        }
        g_mail_object_links.clear();

        g_chat_visible = true;
        g_service_visible = false;
        g_mail_visible = false;
        g_files_visible = false;
        g_programs_visible = false;
        g_picture_visible = false;
        g_program_execution = ProgramExecution::None;
        set_controls_visible(g_main_controls, false);
        set_controls_visible(g_service_controls, false);
        set_controls_visible(g_mail_controls, false);
        set_controls_visible(g_files_controls, false);
        set_controls_visible(g_programs_controls, false);
        set_controls_visible(g_ble_program_controls, false);
        set_controls_visible(g_lan_program_controls, false);
        set_controls_visible(g_relay_program_controls, false);
        set_controls_visible(g_picture_controls, false);
        for (const auto& item : g_mail_contact_buttons) {
            ShowWindow(item.hwnd, SW_HIDE);
        }
        set_controls_visible(g_chat_controls, true);
        refresh_route_rows();
        refresh_chat_messages();
        SetFocus(g_chat_input);
    }

    void show_service_view()
    {
        for (HWND link : g_mail_object_links) {
            DestroyWindow(link);
        }
        g_mail_object_links.clear();

        g_chat_visible = false;
        g_service_visible = true;
        g_mail_visible = false;
        g_files_visible = false;
        g_programs_visible = false;
        g_picture_visible = false;
        g_program_execution = ProgramExecution::None;
        set_controls_visible(g_main_controls, false);
        set_controls_visible(g_chat_controls, false);
        set_controls_visible(g_mail_controls, false);
        set_controls_visible(g_files_controls, false);
        set_controls_visible(g_programs_controls, false);
        set_controls_visible(g_ble_program_controls, false);
        set_controls_visible(g_lan_program_controls, false);
        set_controls_visible(g_relay_program_controls, false);
        set_controls_visible(g_picture_controls, false);
        for (const auto& item : g_contact_buttons) {
            ShowWindow(item.hwnd, SW_HIDE);
        }
        for (const auto& item : g_mail_contact_buttons) {
            ShowWindow(item.hwnd, SW_HIDE);
        }
        for (HWND scrollbar : g_lane_scrollbars) {
            if (scrollbar) {
                ShowWindow(scrollbar, SW_HIDE);
            }
        }
        set_controls_visible(g_service_controls, true);
        refresh_service_status();
    }

    void show_picture_view()
    {
        g_chat_visible = false;
        g_service_visible = false;
        g_mail_visible = false;
        g_files_visible = false;
        g_programs_visible = false;
        g_picture_visible = true;
        g_program_execution = ProgramExecution::None;
        set_controls_visible(g_main_controls, false);
        set_controls_visible(g_chat_controls, false);
        set_controls_visible(g_service_controls, false);
        set_controls_visible(g_mail_controls, false);
        set_controls_visible(g_files_controls, false);
        set_controls_visible(g_programs_controls, false);
        set_controls_visible(g_ble_program_controls, false);
        set_controls_visible(g_lan_program_controls, false);
        set_controls_visible(g_relay_program_controls, false);
        set_controls_visible(g_picture_controls, true);
        for (const auto& item : g_contact_buttons) ShowWindow(item.hwnd, SW_HIDE);
        for (const auto& item : g_mail_contact_buttons) ShowWindow(item.hwnd, SW_HIDE);
        refresh_own_picture_identity(false);
    }

    void show_mail_view()
    {
        g_chat_visible = false;
        g_service_visible = false;
        g_mail_visible = true;
        g_files_visible = false;
        g_programs_visible = false;
        g_picture_visible = false;
        g_program_execution = ProgramExecution::None;
        set_controls_visible(g_main_controls, false);
        set_controls_visible(g_chat_controls, false);
        set_controls_visible(g_service_controls, false);
        set_controls_visible(g_files_controls, false);
        set_controls_visible(g_programs_controls, false);
        set_controls_visible(g_ble_program_controls, false);
        set_controls_visible(g_lan_program_controls, false);
        set_controls_visible(g_relay_program_controls, false);
        set_controls_visible(g_picture_controls, false);
        for (const auto& item : g_contact_buttons) {
            ShowWindow(item.hwnd, SW_HIDE);
        }
        for (HWND scrollbar : g_lane_scrollbars) {
            if (scrollbar) {
                ShowWindow(scrollbar, SW_HIDE);
            }
        }
        set_controls_visible(g_mail_controls, true);
        refresh_mail_view();
        SetFocus(g_mail_to);
    }

    void show_files_view()
    {
        for (HWND link : g_mail_object_links) {
            DestroyWindow(link);
        }
        g_mail_object_links.clear();

        g_chat_visible = false;
        g_service_visible = false;
        g_mail_visible = false;
        g_files_visible = true;
        g_programs_visible = false;
        g_picture_visible = false;
        g_program_execution = ProgramExecution::None;
        set_controls_visible(g_main_controls, false);
        set_controls_visible(g_chat_controls, false);
        set_controls_visible(g_service_controls, false);
        set_controls_visible(g_mail_controls, false);
        set_controls_visible(g_programs_controls, false);
        set_controls_visible(g_ble_program_controls, false);
        set_controls_visible(g_lan_program_controls, false);
        set_controls_visible(g_relay_program_controls, false);
        set_controls_visible(g_picture_controls, false);
        for (const auto& item : g_contact_buttons) {
            ShowWindow(item.hwnd, SW_HIDE);
        }
        for (const auto& item : g_mail_contact_buttons) {
            ShowWindow(item.hwnd, SW_HIDE);
        }
        for (HWND scrollbar : g_lane_scrollbars) {
            if (scrollbar) {
                ShowWindow(scrollbar, SW_HIDE);
            }
        }
        set_controls_visible(g_files_controls, true);
        refresh_files_view();
        SetFocus(g_files_list);
    }

    void show_programs_view()
    {
        g_chat_visible = false;
        g_service_visible = false;
        g_mail_visible = false;
        g_files_visible = false;
        g_programs_visible = true;
        g_picture_visible = false;
        g_program_execution = ProgramExecution::None;
        set_controls_visible(g_main_controls, false);
        set_controls_visible(g_chat_controls, false);
        set_controls_visible(g_service_controls, false);
        set_controls_visible(g_mail_controls, false);
        set_controls_visible(g_files_controls, false);
        set_controls_visible(g_ble_program_controls, false);
        set_controls_visible(g_lan_program_controls, false);
        set_controls_visible(g_relay_program_controls, false);
        set_controls_visible(g_picture_controls, false);
        for (const auto& item : g_relay_contact_buttons) ShowWindow(item.hwnd, SW_HIDE);
        set_controls_visible(g_programs_controls, true);
    }

    void show_program_execution(ProgramExecution execution)
    {
        show_programs_view();
        g_program_execution = execution;
        set_controls_visible(g_programs_controls, false);
        set_controls_visible(g_ble_program_controls, execution == ProgramExecution::BluetoothBeacon);
        set_controls_visible(g_lan_program_controls, execution == ProgramExecution::LanBeacon);
        set_controls_visible(g_relay_program_controls, execution == ProgramExecution::Relay);
        refresh_service_status();
        if (execution == ProgramExecution::Relay) {
            refresh_relay_program();
            render_relay_contacts();
        }
    }

    void toggle_bluetooth_seed()
    {
        BluetoothSeedStatus status = g_controller.bluetoothSeedStatus();

        if (status.broadcasting) {
            g_controller.stopBluetoothSeedBeacon();
            write_node_log("GUI_BT_SEED", "stop");
        }
        else {
            if (!g_controller.isRunning()) {
                g_controller.startNode(false, true);
            }

            if (g_controller.startBluetoothSeedBeacon()) {
                write_node_log("GUI_BT_SEED", "start");
            }
            else {
                BluetoothSeedStatus updated = g_controller.bluetoothSeedStatus();
                write_node_log("GUI_BT_SEED", updated.state.empty() ? "error" : updated.state);
            }
        }

        update_status();
        refresh_service_status();
    }

    void toggle_lan_seed()
    {
        LanSeedStatus status = g_controller.lanSeedStatus();

        if (status.broadcasting) {
            g_controller.stopLanSeedBeacon();
            write_node_log("GUI_LAN_SEED", "stop");
        }
        else {
            if (!g_controller.isRunning()) {
                g_controller.startNode(false, true);
            }

            if (g_controller.startLanSeedBeacon()) {
                write_node_log("GUI_LAN_SEED", "start");
            }
            else {
                LanSeedStatus updated = g_controller.lanSeedStatus();
                write_node_log("GUI_LAN_SEED", updated.last_error.empty() ? "error" : updated.last_error);
            }
        }

        update_status();
        refresh_service_status();
    }

    bool send_chat_from_text()
    {
        std::string command_line = trim(to_utf8(get_window_text(g_chat_input)));

        if (command_line.empty()) {
            return false;
        }

        std::stringstream ss(command_line);
        std::string command;
        std::string to;
        ss >> command >> to;

        std::string message;
        std::getline(ss, message);
        message = trim(message);

        if (command != "send" || to.empty() || message.empty()) {
            write_node_log("GUI_CHAT_SEND", "bad_command");
            refresh_chat_messages();
            return false;
        }

        if (g_controller.sendChat(to, message)) {
            write_node_log("GUI_CHAT_SEND", to + " " + message);
            SetWindowTextW(g_chat_input, L"");
            refresh_chat_messages();
            return true;
        }

        write_node_log("GUI_CHAT_SEND", "failed " + to);
        refresh_chat_messages();
        return false;
    }

    void execute_command()
    {
        std::string command_line = trim(to_utf8(get_window_text(g_command)));

        if (command_line.empty()) {
            return;
        }

        SetWindowTextW(g_command, L"");

        std::stringstream ss(command_line);
        std::string command;
        ss >> command;

        write_node_log("GUI_COMMAND", command_line);

        if (command == "start") {
            if (g_controller.startNode(false, true)) {
                std::string seed_url = g_controller.seedUrl();
                write_node_log("GUI_NODE_START", seed_url.empty() ? "ok seed_url_empty" : "ok " + seed_url);
            }
            else {
                write_node_log("GUI_NODE_START", "failed");
            }
        }
        else if (command == "stop" || command == "exit" || command == "quit") {
            restore_browser_proxy_settings();
            g_controller.stopNode();
            write_node_log("GUI_NODE_STOP", command);
        }
        else if (command == "seed") {
            if (g_controller.startSeedHttp()) {
                write_node_log("GUI_SEED_HTTP", g_controller.seedUrl());
            }
            else {
                write_node_log("GUI_SEED_HTTP", "failed");
            }
        }
        else if (command == "bluetooth-seed") {
            std::string mode;
            ss >> mode;

            if (mode == "on" || mode == "start") {
                if (g_controller.startBluetoothSeedBeacon()) {
                    write_node_log("GUI_BT_SEED", "start");
                }
                else {
                    BluetoothSeedStatus bt = g_controller.bluetoothSeedStatus();
                    write_node_log("GUI_BT_SEED", bt.state.empty() ? "error" : bt.state);
                }
            }
            else if (mode == "off" || mode == "stop") {
                g_controller.stopBluetoothSeedBeacon();
                write_node_log("GUI_BT_SEED", "stop");
            }
            else {
                BluetoothSeedStatus bt = g_controller.bluetoothSeedStatus();
                write_node_log(
                    "GUI_BT_SEED",
                    (bt.state.empty() ? "unavailable" : bt.state) +
                    " sent=" + std::to_string(bt.cards_sent) +
                    " nearby=" + std::to_string(bt.nearby_devices));
            }
        }
        else if (command == "lan-seed") {
            std::string mode;
            ss >> mode;

            if (mode == "on" || mode == "start") {
                if (g_controller.startLanSeedBeacon()) {
                    write_node_log("GUI_LAN_SEED", "start");
                }
                else {
                    LanSeedStatus lan = g_controller.lanSeedStatus();
                    write_node_log("GUI_LAN_SEED", lan.last_error.empty() ? "error" : lan.last_error);
                }
            }
            else if (mode == "off" || mode == "stop") {
                g_controller.stopLanSeedBeacon();
                write_node_log("GUI_LAN_SEED", "stop");
            }
            else {
                LanSeedStatus lan = g_controller.lanSeedStatus();
                write_node_log(
                    "GUI_LAN_SEED",
                    (lan.state.empty() ? "stopped" : lan.state) +
                    " sent=" + std::to_string(lan.broadcasts_sent) +
                    " received=" + std::to_string(lan.cards_received) +
                    " nearby=" + std::to_string(lan.nearby_devices));
            }
        }
        else if (command == "bootstrap") {
            int seconds = 300;
            ss >> seconds;

            if (g_controller.startBootstrap(seconds)) {
                write_node_log("GUI_BOOTSTRAP", std::to_string(seconds));
            }
            else {
                write_node_log("GUI_BOOTSTRAP", "failed");
            }
        }
        else if (command == "send") {
            std::string to;
            ss >> to;
            std::string message;
            std::getline(ss, message);
            message = trim(message);

            if (!to.empty() && !message.empty() && g_controller.sendChat(to, message)) {
                write_node_log("GUI_CHAT_SEND", to + " " + message);
            }
            else {
                write_node_log("GUI_CHAT_SEND", "failed");
            }
        }
        else if (command == "mail") {
            std::string mode;
            ss >> mode;

            if (mode == "status") {
                std::string detail;
                const std::vector<std::string> folders = {
                    "inbox",
                    "outbox",
                    "sent",
                    "receipts",
                    "relay"
                };

                for (const std::string& folder : folders) {
                    if (!detail.empty()) {
                        detail += " ";
                    }
                    detail += folder;
                    detail += "=";
                    detail += std::to_string(g_controller.list_mail(folder).size());
                }
                write_node_log("GUI_MAIL_STATUS", detail);
            }
            else if (mode == "inbox" ||
                mode == "outbox" ||
                mode == "sent" ||
                mode == "receipts" ||
                mode == "relay")
            {
                g_mail_folder = mode;
                write_node_log("GUI_MAIL_LIST", mode + "=" + std::to_string(g_controller.list_mail(mode).size()));
                if (g_mail_visible) {
                    refresh_mail_view();
                }
            }
            else if (mode == "read") {
                std::string id;
                ss >> id;
                MailReadResult mail = g_controller.read_mail(id);
                write_node_log("GUI_MAIL_READ", mail.found ? id : "not_found");
            }
            else if (mode == "retry") {
                std::string id;
                ss >> id;

                if (id.empty()) {
                    write_node_log("GUI_MAIL_RETRY_ALL", std::to_string(g_controller.retry_all_mail()));
                }
                else {
                    write_node_log("GUI_MAIL_RETRY", g_controller.retry_mail(id) ? id : "skipped " + id);
                }
            }
            else if (mode == "delete") {
                std::string id;
                ss >> id;
                write_node_log("GUI_MAIL_DELETE", g_controller.delete_mail(id) ? id : "failed " + id);
            }
            else {
                std::string message;
                std::getline(ss, message);
                message = trim(message);

                if (!mode.empty() && !message.empty() && g_controller.send_mail(mode, message, {})) {
                    write_node_log("GUI_MAIL_SEND", mode);
                }
                else {
                    write_node_log("GUI_MAIL_SEND", "failed");
                }
            }
        }
        else if (command == "peers") {
            write_node_log("GUI_PEERS", std::to_string(g_controller.peers().size()));
        }
        else if (command == "routes") {
            NodeRouteStatus route_status = g_controller.routes();
            std::string detail =
                "bootstrap=" + std::to_string(route_status.bootstrap_routes) +
                " hard=" + std::to_string(route_status.hard_routes) +
                " soft=" + std::to_string(route_status.soft_routes) +
                " runtime=" + std::to_string(route_status.runtime_routes);
            write_node_log("GUI_ROUTES", detail);
        }
        else if (command == "status") {
            NodeStatus status = g_controller.getStatus();
            write_node_log("GUI_STATUS", status.running ? "running" : "stopped");
        }
        else {
            write_node_log("GUI_COMMAND_UNKNOWN", command);
        }

        update_status();
        refresh_log();
        if (g_chat_visible) {
            refresh_route_rows();
            refresh_chat_messages();
        }
        if (g_service_visible) {
            refresh_service_status();
        }
        if (g_mail_visible) {
            refresh_mail_view();
        }
    }

    HWND main_label(HWND parent, const wchar_t* text, int x, int y)
    {
        HWND hwnd = create_label(parent, text, x, y);
        add_main(hwnd);
        return hwnd;
    }

    HWND main_value(HWND parent, int id, int x, int y, int width)
    {
        HWND hwnd = create_value(parent, id, x, y, width);
        add_main(hwnd);
        return hwnd;
    }

    HWND main_button(HWND parent, int id, const wchar_t* text, int x, int y, int width = 120, int height = 32)
    {
        HWND hwnd = create_button_sized(parent, id, text, x, y, width, height);
        add_main(hwnd);
        return hwnd;
    }

    HWND chat_label(HWND parent, const wchar_t* text, int x, int y)
    {
        HWND hwnd = create_label(parent, text, x, y);
        add_chat(hwnd);
        return hwnd;
    }

    HWND chat_value(HWND parent, int id, int x, int y, int width)
    {
        HWND hwnd = create_value(parent, id, x, y, width);
        add_chat(hwnd);
        return hwnd;
    }

    HWND chat_button(HWND parent, int id, const wchar_t* text, int x, int y, int width = 120, int height = 32)
    {
        HWND hwnd = create_button_sized(parent, id, text, x, y, width, height);
        add_chat(hwnd);
        return hwnd;
    }

    HWND service_label(HWND parent, const wchar_t* text, int x, int y)
    {
        HWND hwnd = create_label(parent, text, x, y);
        add_service(hwnd);
        return hwnd;
    }

    HWND service_value(HWND parent, int id, int x, int y, int width)
    {
        HWND hwnd = create_value(parent, id, x, y, width);
        add_service(hwnd);
        return hwnd;
    }

    HWND service_button(HWND parent, int id, const wchar_t* text, int x, int y, int width = 120, int height = 32)
    {
        HWND hwnd = create_button_sized(parent, id, text, x, y, width, height);
        add_service(hwnd);
        return hwnd;
    }

    HWND picture_label(HWND parent, const wchar_t* text, int x, int y, int width = 280)
    {
        HWND hwnd = create_label(parent, text, x, y);
        SetWindowPos(hwnd, nullptr, x, y, width, 22, SWP_NOZORDER);
        add_picture(hwnd);
        return hwnd;
    }

    HWND picture_button(HWND parent, int id, const wchar_t* text, int x, int y, int width = 140, int height = 32)
    {
        HWND hwnd = create_button_sized(parent, id, text, x, y, width, height);
        add_picture(hwnd);
        return hwnd;
    }

    HWND mail_label(HWND parent, const wchar_t* text, int x, int y)
    {
        HWND hwnd = create_label(parent, text, x, y);
        add_mail(hwnd);
        return hwnd;
    }

    HWND mail_button(HWND parent, int id, const wchar_t* text, int x, int y, int width = 100, int height = 30)
    {
        HWND hwnd = create_button_sized(parent, id, text, x, y, width, height);
        add_mail(hwnd);
        return hwnd;
    }

    HWND files_label(HWND parent, const wchar_t* text, int x, int y)
    {
        HWND hwnd = create_label(parent, text, x, y);
        add_files(hwnd);
        return hwnd;
    }

    HWND files_button(HWND parent, int id, const wchar_t* text, int x, int y, int width = 100, int height = 30)
    {
        HWND hwnd = create_button_sized(parent, id, text, x, y, width, height);
        add_files(hwnd);
        return hwnd;
    }

    HWND programs_label(HWND parent, const wchar_t* text, int x, int y, int width = 600)
    {
        HWND hwnd = create_label(parent, text, x, y);
        SetWindowPos(hwnd, nullptr, x, y, width, 22, SWP_NOZORDER);
        add_programs(hwnd);
        return hwnd;
    }

    HWND programs_button(HWND parent, int id, const wchar_t* text, int x, int y, int width = 120, int height = 32)
    {
        HWND hwnd = create_button_sized(parent, id, text, x, y, width, height);
        add_programs(hwnd);
        return hwnd;
    }

    HWND ble_program_label(HWND parent, const wchar_t* text, int x, int y, int width = 600)
    {
        HWND hwnd = create_label(parent, text, x, y);
        SetWindowPos(hwnd, nullptr, x, y, width, 22, SWP_NOZORDER);
        add_ble_program(hwnd);
        return hwnd;
    }

    HWND ble_program_value(HWND parent, int id, int x, int y, int width)
    {
        HWND hwnd = create_value(parent, id, x, y, width);
        add_ble_program(hwnd);
        return hwnd;
    }

    HWND ble_program_button(HWND parent, int id, const wchar_t* text, int x, int y, int width = 120, int height = 32)
    {
        HWND hwnd = create_button_sized(parent, id, text, x, y, width, height);
        add_ble_program(hwnd);
        return hwnd;
    }

    HWND lan_program_label(HWND parent, const wchar_t* text, int x, int y, int width = 600)
    {
        HWND hwnd = create_label(parent, text, x, y);
        SetWindowPos(hwnd, nullptr, x, y, width, 22, SWP_NOZORDER);
        add_lan_program(hwnd);
        return hwnd;
    }

    HWND lan_program_value(HWND parent, int id, int x, int y, int width)
    {
        HWND hwnd = create_value(parent, id, x, y, width);
        add_lan_program(hwnd);
        return hwnd;
    }

    HWND lan_program_button(HWND parent, int id, const wchar_t* text, int x, int y, int width = 120, int height = 32)
    {
        HWND hwnd = create_button_sized(parent, id, text, x, y, width, height);
        add_lan_program(hwnd);
        return hwnd;
    }

    void create_main_controls(HWND hwnd)
    {
        main_label(hwnd, L"Status:", 20, 20);
        g_status = main_value(hwnd, IDC_STATUS, 160, 18, 285);

        main_label(hwnd, L"NodeID:", 20, 55);
        g_node_id = main_button(hwnd, IDC_COPY_NODE_ID, L"-", 160, 48, 405, 32);

        main_label(hwnd, L"Port:", 20, 90);
        g_port = main_value(hwnd, IDC_PORT, 160, 88, 285);

        main_label(hwnd, L"Bootstrap:", 20, 125);
        g_bootstrap = main_value(hwnd, IDC_BOOTSTRAP, 160, 123, 285);

        main_label(hwnd, L"Seed URL:", 20, 160);
        g_seed_url = main_button(hwnd, IDC_COPY_SEED_URL, L"-", 160, 153, 405, 32);

        g_picture_preview = CreateWindowExW(
            WS_EX_CLIENTEDGE, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_BITMAP | SS_NOTIFY,
            470, 195, 96, 96, hwnd,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_PICTURE_PREVIEW)),
            GetModuleHandleW(nullptr), nullptr);
        add_main(g_picture_preview);

        g_start = main_button(hwnd, IDC_START, L"Start", 20, 205);
        g_stop = main_button(hwnd, IDC_STOP, L"Stop", 150, 205);

        main_button(hwnd, IDC_SERVICE, L"Service", 590, 18);
        main_button(hwnd, IDC_CHAT, L"Chat", 590, 58);
        main_button(hwnd, IDC_MAIL, L"Mail", 590, 98);
        main_button(hwnd, IDC_PROGRAMS, L"Programs", 590, 138);
        main_button(hwnd, IDC_FILES, L"Files", 590, 178);

        main_label(hwnd, L"Command:", 20, 255);
        g_command = CreateWindowExW(
            WS_EX_CLIENTEDGE,
            L"EDIT",
            L"",
            WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
            160,
            253,
            285,
            24,
            hwnd,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_COMMAND)),
            GetModuleHandleW(nullptr),
            nullptr);
        add_main(g_command);

        g_run_command = main_button(hwnd, IDC_RUN_COMMAND, L"Run", 590, 250);

        main_label(hwnd, L"Log output:", 20, 295);
        g_log = CreateWindowExW(
            WS_EX_CLIENTEDGE,
            L"EDIT",
            L"",
            WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
            20,
            320,
            730,
            260,
            hwnd,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_LOG)),
            GetModuleHandleW(nullptr),
            nullptr);
        add_main(g_log);
    }

    void create_chat_controls(HWND hwnd)
    {
        chat_button(hwnd, IDC_CHAT_BACK, L"Back", 650, 18, 100, 30);

        chat_label(hwnd, L"Bootstrap:", 20, 20);
        g_chat_bootstrap = chat_value(hwnd, IDC_ROUTE_BOOTSTRAP, 110, 18, 70);

        chat_label(hwnd, L"Hard:", 20, 55);
        g_chat_hard = chat_value(hwnd, IDC_ROUTE_HARD, 110, 53, 70);

        chat_label(hwnd, L"Soft:", 20, 90);
        g_chat_soft = chat_value(hwnd, IDC_ROUTE_SOFT, 110, 88, 70);

        chat_label(hwnd, L"Runtime:", 20, 125);
        g_chat_runtime = chat_value(hwnd, IDC_ROUTE_RUNTIME, 110, 123, 70);

        for (int i = 0; i < 4; ++i) {
            int y = 43 + i * 35;
            g_lane_scrollbars[static_cast<std::size_t>(i)] = CreateWindowExW(
                0,
                L"SCROLLBAR",
                L"",
                WS_CHILD | SBS_HORZ,
                195,
                y,
                555,
                12,
                hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_LANE_SCROLL_BASE + i)),
                GetModuleHandleW(nullptr),
                nullptr);
            add_chat(g_lane_scrollbars[static_cast<std::size_t>(i)]);
        }
        chat_label(hwnd, L"Messages:", 20, 170);
        g_chat_messages = CreateWindowExW(
            WS_EX_CLIENTEDGE,
            L"EDIT",
            L"",
            WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
            20,
            195,
            730,
            300,
            hwnd,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_CHAT_MESSAGES)),
            GetModuleHandleW(nullptr),
            nullptr);
        add_chat(g_chat_messages);

        g_chat_input = CreateWindowExW(
            WS_EX_CLIENTEDGE,
            L"EDIT",
            L"",
            WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
            20,
            515,
            600,
            26,
            hwnd,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_CHAT_INPUT)),
            GetModuleHandleW(nullptr),
            nullptr);
        add_chat(g_chat_input);

        chat_button(hwnd, IDC_CHAT_SEND, L"Send", 635, 512, 115, 32);
    }

    void create_service_controls(HWND hwnd)
    {
        service_button(hwnd, IDC_SERVICE_BACK, L"Back", 650, 18, 100, 30);
        service_label(hwnd, L"Service", 20, 20);
        service_label(hwnd, L"Node service controls", 20, 58);
        service_button(hwnd, IDC_SERVICE_PICTURE, L"Picture Identity", 20, 92, 220, 38);
    }

    void create_picture_controls(HWND hwnd)
    {
        picture_button(hwnd, IDC_PICTURE_BACK, L"Service", 650, 18, 100, 30);
        picture_label(hwnd, L"Picture Identity", 20, 20, 350);
        g_picture_image = CreateWindowExW(
            WS_EX_CLIENTEDGE, L"STATIC", L"", WS_CHILD | SS_BITMAP | SS_CENTERIMAGE,
            20, 58, 420, 420, hwnd,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_PICTURE_IMAGE)),
            GetModuleHandleW(nullptr), nullptr);
        add_picture(g_picture_image);
        picture_label(hwnd, L"Node ID:", 460, 70, 270);
        g_picture_node_id = CreateWindowExW(
            WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | ES_AUTOHSCROLL,
            460, 95, 290, 26, hwnd,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_PICTURE_NODE_ID)),
            GetModuleHandleW(nullptr), nullptr);
        add_picture(g_picture_node_id);
        picture_label(hwnd, L"Log size in bytes:", 460, 140, 270);
        g_picture_log_bytes = CreateWindowExW(
            WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | ES_AUTOHSCROLL | ES_NUMBER,
            460, 165, 290, 26, hwnd,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_PICTURE_LOG_BYTES)),
            GetModuleHandleW(nullptr), nullptr);
        add_picture(g_picture_log_bytes);
        picture_button(hwnd, IDC_PICTURE_RECREATE, L"Recreate my picture", 460, 215, 290, 38);
        picture_button(hwnd, IDC_PICTURE_SIMULATE, L"Simulate foreign picture", 460, 265, 290, 38);
        picture_label(hwnd, L"The emulator never changes your own picture.", 460, 320, 290);
        g_picture_status = CreateWindowExW(
            WS_EX_CLIENTEDGE, L"STATIC", L"-", WS_CHILD | SS_LEFT,
            460, 355, 290, 80, hwnd,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_PICTURE_STATUS)),
            GetModuleHandleW(nullptr), nullptr);
        add_picture(g_picture_status);
    }

    void create_program_controls(HWND hwnd)
    {
        programs_button(hwnd, IDC_PROGRAMS_BACK, L"Back", 650, 18, 100, 30);
        programs_label(hwnd, L"Programs", 20, 20);

        HWND ble_icon = create_program_icon(hwnd, IDC_PROGRAM_BLE, IDB_PROGRAM_BLE, 20, 65);
        add_programs(ble_icon);
        programs_button(hwnd, IDC_PROGRAM_BLE, L"Bluetooth Beacon", 120, 65, 250, 34);
        programs_label(hwnd, L"BLE Lighthouse", 120, 105);

        HWND lan_icon = create_program_icon(hwnd, IDC_PROGRAM_LAN, IDB_PROGRAM_LAN, 20, 180);
        add_programs(lan_icon);
        programs_button(hwnd, IDC_PROGRAM_LAN, L"Local Area Network Beacon", 120, 180, 300, 34);
        programs_label(hwnd, L"LAN Lighthouse", 120, 220);

        HWND relay_icon = create_program_icon(hwnd, IDC_PROGRAM_RELAY, IDB_PROGRAM_RELAY, 20, 295);
        add_programs(relay_icon);
        programs_button(hwnd, IDC_PROGRAM_RELAY, L"Relay / Tunnel", 120, 295, 250, 34);
        programs_label(hwnd, L"Visible consent corridors", 120, 335);
    }

    void create_ble_program_controls(HWND hwnd)
    {
        ble_program_button(hwnd, IDC_PROGRAM_BLE_BACK, L"Programs", 620, 18, 130, 30);
        ble_program_label(hwnd, L"Bluetooth Beacon", 20, 20);
        ble_program_label(hwnd, L"BLE Lighthouse", 20, 45);
        g_bt_toggle = ble_program_button(hwnd, IDC_BT_TOGGLE, L"Start Bluetooth Seed Beacon", 20, 75, 260, 34);
        ble_program_label(hwnd, L"Status:", 20, 130);
        g_bt_status = ble_program_value(hwnd, IDC_BT_STATUS, 160, 128, 285);
        ble_program_label(hwnd, L"Seed URL:", 20, 165);
        g_bt_seed_url = ble_program_value(hwnd, IDC_BT_SEED_URL, 160, 163, 590);
        ble_program_label(hwnd, L"Advertising:", 20, 200);
        g_bt_sent = ble_program_value(hwnd, IDC_BT_SENT, 160, 198, 120);
        ble_program_label(hwnd, L"Received:", 300, 200);
        g_bt_received = ble_program_value(hwnd, IDC_BT_RECEIVED, 400, 198, 80);
        ble_program_label(hwnd, L"Nearby:", 500, 200);
        g_bt_nearby = ble_program_value(hwnd, IDC_BT_NEARBY, 590, 198, 80);
        ble_program_label(hwnd, L"Last received:", 20, 235);
        g_bt_last = ble_program_value(hwnd, IDC_BT_LAST, 160, 233, 590);
        ble_program_label(hwnd, L"Adapter:", 20, 285);
        g_bt_adapter = ble_program_value(hwnd, IDC_BT_ADAPTER, 160, 283, 590);
        ble_program_label(hwnd, L"BLE:", 20, 320);
        g_bt_ble = ble_program_value(hwnd, IDC_BT_BLE, 160, 318, 160);
        ble_program_label(hwnd, L"Peripheral:", 300, 320);
        g_bt_peripheral = ble_program_value(hwnd, IDC_BT_PERIPHERAL, 400, 318, 160);
        ble_program_label(hwnd, L"Publisher:", 20, 355);
        g_bt_publisher = ble_program_value(hwnd, IDC_BT_PUBLISHER, 160, 353, 285);
        ble_program_label(hwnd, L"Error:", 20, 390);
        g_bt_error = ble_program_value(hwnd, IDC_BT_ERROR, 160, 388, 590);
    }

    void create_lan_program_controls(HWND hwnd)
    {
        lan_program_button(hwnd, IDC_PROGRAM_LAN_BACK, L"Programs", 620, 18, 130, 30);
        lan_program_label(hwnd, L"Local Area Network Beacon", 20, 20);
        lan_program_label(hwnd, L"LAN Lighthouse", 20, 45);
        g_lan_toggle = lan_program_button(hwnd, IDC_LAN_TOGGLE, L"Start LAN Seed Beacon", 20, 75, 260, 34);
        lan_program_label(hwnd, L"Status:", 20, 130);
        g_lan_status = lan_program_value(hwnd, IDC_LAN_STATUS, 160, 128, 285);
        lan_program_label(hwnd, L"Seed URL:", 20, 165);
        g_lan_seed_url = lan_program_value(hwnd, IDC_LAN_SEED_URL, 160, 163, 590);
        lan_program_label(hwnd, L"Broadcasts:", 20, 200);
        g_lan_sent = lan_program_value(hwnd, IDC_LAN_SENT, 160, 198, 120);
        lan_program_label(hwnd, L"Received:", 300, 200);
        g_lan_received = lan_program_value(hwnd, IDC_LAN_RECEIVED, 400, 198, 80);
        lan_program_label(hwnd, L"Nearby:", 500, 200);
        g_lan_nearby = lan_program_value(hwnd, IDC_LAN_NEARBY, 590, 198, 80);
        lan_program_label(hwnd, L"Last received:", 20, 235);
        g_lan_last = lan_program_value(hwnd, IDC_LAN_LAST, 160, 233, 590);
    }

    void render_relay_contacts()
    {
        for (const auto& item : g_relay_contact_buttons) DestroyWindow(item.hwnd);
        g_relay_contact_buttons.clear();
        std::unordered_map<std::string, ForwardingCapability> capabilities;
        for (const ForwardingCapability& cap : g_controller.forwardingCapabilities()) {
            capabilities[cap.peer_node_id] = cap;
        }

        int x = 270;
        for (const ContactButton& contact : collect_mail_contacts()) {
            if (x + 32 > 750 || g_relay_contact_buttons.size() >= 80) break;
            int id = IDC_RELAY_CONTACT_BASE + static_cast<int>(g_relay_contact_buttons.size());
            HWND button = CreateWindowExW(0, L"BUTTON", to_wide(contact.node_id.substr(0, 2)).c_str(),
                WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, x, 78, 30, 24, g_main_hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
            ContactButton copy = contact;
            auto cap_it = capabilities.find(copy.node_id);
            if (cap_it != capabilities.end()) {
                const ForwardingCapability& cap = cap_it->second;
                copy.online = copy.online || cap.online || cap.route_available;
                copy.active_gateway = cap.socks_available || cap.active_sessions > 0;
            }
            std::string tooltip = copy.node_id;
            if (copy.active_gateway) tooltip += " | active relay traffic";
            add_tooltip(button, tooltip);
            copy.hwnd = button;
            g_relay_contact_buttons.push_back(copy);
            x += 34;
        }
    }

    void refresh_relay_contact_activity()
    {
        std::unordered_map<std::string, ForwardingCapability> capabilities;
        for (const ForwardingCapability& cap : g_controller.forwardingCapabilities()) {
            capabilities[cap.peer_node_id] = cap;
        }

        for (ContactButton& contact : g_relay_contact_buttons) {
            bool active = false;
            auto it = capabilities.find(contact.node_id);
            if (it != capabilities.end()) {
                const ForwardingCapability& cap = it->second;
                contact.online = contact.online || cap.online || cap.route_available;
                active = cap.socks_available || cap.active_sessions > 0;
            }
            if (contact.active_gateway != active) {
                contact.active_gateway = active;
                InvalidateRect(contact.hwnd, nullptr, TRUE);
            }
        }
    }

    std::wstring forwarding_bool(bool value)
    {
        return value ? L"Y" : L"-";
    }

    std::wstring forwarding_row(const ForwardingCapability& cap)
    {
        std::wstring id = to_wide(cap.peer_node_id.substr(0, std::min<std::size_t>(12, cap.peer_node_id.size())));
        std::wstring row = id;
        if (cap.socks_available || cap.active_sessions > 0) row += L" *ACTIVE*";
        row += L" | on:" + forwarding_bool(cap.online);
        row += L" route:" + forwarding_bool(cap.route_available);
        row += L" use:" + forwarding_bool(cap.tunnel_out_approved);
        row += L" allow:" + forwarding_bool(cap.tunnel_in_approved);
        row += L" socks:";
        row += cap.socks_available ? std::to_wstring(cap.socks_port) : L"-";
        row += L" sess:" + std::to_wstring(cap.active_sessions);
        row += L" in/out:" + std::to_wstring(cap.bytes_in) + L"/" + std::to_wstring(cap.bytes_out);
        return row;
    }

    int selected_forwarding_index()
    {
        if (!g_relay_capabilities) return -1;
        int index = static_cast<int>(SendMessageW(g_relay_capabilities, LB_GETCURSEL, 0, 0));
        if (index < 0 || index >= static_cast<int>(g_forwarding_capabilities.size())) return -1;
        return index;
    }

    void select_relay_peer(const std::string& peer)
    {
        if (peer.empty()) return;
        SetWindowTextW(g_relay_peer, to_wide(peer).c_str());
    }

    void show_forwarding_details(const ForwardingCapability& cap)
    {
        std::wstring text;
        text += L"Forwarding peer: " + to_wide(cap.peer_node_id) + L"\r\n";
        text += L"online=" + forwarding_bool(cap.online) + L", route=" + forwarding_bool(cap.route_available) + L"\r\n";
        text += L"Use peer as relay=" + forwarding_bool(cap.tunnel_out_approved) + L"\r\n";
        text += L"Allow peer to use this node=" + forwarding_bool(cap.tunnel_in_approved) + L"\r\n";
        text += L"Peer exit approved=" + forwarding_bool(cap.exit_enabled_by_peer) + L", local exit enabled=" + forwarding_bool(cap.local_exit_enabled) + L"\r\n";
        text += L"SOCKS local=127.0.0.1:";
        text += cap.socks_available ? std::to_wstring(cap.socks_port) : L"-";
        text += L"\r\n";
        text += L"sessions=" + std::to_wstring(cap.active_sessions) +
            L", bytes_in=" + std::to_wstring(cap.bytes_in) +
            L", bytes_out=" + std::to_wstring(cap.bytes_out) + L"\r\n";
        text += L"latency_ms=placeholder, reputation=placeholder\r\n";
        set_edit_text_top(g_relay_tunnels, text);
    }

    void create_relay_program_controls(HWND hwnd)
    {
        HWND back = create_button_sized(hwnd, IDC_PROGRAM_RELAY_BACK, L"Programs", 620, 18, 130, 30);
        add_relay_program(back);
        HWND title = create_label(hwnd, L"Forwarding / Relay", 20, 20);
        add_relay_program(title);
        HWND note = create_label(hwnd, L"One approved SOCKS exit at a time. No multi-hop.", 20, 48);
        SetWindowPos(note, nullptr, 20, 48, 560, 22, SWP_NOZORDER);
        add_relay_program(note);
        g_relay_toggle = create_button_sized(hwnd, IDC_RELAY_TOGGLE, L"Start Relay", 20, 78, 130, 32);
        add_relay_program(g_relay_toggle);
        HWND ribbon_label = create_label(hwnd, L"Known nodes:", 170, 84);
        add_relay_program(ribbon_label);
        HWND peer_label = create_label(hwnd, L"Node ID:", 20, 124);
        add_relay_program(peer_label);
        g_relay_peer = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
            95, 122, 420, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_RELAY_PEER)), GetModuleHandleW(nullptr), nullptr);
        add_relay_program(g_relay_peer);
        HWND request = create_button_sized(hwnd, IDC_RELAY_REQUEST, L"Request tunnel", 525, 118, 130, 32); add_relay_program(request);
        HWND incoming = create_label(hwnd, L"Incoming requests — select one to inspect and decide:", 20, 155); add_relay_program(incoming);
        g_relay_requests = CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOTIFY,
            20, 178, 730, 70, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_RELAY_REQUESTS)), GetModuleHandleW(nullptr), nullptr);
        add_relay_program(g_relay_requests);
        HWND approve = create_button_sized(hwnd, IDC_RELAY_APPROVE, L"Approve", 20, 255, 86, 30); add_relay_program(approve);
        HWND allow = create_button_sized(hwnd, IDC_RELAY_ALLOW_PEER, L"Allow peer", 112, 255, 96, 30); add_relay_program(allow);
        HWND reject = create_button_sized(hwnd, IDC_RELAY_REJECT, L"Reject", 214, 255, 76, 30); add_relay_program(reject);
        HWND cancel = create_button_sized(hwnd, IDC_RELAY_CANCEL, L"Cancel", 296, 255, 76, 30); add_relay_program(cancel);
        HWND close = create_button_sized(hwnd, IDC_RELAY_CLOSE, L"Close", 378, 255, 70, 30); add_relay_program(close);
        HWND revoke = create_button_sized(hwnd, IDC_RELAY_REVOKE, L"Revoke", 454, 255, 80, 30); add_relay_program(revoke);
        HWND cap_label = create_label(hwnd, L"Forwarding capability table:", 20, 298); add_relay_program(cap_label);
        g_relay_capabilities = CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOTIFY | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS,
            20, 322, 730, 86, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_RELAY_CAPABILITIES)), GetModuleHandleW(nullptr), nullptr);
        add_relay_program(g_relay_capabilities);
        HWND use_socks = create_button_sized(hwnd, IDC_RELAY_SOCKS_USE, L"Start SOCKS", 20, 416, 115, 30); add_relay_program(use_socks);
        HWND stop_socks = create_button_sized(hwnd, IDC_RELAY_SOCKS_STOP, L"Stop using", 174, 416, 105, 30); add_relay_program(stop_socks);
        HWND auto_exit = create_button_sized(hwnd, IDC_RELAY_AUTO_EXIT, L"Auto exit", 288, 416, 96, 30); add_relay_program(auto_exit);
        HWND open_browser = create_button_sized(hwnd, IDC_RELAY_BROWSER_OPEN, L"Open browser", 393, 416, 115, 30); add_relay_program(open_browser);
        HWND details = create_button_sized(hwnd, IDC_RELAY_DETAILS, L"Details", 517, 416, 86, 30); add_relay_program(details);
        g_relay_browser_proxy = create_label(hwnd, L"System proxy: -", 615, 422);
        SetWindowPos(g_relay_browser_proxy, nullptr, 615, 422, 135, 22, SWP_NOZORDER);
        add_relay_program(g_relay_browser_proxy);
        HWND list_label = create_label(hwnd, L"Details / access history:", 20, 455); add_relay_program(list_label);
        g_relay_tunnels = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY,
            20, 480, 730, 72, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_RELAY_TUNNELS)), GetModuleHandleW(nullptr), nullptr);
        add_relay_program(g_relay_tunnels);
    }

    void refresh_relay_program()
    {
        if (!g_relay_tunnels) return;
        if (g_relay_toggle) SetWindowTextW(g_relay_toggle, g_controller.isRelayConsentRunning() ? L"Stop Relay" : L"Start Relay");
        if (g_relay_browser_proxy) SetWindowTextW(g_relay_browser_proxy, browser_proxy_status_text().c_str());
        std::wstring text;
        for (const RelayTunnelInfo& tunnel : g_controller.relayTunnels()) {
            text += to_wide(std::string(relay_direction_name(tunnel.direction)) + " | " + tunnel.peer_node_id + " | " + relay_tunnel_state_name(tunnel.state) + " | " + tunnel.relay_id);
            if (!tunnel.reason.empty()) text += L" | " + to_wide(tunnel.reason);
            text += L"\r\n";
        }
        if (text.empty()) text = L"No relay corridors. Select a known node and send an explicit request.";
        set_edit_text_top(g_relay_tunnels, text);

        if (g_relay_requests) {
            SendMessageW(g_relay_requests, LB_RESETCONTENT, 0, 0);
            for (const RelayTunnelInfo& tunnel : g_controller.relayTunnels()) {
                if (tunnel.direction != RelayDirection::AllowPeerToUseThisNode) continue;
                if (tunnel.state != RelayTunnelState::RequestReceived &&
                    tunnel.state != RelayTunnelState::TunnelApproved &&
                    tunnel.state != RelayTunnelState::TunnelActive) continue;
                std::string details = tunnel.peer_node_id + " | ";
                if (tunnel.state == RelayTunnelState::RequestReceived) {
                    details += "requesting transport access";
                }
                else if (tunnel.state == RelayTunnelState::TunnelApproved) {
                    details += "got permission";
                }
                else {
                    details += "active incoming corridor";
                }
                for (const Peer& peer : g_controller.peers()) {
                    if (peer.node_id == tunnel.peer_node_id) {
                        details += " | " + peer.ip + ":" + std::to_string(peer.port);
                        break;
                    }
                }
                SendMessageW(g_relay_requests, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(to_wide(details).c_str()));
            }
        }

        if (g_relay_capabilities) {
            const int old_index = selected_forwarding_index();
            g_forwarding_capabilities = g_controller.forwardingCapabilities();
            SendMessageW(g_relay_capabilities, LB_RESETCONTENT, 0, 0);
            for (const ForwardingCapability& cap : g_forwarding_capabilities) {
                SendMessageW(g_relay_capabilities, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(forwarding_row(cap).c_str()));
            }
            if (!g_forwarding_capabilities.empty()) {
                SendMessageW(g_relay_capabilities, LB_SETCURSEL,
                    old_index >= 0 && old_index < static_cast<int>(g_forwarding_capabilities.size()) ? old_index : 0, 0);
            }
        }
        refresh_relay_contact_activity();
    }

    void relay_action(int control_id)
    {
        const std::string peer = trim(to_utf8(get_window_text(g_relay_peer)));
        bool ok = false;
        if (control_id == IDC_RELAY_REQUEST) ok = g_controller.requestRelayTunnel(peer);
        else if (control_id == IDC_RELAY_APPROVE) ok = g_controller.approveRelayTunnel(peer);
        else if (control_id == IDC_RELAY_REJECT) ok = g_controller.rejectRelayTunnel(peer);
        else if (control_id == IDC_RELAY_CANCEL) ok = g_controller.cancelRelayTunnel(peer);
        else if (control_id == IDC_RELAY_CLOSE) ok = g_controller.closeRelayTunnel(peer);
        else if (control_id == IDC_RELAY_ALLOW_PEER) ok = g_controller.allowRelayPeer(peer);
        else if (control_id == IDC_RELAY_REVOKE) ok = g_controller.revokeRelayPermission(peer);
        else if (control_id == IDC_RELAY_SOCKS_USE) {
            ok = g_controller.useForwardingSocksExit(peer, 1080);
        }
        else if (control_id == IDC_RELAY_SOCKS_STOP) {
            g_controller.stopForwardingSocks();
            ok = true;
        }
        else if (control_id == IDC_RELAY_AUTO_EXIT) {
            std::string selected = g_controller.autoSelectForwardingExit();
            select_relay_peer(selected);
            ok = !selected.empty() && g_controller.useForwardingSocksExit(selected, 1080);
        }
        else if (control_id == IDC_RELAY_BROWSER_OPEN) {
            if (!peer.empty()) {
                g_controller.useForwardingSocksExit(peer, 1080);
            }
            ok = open_managed_proxy_browser();
        }
        else if (control_id == IDC_RELAY_DETAILS) {
            int index = selected_forwarding_index();
            if (index >= 0) {
                select_relay_peer(g_forwarding_capabilities[static_cast<std::size_t>(index)].peer_node_id);
                show_forwarding_details(g_forwarding_capabilities[static_cast<std::size_t>(index)]);
                ok = true;
            }
            write_node_log("GUI_RELAY", ok ? "details" : "details_failed");
            return;
        }
        write_node_log("GUI_RELAY", (ok ? "ok " : "failed ") + peer);
        refresh_relay_program();
    }

    void toggle_relay_program()
    {
        if (g_controller.isRelayConsentRunning()) {
            restore_browser_proxy_settings();
            g_controller.stopRelayConsent();
            write_node_log("GUI_RELAY", "stopped");
        } else if (g_controller.startRelayConsent()) {
            write_node_log("GUI_RELAY", "started");
        } else {
            write_node_log("GUI_RELAY", "start_failed_node_not_running");
        }
        refresh_relay_program();
    }

    void create_mail_controls(HWND hwnd)
    {
        mail_button(hwnd, IDC_MAIL_BACK, L"Back", 650, 18, 100, 30);

        mail_button(hwnd, IDC_MAIL_FOLDER_INBOX, L"Inbox", 20, 18, 90, 30);
        mail_button(hwnd, IDC_MAIL_FOLDER_OUTBOX, L"Outbox", 115, 18, 90, 30);
        mail_button(hwnd, IDC_MAIL_FOLDER_SENT, L"Sent", 210, 18, 90, 30);
        mail_button(hwnd, IDC_MAIL_FOLDER_RECEIPTS, L"Receipts", 305, 18, 100, 30);
        mail_button(hwnd, IDC_MAIL_FOLDER_RELAY, L"Relay", 410, 18, 90, 30);

        g_mail_list = CreateWindowExW(
            WS_EX_CLIENTEDGE,
            L"LISTBOX",
            L"",
            WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOTIFY,
            20,
            88,
            730,
            130,
            hwnd,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_MAIL_LIST)),
            GetModuleHandleW(nullptr),
            nullptr);
        add_mail(g_mail_list);

        mail_label(hwnd, L"View:", 20, 226);
        g_mail_view = CreateWindowExW(
            WS_EX_CLIENTEDGE,
            L"EDIT",
            L"",
            WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY,
            20,
            250,
            730,
            125,
            hwnd,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_MAIL_VIEW)),
            GetModuleHandleW(nullptr),
            nullptr);
        add_mail(g_mail_view);

        mail_label(hwnd, L"To:", 20, 392);
        g_mail_to = CreateWindowExW(
            WS_EX_CLIENTEDGE,
            L"EDIT",
            L"",
            WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
            70,
            390,
            300,
            24,
            hwnd,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_MAIL_TO)),
            GetModuleHandleW(nullptr),
            nullptr);
        add_mail(g_mail_to);

        mail_label(hwnd, L"Attach:", 390, 392);
        g_mail_attach = CreateWindowExW(
            WS_EX_CLIENTEDGE,
            L"EDIT",
            L"",
            WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
            455,
            390,
            215,
            24,
            hwnd,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_MAIL_ATTACH)),
            GetModuleHandleW(nullptr),
            nullptr);
        add_mail(g_mail_attach);
        mail_button(hwnd, IDC_MAIL_ATTACH_BROWSE, L"Browse", 680, 388, 70, 28);

        mail_label(hwnd, L"Link:", 20, 426);
        g_mail_link = CreateWindowExW(
            WS_EX_CLIENTEDGE,
            L"EDIT",
            L"",
            WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
            70,
            424,
            680,
            24,
            hwnd,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_MAIL_LINK)),
            GetModuleHandleW(nullptr),
            nullptr);
        add_mail(g_mail_link);

        mail_label(hwnd, L"Body:", 20, 462);
        g_mail_body = CreateWindowExW(
            WS_EX_CLIENTEDGE,
            L"EDIT",
            L"",
            WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL,
            70,
            460,
            445,
            72,
            hwnd,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_MAIL_BODY)),
            GetModuleHandleW(nullptr),
            nullptr);
        add_mail(g_mail_body);

        mail_button(hwnd, IDC_MAIL_NEW, L"New", 525, 460, 95, 32);
        mail_button(hwnd, IDC_MAIL_SEND, L"Send", 630, 460, 95, 32);
        mail_button(hwnd, IDC_MAIL_RETRY_ALL, L"Retry all", 20, 558, 105, 30);
        mail_button(hwnd, IDC_MAIL_RETRY_SELECTED, L"Retry selected", 135, 558, 130, 30);
        mail_button(hwnd, IDC_MAIL_REFRESH, L"Refresh", 275, 558, 100, 30);
        mail_button(hwnd, IDC_MAIL_DELETE, L"Delete", 385, 558, 100, 30);
    }

    void create_files_controls(HWND hwnd)
    {
        files_button(hwnd, IDC_FILES_BACK, L"Back", 650, 18, 100, 30);
        files_label(hwnd, L"Mail files:", 20, 22);

        g_files_list = CreateWindowExW(
            WS_EX_CLIENTEDGE,
            L"LISTBOX",
            L"",
            WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOTIFY,
            20,
            62,
            730,
            510,
            hwnd,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_FILES_LIST)),
            GetModuleHandleW(nullptr),
            nullptr);
        add_files(g_files_list);
    }

    void create_controls(HWND hwnd)
    {
        g_main_hwnd = hwnd;
        INITCOMMONCONTROLSEX icc{};
        icc.dwSize = sizeof(icc);
        icc.dwICC = ICC_WIN95_CLASSES | ICC_LINK_CLASS;
        InitCommonControlsEx(&icc);
        g_tooltip = CreateWindowExW(0, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
        create_main_controls(hwnd);
        create_chat_controls(hwnd);
        create_service_controls(hwnd);
        create_program_controls(hwnd);
        create_ble_program_controls(hwnd);
        create_lan_program_controls(hwnd);
        create_relay_program_controls(hwnd);
        create_mail_controls(hwnd);
        create_files_controls(hwnd);
        create_picture_controls(hwnd);

        update_status();
        write_node_log("GUI_START", "nodes_gui");
        refresh_own_picture_identity(false);
        refresh_log();
    }

    void handle_lane_scroll(HWND scrollbar, int request)
    {
        int lane = -1;
        for (int i = 0; i < 4; ++i) {
            if (g_lane_scrollbars[static_cast<std::size_t>(i)] == scrollbar) {
                lane = i;
                break;
            }
        }

        if (lane < 0) {
            return;
        }

        SCROLLINFO si{};
        si.cbSize = sizeof(si);
        si.fMask = SIF_ALL;
        GetScrollInfo(scrollbar, SB_CTL, &si);

        int pos = si.nPos;
        switch (LOWORD(request)) {
        case SB_LINELEFT: pos -= 36; break;
        case SB_LINERIGHT: pos += 36; break;
        case SB_PAGELEFT: pos -= 180; break;
        case SB_PAGERIGHT: pos += 180; break;
        case SB_THUMBTRACK: pos = si.nTrackPos; break;
        default: break;
        }

        pos = std::max(si.nMin, std::min(pos, si.nMax));
        g_lane_offsets[static_cast<std::size_t>(lane)] = pos;
        refresh_route_rows();
    }

    bool draw_contact_button(const DRAWITEMSTRUCT* item)
    {
        if (!item) {
            return false;
        }

        const std::vector<ContactButton>* contacts = nullptr;
        int index = -1;

        if (item->CtlID >= IDC_CONTACT_BASE && item->CtlID < IDC_CONTACT_LIMIT) {
            contacts = &g_contact_buttons;
            index = static_cast<int>(item->CtlID) - IDC_CONTACT_BASE;
        }
        else if (item->CtlID >= IDC_MAIL_CONTACT_BASE && item->CtlID < IDC_MAIL_CONTACT_LIMIT) {
            contacts = &g_mail_contact_buttons;
            index = static_cast<int>(item->CtlID) - IDC_MAIL_CONTACT_BASE;
        }
        else if (item->CtlID >= IDC_RELAY_CONTACT_BASE && item->CtlID < IDC_RELAY_CONTACT_LIMIT) {
            contacts = &g_relay_contact_buttons;
            index = static_cast<int>(item->CtlID) - IDC_RELAY_CONTACT_BASE;
        }
        else {
            return false;
        }

        if (!contacts || index < 0 || index >= static_cast<int>(contacts->size())) {
            return false;
        }

        const ContactButton& contact = (*contacts)[static_cast<std::size_t>(index)];
        HDC dc = item->hDC;
        RECT rc = item->rcItem;

        COLORREF fill = contact.active_gateway ? RGB(0, 190, 80) : (contact.online ? RGB(48, 150, 74) : RGB(205, 205, 205));
        COLORREF border = contact.active_gateway ? RGB(0, 95, 38) : (contact.online ? RGB(22, 105, 48) : RGB(130, 130, 130));
        COLORREF text = contact.online || contact.active_gateway ? RGB(255, 255, 255) : RGB(40, 40, 40);

        HBRUSH brush = CreateSolidBrush(fill);
        FillRect(dc, &rc, brush);
        DeleteObject(brush);

        HPEN pen = CreatePen(PS_SOLID, contact.active_gateway ? 3 : 1, border);
        HGDIOBJ old_pen = SelectObject(dc, pen);
        HGDIOBJ old_brush = SelectObject(dc, GetStockObject(HOLLOW_BRUSH));
        Rectangle(dc, rc.left, rc.top, rc.right, rc.bottom);
        SelectObject(dc, old_brush);
        SelectObject(dc, old_pen);
        DeleteObject(pen);

        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, text);

        std::wstring caption = to_wide(contact.node_id.substr(0, std::min<std::size_t>(2, contact.node_id.size())));
        DrawTextW(dc, caption.c_str(), -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        return true;
    }

    bool draw_forwarding_capability_row(const DRAWITEMSTRUCT* item)
    {
        if (!item || item->CtlID != IDC_RELAY_CAPABILITIES || item->itemID == static_cast<UINT>(-1)) {
            return false;
        }

        std::size_t index = static_cast<std::size_t>(item->itemID);
        if (index >= g_forwarding_capabilities.size()) return false;

        const ForwardingCapability& cap = g_forwarding_capabilities[index];
        const bool active = cap.socks_available || cap.active_sessions > 0;
        const bool selected = (item->itemState & ODS_SELECTED) != 0;

        COLORREF fill = selected ? RGB(0, 120, 215) : (active ? RGB(210, 255, 225) : RGB(255, 255, 255));
        COLORREF text = selected ? RGB(255, 255, 255) : RGB(20, 20, 20);

        HBRUSH brush = CreateSolidBrush(fill);
        FillRect(item->hDC, &item->rcItem, brush);
        DeleteObject(brush);

        SetBkMode(item->hDC, TRANSPARENT);
        SetTextColor(item->hDC, text);

        RECT text_rect = item->rcItem;
        text_rect.left += 4;
        std::wstring row = forwarding_row(cap);
        DrawTextW(item->hDC, row.c_str(), -1, &text_rect, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        if (active && !selected) {
            HPEN pen = CreatePen(PS_SOLID, 2, RGB(0, 150, 65));
            HGDIOBJ old_pen = SelectObject(item->hDC, pen);
            MoveToEx(item->hDC, item->rcItem.left, item->rcItem.bottom - 2, nullptr);
            LineTo(item->hDC, item->rcItem.right, item->rcItem.bottom - 2);
            SelectObject(item->hDC, old_pen);
            DeleteObject(pen);
        }

        return true;
    }

    void handle_contact_button(int control_id)
    {
        if (control_id >= IDC_MAIL_CONTACT_BASE &&
            control_id < IDC_MAIL_CONTACT_LIMIT)
        {
            int index = control_id - IDC_MAIL_CONTACT_BASE;

            if (index < 0 || index >= static_cast<int>(g_mail_contact_buttons.size())) {
                return;
            }

            SetWindowTextW(
                g_mail_to,
                to_wide(g_mail_contact_buttons[static_cast<std::size_t>(index)].node_id).c_str());
            SetFocus(g_mail_body);
            return;
        }

        if (control_id >= IDC_RELAY_CONTACT_BASE && control_id < IDC_RELAY_CONTACT_LIMIT) {
            int index = control_id - IDC_RELAY_CONTACT_BASE;
            if (index >= 0 && index < static_cast<int>(g_relay_contact_buttons.size())) {
                SetWindowTextW(g_relay_peer, to_wide(g_relay_contact_buttons[static_cast<std::size_t>(index)].node_id).c_str());
                SetFocus(g_relay_peer);
            }
            return;
        }

        int index = control_id - IDC_CONTACT_BASE;

        if (index < 0 || index >= static_cast<int>(g_contact_buttons.size())) {
            return;
        }

        std::string command = "send " + g_contact_buttons[static_cast<std::size_t>(index)].node_id + " ";
        SetWindowTextW(g_chat_input, to_wide(command).c_str());
        int length = GetWindowTextLengthW(g_chat_input);
        SendMessageW(g_chat_input, EM_SETSEL, length, length);
        SetFocus(g_chat_input);
    }
    LRESULT CALLBACK window_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
    {
        switch (msg) {
        case WM_CREATE:
            create_controls(hwnd);
            SetTimer(hwnd, STATUS_TIMER, 1000, nullptr);
            return 0;

        case WM_COMMAND:
            if (LOWORD(wparam) >= IDC_CONTACT_BASE && LOWORD(wparam) < IDC_CONTACT_LIMIT) {
                handle_contact_button(LOWORD(wparam));
                return 0;
            }
            if (LOWORD(wparam) >= IDC_MAIL_CONTACT_BASE && LOWORD(wparam) < IDC_MAIL_CONTACT_LIMIT) {
                handle_contact_button(LOWORD(wparam));
                return 0;
            }
            if (LOWORD(wparam) >= IDC_RELAY_CONTACT_BASE && LOWORD(wparam) < IDC_RELAY_CONTACT_LIMIT) {
                handle_contact_button(LOWORD(wparam));
                return 0;
            }

            switch (LOWORD(wparam)) {
            case IDC_START:
                write_node_log("GUI_NODE_START", "requested");
                if (g_controller.startNode(false, true)) {
                    std::string seed_url = g_controller.seedUrl();
                    write_node_log("GUI_NODE_START", seed_url.empty() ? "ok seed_url_empty" : "ok " + seed_url);
                }
                else {
                    write_node_log("GUI_NODE_START", "failed");
                }
                update_status();
                refresh_log();
                return 0;

            case IDC_STOP:
                write_node_log("GUI_NODE_STOP", "requested");
                restore_browser_proxy_settings();
                g_controller.stopNode();
                write_node_log("GUI_NODE_STOP", "ok");
                update_status();
                refresh_log();
                return 0;

            case IDC_RUN_COMMAND:
                execute_command();
                return 0;

            case IDC_COPY_NODE_ID:
                copy_to_clipboard(hwnd, get_window_text(g_node_id));
                refresh_log();
                return 0;

            case IDC_COPY_SEED_URL:
                copy_to_clipboard(hwnd, get_window_text(g_seed_url));
                refresh_log();
                return 0;

            case IDC_SERVICE:
                show_service_view();
                return 0;

            case IDC_PICTURE_PREVIEW:
            case IDC_SERVICE_PICTURE:
                show_picture_view();
                return 0;

            case IDC_CHAT:
                show_chat_view();
                return 0;

            case IDC_MAIL:
                show_mail_view();
                return 0;

            case IDC_CHAT_BACK:
                show_main_view();
                return 0;

            case IDC_SERVICE_BACK:
                show_main_view();
                return 0;

            case IDC_PICTURE_BACK:
                show_service_view();
                return 0;

            case IDC_PICTURE_RECREATE:
                refresh_own_picture_identity(true);
                return 0;

            case IDC_PICTURE_SIMULATE:
                simulate_picture_identity();
                return 0;

            case IDC_PROGRAMS_BACK:
                show_main_view();
                return 0;

            case IDC_PROGRAM_BLE:
                show_program_execution(ProgramExecution::BluetoothBeacon);
                return 0;

            case IDC_PROGRAM_LAN:
                show_program_execution(ProgramExecution::LanBeacon);
                return 0;

            case IDC_PROGRAM_RELAY:
                show_program_execution(ProgramExecution::Relay);
                return 0;

            case IDC_PROGRAM_BLE_BACK:
            case IDC_PROGRAM_LAN_BACK:
            case IDC_PROGRAM_RELAY_BACK:
                show_programs_view();
                return 0;

            case IDC_RELAY_REQUEST:
            case IDC_RELAY_APPROVE:
            case IDC_RELAY_REJECT:
            case IDC_RELAY_CANCEL:
            case IDC_RELAY_CLOSE:
            case IDC_RELAY_ALLOW_PEER:
            case IDC_RELAY_REVOKE:
            case IDC_RELAY_SOCKS_USE:
            case IDC_RELAY_SOCKS_STOP:
            case IDC_RELAY_AUTO_EXIT:
            case IDC_RELAY_BROWSER_OPEN:
            case IDC_RELAY_DETAILS:
                relay_action(LOWORD(wparam));
                return 0;

            case IDC_RELAY_TOGGLE:
                toggle_relay_program();
                return 0;

            case IDC_RELAY_REQUESTS:
                if (HIWORD(wparam) == LBN_SELCHANGE) {
                    int index = static_cast<int>(SendMessageW(g_relay_requests, LB_GETCURSEL, 0, 0));
                    wchar_t buffer[512]{};
                    if (index >= 0 && SendMessageW(g_relay_requests, LB_GETTEXT, index, reinterpret_cast<LPARAM>(buffer)) != LB_ERR) {
                        std::string value = to_utf8(buffer);
                        std::size_t divider = value.find(" | ");
                        SetWindowTextW(g_relay_peer, to_wide(value.substr(0, divider)).c_str());
                    }
                }
                return 0;

            case IDC_RELAY_CAPABILITIES:
                if (HIWORD(wparam) == LBN_SELCHANGE) {
                    int index = selected_forwarding_index();
                    if (index >= 0) {
                        const auto& cap = g_forwarding_capabilities[static_cast<std::size_t>(index)];
                        select_relay_peer(cap.peer_node_id);
                        show_forwarding_details(cap);
                    }
                }
                return 0;

            case IDC_MAIL_BACK:
                show_main_view();
                return 0;

            case IDC_FILES_BACK:
                show_main_view();
                return 0;

            case IDC_MAIL_FOLDER_INBOX:
                g_mail_folder = "inbox";
                refresh_mail_view();
                return 0;

            case IDC_MAIL_FOLDER_OUTBOX:
                g_mail_folder = "outbox";
                refresh_mail_view();
                return 0;

            case IDC_MAIL_FOLDER_SENT:
                g_mail_folder = "sent";
                refresh_mail_view();
                return 0;

            case IDC_MAIL_FOLDER_RECEIPTS:
                g_mail_folder = "receipts";
                refresh_mail_view();
                return 0;

            case IDC_MAIL_FOLDER_RELAY:
                g_mail_folder = "relay";
                refresh_mail_view();
                return 0;

            case IDC_MAIL_LIST:
                if (HIWORD(wparam) == LBN_SELCHANGE) {
                    show_mail_item(selected_mail_index());
                }
                return 0;

            case IDC_MAIL_NEW:
                SetWindowTextW(g_mail_to, L"");
                SetWindowTextW(g_mail_body, L"");
                SetWindowTextW(g_mail_attach, L"");
                SetWindowTextW(g_mail_link, L"");
                SetFocus(g_mail_to);
                return 0;

            case IDC_MAIL_ATTACH_BROWSE:
                browse_mail_attachment();
                return 0;

            case IDC_MAIL_SEND:
                send_mail_from_fields();
                return 0;

            case IDC_MAIL_RETRY_ALL:
                g_controller.retry_all_mail();
                refresh_mail_view();
                return 0;

            case IDC_MAIL_RETRY_SELECTED:
                retry_selected_mail();
                return 0;

            case IDC_MAIL_REFRESH:
                refresh_mail_view();
                return 0;

            case IDC_MAIL_DELETE:
                delete_selected_mail();
                return 0;

            case IDC_BT_TOGGLE:
                toggle_bluetooth_seed();
                return 0;

            case IDC_LAN_TOGGLE:
                toggle_lan_seed();
                return 0;

            case IDC_CHAT_SEND:
                send_chat_from_text();
                return 0;

            case IDC_PROGRAMS:
                show_programs_view();
                return 0;

            case IDC_FILES:
                show_files_view();
                return 0;

            case IDC_FILES_LIST:
                if (HIWORD(wparam) == LBN_DBLCLK) {
                    open_selected_file();
                }
                return 0;
            }
            break;

        case WM_TIMER:
            if (wparam == STATUS_TIMER) {
                update_status();

                if (g_chat_visible) {
                    refresh_route_rows();
                    refresh_chat_messages();
                }
                else if (g_service_visible) {
                    refresh_service_status();
                }
                else if (g_programs_visible && g_program_execution != ProgramExecution::None) {
                    refresh_service_status();
                    if (g_program_execution == ProgramExecution::Relay) refresh_relay_program();
                }
                else if (g_mail_visible) {
                    // Mail view is intentionally not auto-refreshed: it must not
                    // move the reader's scroll position while a long letter is open.
                }
                else if (g_files_visible) {
                }
                else if (g_picture_visible) {
                }
                else {
                    refresh_log();
                }

                return 0;
            }
            break;

        case WM_HSCROLL:
            handle_lane_scroll(reinterpret_cast<HWND>(lparam), static_cast<int>(LOWORD(wparam)));
            return 0;

        case WM_DRAWITEM:
            if (draw_forwarding_capability_row(reinterpret_cast<DRAWITEMSTRUCT*>(lparam))) {
                return TRUE;
            }
            if (draw_contact_button(reinterpret_cast<DRAWITEMSTRUCT*>(lparam))) {
                return TRUE;
            }
            break;
        case WM_NOTIFY:
        {
            NMHDR* header = reinterpret_cast<NMHDR*>(lparam);

            if (header &&
                header->idFrom >= IDC_MAIL_OBJECT_BASE &&
                header->idFrom < IDC_MAIL_OBJECT_LIMIT &&
                (header->code == NM_CLICK || header->code == NM_RETURN))
            {
                NMLINK* link = reinterpret_cast<NMLINK*>(lparam);
                ShellExecuteW(
                    hwnd,
                    L"open",
                    link->item.szUrl,
                    nullptr,
                    nullptr,
                    SW_SHOWNORMAL);
                return TRUE;
            }

            break;
        }
        case WM_DESTROY:
            KillTimer(hwnd, STATUS_TIMER);
            for (HBITMAP bitmap : g_program_bitmaps) {
                DeleteObject(bitmap);
            }
            g_program_bitmaps.clear();
            if (g_picture_preview_bitmap) DeleteObject(g_picture_preview_bitmap);
            if (g_picture_large_bitmap) DeleteObject(g_picture_large_bitmap);
            g_picture_preview_bitmap = nullptr;
            g_picture_large_bitmap = nullptr;
            write_node_log("GUI_EXIT", "nodes_gui");
            restore_browser_proxy_settings();
            g_controller.stopNode();
            PostQuitMessage(0);
            return 0;
        }

        return DefWindowProcW(hwnd, msg, wparam, lparam);
    }
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show_cmd)
{
    Gdiplus::GdiplusStartupInput gdiplus_input;
    ULONG_PTR gdiplus_token = 0;
    if (Gdiplus::GdiplusStartup(&gdiplus_token, &gdiplus_input, nullptr) != Gdiplus::Ok) {
        return 1;
    }

    const wchar_t class_name[] = L"NodesGuiWindow";

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = window_proc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    wc.lpszClassName = class_name;

    if (!RegisterClassExW(&wc)) {
        Gdiplus::GdiplusShutdown(gdiplus_token);
        return 1;
    }

    HWND hwnd = CreateWindowExW(
        0,
        class_name,
        L"2P2 Node GUI",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        790,
        645,
        nullptr,
        nullptr,
        instance,
        nullptr);

    if (!hwnd) {
        Gdiplus::GdiplusShutdown(gdiplus_token);
        return 1;
    }

    ShowWindow(hwnd, show_cmd);
    UpdateWindow(hwnd);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.hwnd == g_chat_input && msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN) {
            send_chat_from_text();
            continue;
        }

        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    Gdiplus::GdiplusShutdown(gdiplus_token);
    return static_cast<int>(msg.wParam);
}
