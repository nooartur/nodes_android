#include "bluetooth_seed.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>
#include <unordered_set>

#include "identity.h"

#ifdef _WIN32
#include <winrt/Windows.Devices.Bluetooth.h>
#include <winrt/Windows.Devices.Bluetooth.Advertisement.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/base.h>
#pragma comment(lib, "windowsapp")

using namespace winrt;
using namespace winrt::Windows::Devices::Bluetooth::Advertisement;
using namespace winrt::Windows::Storage::Streams;
#endif

namespace
{
    std::mutex g_mutex;
    std::condition_variable g_started;
    std::thread g_worker;
    std::atomic<bool> g_stop_requested{ false };
    BluetoothSeedStatus g_status;
    std::unordered_set<std::string> g_seen_cards;

    // 0xFFFF is the Bluetooth SIG test/private company identifier.  It makes
    // the payload easy to find with nRF Connect or BLE Scanner while 2P2 does
    // not yet own a registered Company ID.
    constexpr uint16_t kCompanyId = 0xFFFF;
    constexpr std::size_t kMaxLegacyManufacturerPayload = 29;

    uint64_t unix_time_now()
    {
        return static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::system_clock::now().time_since_epoch()).count());
    }

    void bluetooth_log(const std::string& action, const std::string& detail)
    {
        write_project_log(action, detail);
    }

    bool platform_ble_advertising_available()
    {
        BluetoothSeedDiagnostics diag = get_bluetooth_seed_diagnostics();
        return diag.adapter_found &&
            diag.low_energy_supported &&
            diag.peripheral_role_supported;
    }

#ifdef _WIN32
    std::string narrow_winrt_string(const winrt::hstring& value)
    {
        return winrt::to_string(value);
    }

    std::string publisher_status_to_string(
        winrt::Windows::Devices::Bluetooth::Advertisement::BluetoothLEAdvertisementPublisherStatus status)
    {
        using winrt::Windows::Devices::Bluetooth::Advertisement::BluetoothLEAdvertisementPublisherStatus;

        switch (status) {
        case BluetoothLEAdvertisementPublisherStatus::Created:
            return "created";
        case BluetoothLEAdvertisementPublisherStatus::Waiting:
            return "waiting";
        case BluetoothLEAdvertisementPublisherStatus::Started:
            return "started";
        case BluetoothLEAdvertisementPublisherStatus::Stopping:
            return "stopping";
        case BluetoothLEAdvertisementPublisherStatus::Stopped:
            return "stopped";
        case BluetoothLEAdvertisementPublisherStatus::Aborted:
            return "aborted";
        default:
            return "unknown";
        }
    }
#endif

    std::string make_advertisement_payload(const std::string& node_id)
    {
        // A legacy BLE advertisement has just 31 bytes total.  Manufacturer
        // data loses 2 bytes to Company ID, so a URL cannot be carried here.
        // The short ID is the discovery token; the full card remains local.
        return "2P2B1|" + node_id.substr(0, 12);
    }

