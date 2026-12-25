/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
/*!
  @file wifi.cpp
  @brief Network connection helpers for examples: Wi-Fi station and access point
*/
#include "net_internal.hpp"
#include "../compatibility_feature.hpp"
#include "../log/library_log.hpp"

#if M5UTILITY_NET_HAS_WIFI
#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>

#include <esp_event.h>
#include <esp_netif.h>
#include <esp_wifi.h>
// ESP32-P4 has no radio: ESP-Hosted runs Wi-Fi on a companion chip over SDIO. The Arduino core starts it in
// WiFi.begin(), which is not used here. On ESP-IDF, esp_hosted starts by itself with the pins of its Kconfig
#if defined(ARDUINO) && defined(CONFIG_IDF_TARGET_ESP32P4) && defined(CONFIG_ESP_WIFI_REMOTE_ENABLED)
#include <esp32-hal-hosted.h>
#define M5UTILITY_NET_START_HOSTED 1
#else
#define M5UTILITY_NET_START_HOSTED 0
#endif

namespace {

using m5::utility::net::detail::lose_addresses;
using m5::utility::net::detail::lose_ipv4;
using m5::utility::net::detail::receive_ipv4;
using m5::utility::net::detail::receive_ipv6;
using m5::utility::net::detail::start_ipv6;
using m5::utility::net::detail::succeeded;
using m5::utility::net::detail::wait_until;

constexpr uint32_t START_TIMEOUT_MS{3000};
constexpr uint32_t STOP_TIMEOUT_MS{1000};
#if M5UTILITY_NET_HAS_5GHZ
constexpr uint8_t PREFER_5GHZ_DB{20};  // Prefer5GHz: 5 GHz wins unless it is more than this weaker than 2.4 GHz
#endif
// The firmware of the companion chip keeps its event handlers at esp_wifi_deinit(), so that every event arrives once
// more after each esp_wifi_init(). Initialize only once there. Elsewhere, deinitializing gives the memory back
#if defined(CONFIG_IDF_TARGET_ESP32P4)
constexpr bool KEEP_DRIVER{true};
#else
constexpr bool KEEP_DRIVER{false};
#endif

// Used by begin()/end(), and by ip() of the access point under netif_mutex
esp_netif_t* wifi_netif{};
std::mutex netif_mutex;  // ip() reads the interface, end() destroys it
esp_event_handler_instance_t wifi_handler{};
esp_event_handler_instance_t ip_handler{};
bool driver_initialized{};
bool driver_started{};

// Shared with the event handler
std::atomic<bool> keep_connecting{false};
std::atomic<bool> access_point_started{false};
std::atomic<bool> stopped{false};
std::atomic<bool> station_linked{false};
#if M5UTILITY_NET_HAS_5GHZ
// The driver keeps the band mode until the next restart, also over esp_wifi_deinit(), and it can be set only while
// Wi-Fi runs. So it is set at each start, and put back to both bands at each stop
std::atomic<wifi_band_mode_t> band_mode{WIFI_BAND_MODE_AUTO};

void set_band_mode(const wifi_band_mode_t mode)
{
    m5::utility::net::detail::succeeded(esp_wifi_set_band_mode(mode), "esp_wifi_set_band_mode");
}
#endif
m5::utility::net::detail::AddressState addresses{};

void on_event(void*, esp_event_base_t base, int32_t id, void* data)
{
    if (base == IP_EVENT) {
        if (id == IP_EVENT_STA_GOT_IP) {
            receive_ipv4(addresses, static_cast<const ip_event_got_ip_t*>(data)->ip_info.ip.addr);
        } else if (id == IP_EVENT_STA_LOST_IP) {
            lose_ipv4(addresses);
        } else if (id == IP_EVENT_GOT_IP6) {
            receive_ipv6(addresses, wifi_netif, data);
        }
    } else if (id == WIFI_EVENT_AP_START) {
        access_point_started = true;
    } else if (id == WIFI_EVENT_STA_CONNECTED) {
        station_linked = true;
        start_ipv6(wifi_netif);
    } else if (id == WIFI_EVENT_AP_STOP) {
        addresses.clear();
        stopped = true;
    } else if (id == WIFI_EVENT_STA_STOP) {
        lose_addresses(addresses);
        stopped = true;
    } else if (id == WIFI_EVENT_STA_START || id == WIFI_EVENT_STA_DISCONNECTED) {
#if M5UTILITY_NET_HAS_5GHZ
        if (id == WIFI_EVENT_STA_START) {
            set_band_mode(band_mode);  // Before the first scan
        }
#endif
        station_linked = false;
        lose_addresses(addresses);
        // An access point with PMF (WPA3) refuses the first attempts after a reset without disconnecting, and any
        // access point can come back later, so keep trying
        if (keep_connecting) {
            esp_wifi_connect();
        }
    }
}

// The SDK aborts when a default interface is created twice, e.g. in a sketch that uses <WiFi.h> as well
bool is_used_by_application()
{
    return esp_netif_get_handle_from_ifkey("WIFI_STA_DEF") || esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
}

// Started once and left running: stop_wifi() does not stop it
bool start_hosted(const m5::utility::net::board_config_t& board)
{
#if M5UTILITY_NET_START_HOSTED
    const int8_t* pins = board.sdio;
    if (pins[0] >= 0 && !hostedIsInitialized() &&
        !hostedSetPins(pins[0], pins[1], pins[2], pins[3], pins[4], pins[5], pins[6])) {
        M5_LIB_LOGE("hostedSetPins failed");
        return false;
    }
    if (!hostedInitWiFi()) {
        M5_LIB_LOGE("hostedInitWiFi failed");
        return false;
    }
#else
    (void)board;
#endif
    return true;
}

// What fails here is cleaned up by stop_wifi()
bool initialize_driver(const wifi_mode_t mode, const m5::utility::net::board_config_t& board)
{
    if (is_used_by_application()) {
        M5_LIB_LOGE("The application uses Wi-Fi already (<WiFi.h>?)");
        return false;
    }
    if (!start_hosted(board)) {
        return false;
    }
    esp_netif_t* const created =
        (mode == WIFI_MODE_AP) ? esp_netif_create_default_wifi_ap() : esp_netif_create_default_wifi_sta();
    {
        std::lock_guard<std::mutex> lock{netif_mutex};
        wifi_netif = created;
    }
    if (!driver_initialized) {
        wifi_init_config_t init_cfg = WIFI_INIT_CONFIG_DEFAULT();
#if M5UTILITY_NET_START_HOSTED
        init_cfg.nvs_enable = false;  // As the Arduino core does with ESP-Hosted
#endif
        if (!succeeded(esp_wifi_init(&init_cfg), "esp_wifi_init")) {
            return false;
        }
        driver_initialized = true;
    }
    // begin() gets the config every time. Kept in NVS, it would replace what another application saved there, such as
    // the network that WiFi.begin() without arguments connects to
    if (!succeeded(esp_wifi_set_storage(WIFI_STORAGE_RAM), "esp_wifi_set_storage")) {
        return false;
    }
    return succeeded(
               esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, nullptr, &wifi_handler),
               "WIFI_EVENT") &&
           succeeded(esp_event_handler_instance_register(IP_EVENT, ESP_EVENT_ANY_ID, on_event, nullptr, &ip_handler),
                     "IP_EVENT") &&
           succeeded(esp_wifi_set_mode(mode), "esp_wifi_set_mode");
}

bool start_driver()
{
    access_point_started = false;
    station_linked       = false;
    stopped              = false;
    addresses.clear();
    driver_started = succeeded(esp_wifi_start(), "esp_wifi_start");
    return driver_started;
}

#if M5UTILITY_NET_HAS_IPV4
// An access point is on 2.4 GHz, which the band mode that the driver has stored can exclude (e.g. after a power loss
// during a station of 5 GHz only). The mode can be changed only while Wi-Fi runs: start as a station for that
bool allow_2_4ghz()
{
#if M5UTILITY_NET_HAS_5GHZ
    wifi_band_mode_t mode{};
    if (esp_wifi_get_band_mode(&mode) != ESP_OK || mode == WIFI_BAND_MODE_AUTO) {
        return true;
    }
    band_mode = WIFI_BAND_MODE_AUTO;  // Set when the station starts
    if (!succeeded(esp_wifi_set_mode(WIFI_MODE_STA), "esp_wifi_set_mode") || !start_driver() ||
        !wait_until(
            []() {
                wifi_band_mode_t now{};
                return esp_wifi_get_band_mode(&now) == ESP_OK && now == WIFI_BAND_MODE_AUTO;
            },
            START_TIMEOUT_MS)) {
        M5_LIB_LOGE("Cannot set the band mode back to both bands");
        return false;
    }
    stopped = false;
    if (esp_wifi_stop() == ESP_OK) {
        wait_until([]() { return stopped.load(); }, STOP_TIMEOUT_MS);
    }
    driver_started = false;
    return succeeded(esp_wifi_set_mode(WIFI_MODE_AP), "esp_wifi_set_mode");
#else
    return true;
#endif
}
#endif