#ifdef _WIN32
    void remember_received_card(const std::string& payload)
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (payload == g_status.broadcast_payload ||
            !g_seen_cards.insert(payload).second) {
            return;
        }

        ++g_status.cards_received;
        g_status.nearby_devices = static_cast<uint64_t>(g_seen_cards.size());
        g_status.last_received_card = payload;
        bluetooth_log("BT_SEED_RECV", payload);
    }

    void set_runtime_error(const std::string& error)
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_status.broadcasting = false;
        g_status.state = "error";
        g_status.last_error = error;
        g_started.notify_all();
    }

    void beacon_worker()
    {
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);

            BluetoothLEAdvertisement advertisement;
            BluetoothLEManufacturerData data;
            data.CompanyId(kCompanyId);

            std::string payload;
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                payload = g_status.broadcast_payload;
            }

            DataWriter writer;
            for (unsigned char byte : payload) {
                writer.WriteByte(byte);
            }
            data.Data(writer.DetachBuffer());
            advertisement.ManufacturerData().Append(data);

            BluetoothLEAdvertisementPublisher publisher(advertisement);
            auto publisher_token = publisher.StatusChanged([](
                BluetoothLEAdvertisementPublisher const&,
                BluetoothLEAdvertisementPublisherStatusChangedEventArgs const& args) {
                    std::lock_guard<std::mutex> lock(g_mutex);
                    const std::string status = publisher_status_to_string(args.Status());
                    g_status.broadcasting = args.Status() == BluetoothLEAdvertisementPublisherStatus::Started;
                    g_status.state = g_status.broadcasting ? "broadcasting" : status;
                    if (g_status.broadcasting && g_status.cards_sent == 0) {
                        // StatusChanged is normally delivered after Start(), so
                        // this is the reliable moment to mark the card active.
                        ++g_status.cards_sent;
                        bluetooth_log("BT_SEED_START", g_status.card);
                    }
                    if (args.Status() == BluetoothLEAdvertisementPublisherStatus::Aborted) {
                        g_status.last_error = "publisher_aborted error=" + std::to_string(static_cast<int>(args.Error()));
                    }
                    g_started.notify_all();
                });

            BluetoothLEAdvertisementWatcher watcher;
            auto watcher_token = watcher.Received([](
                BluetoothLEAdvertisementWatcher const&,
                BluetoothLEAdvertisementReceivedEventArgs const& args) {
                    try {
                        for (const auto& manufacturer : args.Advertisement().ManufacturerData()) {
                            if (manufacturer.CompanyId() != kCompanyId) {
                                continue;
                            }
                            DataReader reader = DataReader::FromBuffer(manufacturer.Data());
                            std::string payload;
                            payload.reserve(reader.UnconsumedBufferLength());
                            while (reader.UnconsumedBufferLength() != 0) {
                                payload.push_back(static_cast<char>(reader.ReadByte()));
                            }
                            if (payload.rfind("2P2B1|", 0) == 0) {
                                remember_received_card(payload);
                            }
                        }
                    }
                    catch (...) {
                        // A malformed frame must not stop the watcher.
                    }
                });

            publisher.Start();
            watcher.Start();
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                if (publisher.Status() == BluetoothLEAdvertisementPublisherStatus::Started) {
                    g_status.broadcasting = true;
                    g_status.state = "broadcasting";
                    if (g_status.cards_sent == 0) {
                        ++g_status.cards_sent; // Publisher accepted our card; this is not a reception acknowledgement.
                        bluetooth_log("BT_SEED_START", g_status.card);
                    }
                }
                else {
                    g_status.state = publisher_status_to_string(publisher.Status());
                }
                g_started.notify_all();
            }

            while (!g_stop_requested) {
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
            }

            watcher.Stop();
            publisher.Stop();
        }
        catch (const winrt::hresult_error& ex) {
            std::ostringstream error;
            error << "ble_runtime_error hresult=0x" << std::hex << static_cast<uint32_t>(ex.code());
            set_runtime_error(error.str());
        }
        catch (const std::exception& ex) {
            set_runtime_error(ex.what());
        }
    }
#else
    void beacon_worker() {}
#endif
}

std::string build_bluetooth_seed_card(
    const std::string& node_id,
    const std::string& seed_url)
{
    return "2P2|" + node_id + "|" + seed_url;
}

bool get_bluetooth_supported()
{
    return platform_ble_advertising_available();
}

bool start_bluetooth_seed_advertising(
    const std::string& seed_url)
{
    stop_bluetooth_seed_advertising();

    // Diagnostics briefly takes g_mutex while checking whether another
    // publisher is active. Run it before entering the state critical section;
    // calling it under g_mutex deadlocks the UI thread on Windows.
    const bool supported = get_bluetooth_supported();

    std::unique_lock<std::mutex> lock(g_mutex);

    g_status = BluetoothSeedStatus{};
    g_status.supported = supported;
    g_status.seed_url = seed_url;
    g_status.card = build_bluetooth_seed_card(
        read_identity_node_id(),
        seed_url);
    g_status.broadcast_payload = make_advertisement_payload(read_identity_node_id());

    if (seed_url.empty()) {
        g_status.state = "error";
        g_status.last_error = "seed_url_empty";
        bluetooth_log("BT_SEED_ERROR", g_status.last_error);
        return false;
    }

    if (!g_status.supported) {
        g_status.state = "unavailable";
        g_status.last_error = "ble_advertising_unavailable";
        bluetooth_log("BT_SEED_UNAVAILABLE", seed_url);
        return false;
    }

    if (g_status.broadcast_payload.size() > kMaxLegacyManufacturerPayload) {
        g_status.state = "error";
        g_status.last_error = "advertisement_payload_too_large";
        bluetooth_log("BT_SEED_ERROR", g_status.last_error);
        return false;
    }

    g_stop_requested = false;
    g_seen_cards.clear();
    g_status.state = "starting";
    g_worker = std::thread(beacon_worker);
    g_started.wait_for(lock, std::chrono::seconds(3), [] {
        return g_status.state != "starting";
    });
    return g_status.broadcasting;
}