// The scan and the band mode for the band to use
void set_band(wifi_config_t& wifi_cfg, const m5::utility::net::Band band)
{
    using m5::utility::net::Band;
#if M5UTILITY_NET_HAS_5GHZ
    const bool prefer_5ghz = band == Band::Prefer5GHz;
    // All the channels have to be scanned, or the first access point found would be taken
    wifi_cfg.sta.scan_method                  = prefer_5ghz ? WIFI_ALL_CHANNEL_SCAN : WIFI_FAST_SCAN;
    wifi_cfg.sta.sort_method                  = WIFI_CONNECT_AP_BY_SIGNAL;
    wifi_cfg.sta.threshold.rssi_5g_adjustment = prefer_5ghz ? PREFER_5GHZ_DB : 0;
    band_mode                                 = band == Band::Only2_4GHz ? WIFI_BAND_MODE_2G_ONLY
                                                : band == Band::Only5GHz ? WIFI_BAND_MODE_5G_ONLY
                                                                         : WIFI_BAND_MODE_AUTO;
#else
    (void)wifi_cfg;
    if (band == Band::Prefer5GHz) {
        M5_LIB_LOGW("Station: this chip has no 5 GHz, so it takes 2.4 GHz");
    }
#endif
}

// The SSID and the password of the driver have no terminator when they use all the bytes
template <size_t N>
size_t copy_bytes(uint8_t (&dst)[N], const char* src)
{
    const size_t len = std::min(std::strlen(src), N);
    std::memcpy(dst, src, len);
    return len;
}

}  // namespace
#endif

namespace m5 {
namespace utility {
namespace net {
/// @cond
namespace detail {

#if M5UTILITY_NET_HAS_WIFI

bool start_station(const config_t& cfg, const board_config_t& board)
{
    if (!initialize_driver(WIFI_MODE_STA, board)) {
        return false;
    }
    wifi_config_t wifi_cfg{};
    if (cfg.station_ssid[0]) {
        copy_bytes(wifi_cfg.sta.ssid, cfg.station_ssid);
        copy_bytes(wifi_cfg.sta.password, cfg.station_password);
    } else {
        if (!succeeded(esp_wifi_get_config(WIFI_IF_STA, &wifi_cfg), "esp_wifi_get_config")) {
            return false;
        }
        if (!wifi_cfg.sta.ssid[0]) {
            M5_LIB_LOGE("Station: no SSID is given, and there is no stored Wi-Fi config");
            return false;
        }
        M5_LIB_LOGI("Use the stored Wi-Fi config");
    }
    set_band(wifi_cfg, cfg.wifi_band);
    // A stored config stays as it is, unless a band is asked for
    if ((cfg.station_ssid[0] || cfg.wifi_band != Band::Any) &&
        !succeeded(esp_wifi_set_config(WIFI_IF_STA, &wifi_cfg), "esp_wifi_set_config")) {
        return false;
    }

    keep_connecting = true;
    if (!start_driver()) {
        return false;
    }
    if (!wait_for_address(addresses, cfg.prefer_ipv6, cfg.station_timeout_ms, []() {
            // The interface is set up when the station starts, which drops anything started before
            if (station_linked) {
                start_dhcp6(wifi_netif);
            }
            return station_linked.load();
        })) {
        M5_LIB_LOGW("Station: no connection within %u ms", static_cast<unsigned>(cfg.station_timeout_ms));
        return false;
    }
    return true;
}

#if M5UTILITY_NET_HAS_IPV4

// The address and the gateway, with the DHCP server stopped around the change
bool set_access_point_address(const char* text)
{
    uint32_t address{};
    if (!m5::utility::net::detail::parse_ipv4(text, address)) {
        return false;
    }
    esp_netif_ip_info_t info{};
    info.ip.addr                  = address;
    info.gw.addr                  = address;
    info.netmask.addr             = esp_netif_htonl(0xFFFFFF00U);
    const esp_err_t stopped_dhcps = esp_netif_dhcps_stop(wifi_netif);
    if (stopped_dhcps != ESP_OK && stopped_dhcps != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED) {
        succeeded(stopped_dhcps, "esp_netif_dhcps_stop");
        return false;
    }
    return succeeded(esp_netif_set_ip_info(wifi_netif, &info), "esp_netif_set_ip_info") &&
           succeeded(esp_netif_dhcps_start(wifi_netif), "esp_netif_dhcps_start");
}

bool start_access_point(const config_t& cfg, const board_config_t& board)
{
    if (!initialize_driver(WIFI_MODE_AP, board) || !allow_2_4ghz()) {
        return false;
    }
    wifi_config_t wifi_cfg{};
    wifi_cfg.ap.ssid_len = static_cast<uint8_t>(copy_bytes(wifi_cfg.ap.ssid, cfg.access_point_ssid));
    copy_bytes(wifi_cfg.ap.password, cfg.access_point_password);
    wifi_cfg.ap.channel        = cfg.access_point_channel;
    wifi_cfg.ap.max_connection = cfg.access_point_max_clients;
    wifi_cfg.ap.authmode       = cfg.access_point_password[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    if (!succeeded(esp_wifi_set_config(WIFI_IF_AP, &wifi_cfg), "esp_wifi_set_config") || !start_driver()) {
        return false;
    }
    esp_netif_ip_info_t info{};
    if (!wait_until([]() { return access_point_started.load(); }, START_TIMEOUT_MS) ||
        esp_netif_get_ip_info(wifi_netif, &info) != ESP_OK) {
        M5_LIB_LOGE("The access point did not start");
        return false;
    }
    if (cfg.access_point_address[0]) {
        if (!set_access_point_address(cfg.access_point_address) || esp_netif_get_ip_info(wifi_netif, &info) != ESP_OK) {
            M5_LIB_LOGE("Access point: cannot set the address %s", cfg.access_point_address);
            return false;
        }
    }
    addresses.setIpv4(info.ip.addr);
    return true;
}

void refresh_access_point_ip()
{
    std::lock_guard<std::mutex> lock(netif_mutex);
    esp_netif_ip_info_t info{};
    if (wifi_netif && esp_netif_get_ip_info(wifi_netif, &info) == ESP_OK) {
        addresses.setIpv4(info.ip.addr);
    }
}

#else

bool start_access_point(const config_t&, const board_config_t&)
{
    M5_LIB_LOGE("An access point needs IPv4 (CONFIG_LWIP_IPV4)");
    return false;
}

void refresh_access_point_ip()
{
}

#endif

void stop_wifi()
{
    keep_connecting = false;
#if M5UTILITY_NET_HAS_5GHZ
    wifi_band_mode_t band_now{};
    if (driver_started && (esp_wifi_get_band_mode(&band_now) != ESP_OK || band_now != WIFI_BAND_MODE_AUTO)) {
        // As after a restart, e.g. for an access point next, which needs 2.4 GHz. The driver refuses while the station
        // is still trying to connect
        esp_wifi_disconnect();
        if (!wait_until([]() { return esp_wifi_set_band_mode(WIFI_BAND_MODE_AUTO) == ESP_OK; }, STOP_TIMEOUT_MS)) {
            M5_LIB_LOGW("Cannot set the band mode back to both bands");
        }
    }
#endif
    // The stop is done when its event has arrived. Taking things apart before that races with the event handlers
    if (driver_started && esp_wifi_stop() == ESP_OK && !wait_until([]() { return stopped.load(); }, STOP_TIMEOUT_MS)) {
        M5_LIB_LOGW("No event of the stop");
    }
    driver_started = false;
    if (wifi_handler) {
        esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_handler);
        wifi_handler = nullptr;
    }
    if (ip_handler) {
        esp_event_handler_instance_unregister(IP_EVENT, ESP_EVENT_ANY_ID, ip_handler);
        ip_handler = nullptr;
    }
    if (driver_initialized && !KEEP_DRIVER) {
        // Fails only if the driver did not stop. The next begin() then goes on with it, as esp_wifi_init() accepts that
        const esp_err_t deinitialized = esp_wifi_deinit();
        if (deinitialized != ESP_OK) {
            M5_LIB_LOGW("esp_wifi_deinit: %s. The driver keeps its memory", esp_err_to_name(deinitialized));
        }
        driver_initialized = false;
    }
    stop_dhcp6();
    {
        std::lock_guard<std::mutex> lock(netif_mutex);
        if (wifi_netif) {
            esp_netif_destroy_default_wifi(wifi_netif);
            wifi_netif = nullptr;
        }
    }
    addresses.clear();
}

bool is_station_connected()
{
    return addresses.any();
}

bool wifi_ip(char* buf, const size_t len, const Family family, const bool prefer_ipv6)
{
    return addresses.get(buf, len, family, prefer_ipv6);
}

uint8_t wifi_clients()
{
    wifi_sta_list_t list{};
    return esp_wifi_ap_get_sta_list(&list) == ESP_OK ? static_cast<uint8_t>(list.num) : 0;
}

#else

bool start_station(const config_t&, const board_config_t&)
{
    M5_LIB_LOGE("Wi-Fi is not supported on this target (ESP32-P4: needs Arduino-ESP32 3.3.1 or later)");
    return false;
}

bool start_access_point(const config_t&, const board_config_t&)
{
    M5_LIB_LOGE("Wi-Fi is not supported on this target (ESP32-P4: needs Arduino-ESP32 3.3.1 or later)");
    return false;
}

void stop_wifi()
{
}

bool is_station_connected()
{
    return false;
}

bool wifi_ip(char*, const size_t, const Family, const bool)
{
    return false;
}

void refresh_access_point_ip()
{
}

uint8_t wifi_clients()
{
    return 0;
}

#endif

}  // namespace detail
/// @endcond
}  // namespace net
}  // namespace utility
}  // namespace m5