void stop_bluetooth_seed_advertising()
{
    g_stop_requested = true;

    if (g_worker.joinable()) {
        g_worker.join();
    }

    std::lock_guard<std::mutex> lock(g_mutex);

    if (g_status.broadcasting) {
        bluetooth_log("BT_SEED_STOP", g_status.seed_url);
    }

    g_status.broadcasting = false;

    if (g_status.state == "broadcasting") {
        g_status.state = "stopped";
    }
}

BluetoothSeedStatus get_bluetooth_seed_status()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_status;
}

BluetoothSeedDiagnostics get_bluetooth_seed_diagnostics()
{
    BluetoothSeedDiagnostics diagnostics;

#ifdef _WIN32
    try {
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
        }
        catch (const winrt::hresult_error&) {
            // The caller thread may already have a COM apartment. WinRT calls below can still work.
        }

        auto adapter =
            winrt::Windows::Devices::Bluetooth::BluetoothAdapter::GetDefaultAsync().get();

        if (!adapter) {
            diagnostics.error = "adapter_not_found";
            return diagnostics;
        }

        diagnostics.adapter_found = true;
        diagnostics.adapter_id = narrow_winrt_string(adapter.DeviceId());
        diagnostics.low_energy_supported = adapter.IsLowEnergySupported();
        diagnostics.peripheral_role_supported = adapter.IsPeripheralRoleSupported();
        diagnostics.central_role_supported = adapter.IsCentralRoleSupported();

        // The service page refreshes diagnostics periodically.  Do not create
        // a second publisher while the beacon owns the adapter: some drivers
        // allow only one advertising session and would interrupt the beacon.
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            if (g_status.broadcasting) {
                diagnostics.publisher_start_ok = true;
                diagnostics.publisher_status = g_status.state;
                return diagnostics;
            }
        }

        // Some Windows BLE drivers reject a publisher with an entirely empty
        // advertisement as E_INVALIDARG/0x8007000d. Use the same valid private
        // manufacturer section as the real beacon for this capability probe.
        BluetoothLEAdvertisement diagnostic_advertisement;
        BluetoothLEManufacturerData diagnostic_data;
        diagnostic_data.CompanyId(kCompanyId);
        DataWriter diagnostic_writer;
        for (unsigned char byte : std::string("2P2D")) {
            diagnostic_writer.WriteByte(byte);
        }
        diagnostic_data.Data(diagnostic_writer.DetachBuffer());
        diagnostic_advertisement.ManufacturerData().Append(diagnostic_data);
        BluetoothLEAdvertisementPublisher publisher(diagnostic_advertisement);
        diagnostics.publisher_status = publisher_status_to_string(publisher.Status());

        try {
            publisher.Start();
            diagnostics.publisher_status = publisher_status_to_string(publisher.Status());
            diagnostics.publisher_start_ok =
                publisher.Status() ==
                winrt::Windows::Devices::Bluetooth::Advertisement::BluetoothLEAdvertisementPublisherStatus::Started;
            publisher.Stop();
        }
        catch (const winrt::hresult_error& ex) {
            std::ostringstream out;
            out << "publisher_start_failed hresult=0x"
                << std::hex << static_cast<uint32_t>(ex.code());
            diagnostics.error = out.str();
            diagnostics.publisher_status = publisher_status_to_string(publisher.Status());
        }
    }
    catch (const winrt::hresult_error& ex) {
        std::ostringstream out;
        out << "winrt_error hresult=0x"
            << std::hex << static_cast<uint32_t>(ex.code());
        diagnostics.error = out.str();
    }
    catch (const std::exception& ex) {
        diagnostics.error = ex.what();
    }
#else
    diagnostics.error = "winrt_unavailable";
#endif

    return diagnostics;
}
