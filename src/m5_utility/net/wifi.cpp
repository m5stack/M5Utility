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

constexpr uint32_t POLL_INTERVAL_MS{20};
constexpr uint32_t START_TIMEOUT_MS{3000};
constexpr uint32_t STOP_TIMEOUT_MS{1000};
// The firmware of the companion chip keeps its event handlers at esp_wifi_deinit(), so that every event arrives once
// more after each esp_wifi_init(). Initialize only once there. Elsewhere, deinitializing gives the memory back
#if defined(CONFIG_IDF_TARGET_ESP32P4)
constexpr bool KEEP_DRIVER{true};
#else
constexpr bool KEEP_DRIVER{false};
#endif

// Written by begin()/end() only, except for the flags, which the event handler shares
esp_netif_t* wifi_netif{};
esp_event_handler_instance_t wifi_handler{};
esp_event_handler_instance_t ip_handler{};
bool driver_initialized{};
std::atomic<bool> keep_connecting{false};
std::atomic<bool> started{false};
std::atomic<bool> got_ip{false};

void on_event(void*, esp_event_base_t base, int32_t id, void*)
{
    if (base == IP_EVENT) {
        if (id == IP_EVENT_STA_GOT_IP) {
            got_ip = true;
        } else if (id == IP_EVENT_STA_LOST_IP) {
            got_ip = false;
        }
    } else if (id == WIFI_EVENT_AP_START) {
        started = true;
    } else if (id == WIFI_EVENT_AP_STOP || id == WIFI_EVENT_STA_STOP) {
        started = false;
        got_ip  = false;
    } else if (id == WIFI_EVENT_STA_START) {
        started = true;
        if (keep_connecting) {
            esp_wifi_connect();
        }
    } else if (id == WIFI_EVENT_STA_DISCONNECTED) {
        got_ip = false;
        // An access point with PMF (WPA3) refuses the first attempts after a reset without disconnecting, and any
        // access point can come back later, so keep trying
        if (keep_connecting) {
            esp_wifi_connect();
        }
    }
}

bool wait_for(const std::atomic<bool>& flag, const bool value, const uint32_t timeout_ms)
{
    const auto start_at = m5::utility::millis();
    while (flag != value) {
        if (m5::utility::hasElapsed(start_at, timeout_ms)) {
            return false;
        }
        m5::utility::delay(POLL_INTERVAL_MS);
    }
    return true;
}

bool succeeded(const esp_err_t err, const char* what)
{
    if (err != ESP_OK) {
        M5_LIB_LOGE("%s: %s", what, esp_err_to_name(err));
        return false;
    }
    return true;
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
    if (!start_hosted(board)) {
        return false;
    }
    wifi_netif = (mode == WIFI_MODE_AP) ? esp_netif_create_default_wifi_ap() : esp_netif_create_default_wifi_sta();
    if (!wifi_netif) {
        M5_LIB_LOGE("Failed to create the network interface");
        return false;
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
    started = false;
    return succeeded(
               esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, nullptr, &wifi_handler),
               "WIFI_EVENT") &&
           succeeded(esp_event_handler_instance_register(IP_EVENT, ESP_EVENT_ANY_ID, on_event, nullptr, &ip_handler),
                     "IP_EVENT") &&
           succeeded(esp_wifi_set_mode(mode), "esp_wifi_set_mode");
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
namespace detail {

#if M5UTILITY_NET_HAS_WIFI

bool start_station(const config_t& cfg, const board_config_t& board)
{
    if (!initialize_driver(WIFI_MODE_STA, board)) {
        return false;
    }
    if (cfg.station_ssid[0]) {
        wifi_config_t wifi_cfg{};
        copy_bytes(wifi_cfg.sta.ssid, cfg.station_ssid);
        copy_bytes(wifi_cfg.sta.password, cfg.station_password);
        if (!succeeded(esp_wifi_set_config(WIFI_IF_STA, &wifi_cfg), "esp_wifi_set_config")) {
            return false;
        }
    } else {
        M5_LIB_LOGI("Use the stored Wi-Fi config");
    }

    got_ip          = false;
    keep_connecting = true;
    if (!succeeded(esp_wifi_start(), "esp_wifi_start")) {
        return false;
    }
    if (!wait_for(got_ip, true, cfg.station_timeout_ms)) {
        M5_LIB_LOGW("Station: no connection within %u ms", static_cast<unsigned>(cfg.station_timeout_ms));
        return false;
    }
    return true;
}

bool start_access_point(const config_t& cfg, const board_config_t& board)
{
    if (!initialize_driver(WIFI_MODE_AP, board)) {
        return false;
    }
    wifi_config_t wifi_cfg{};
    wifi_cfg.ap.ssid_len = static_cast<uint8_t>(copy_bytes(wifi_cfg.ap.ssid, cfg.access_point_ssid));
    copy_bytes(wifi_cfg.ap.password, cfg.access_point_password);
    wifi_cfg.ap.channel        = cfg.access_point_channel;
    wifi_cfg.ap.max_connection = cfg.access_point_max_clients;
    wifi_cfg.ap.authmode       = cfg.access_point_password[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    if (!succeeded(esp_wifi_set_config(WIFI_IF_AP, &wifi_cfg), "esp_wifi_set_config") ||
        !succeeded(esp_wifi_start(), "esp_wifi_start")) {
        return false;
    }
    if (!wait_for(started, true, START_TIMEOUT_MS)) {
        M5_LIB_LOGE("The access point did not start");
        return false;
    }
    return true;
}

void stop_wifi()
{
    keep_connecting = false;
    // The stop is done when its event has arrived. Taking things apart before that races with the event handlers
    if (driver_initialized && esp_wifi_stop() == ESP_OK && !wait_for(started, false, STOP_TIMEOUT_MS)) {
        M5_LIB_LOGW("No event of the stop");
    }
    if (wifi_handler) {
        esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_handler);
        wifi_handler = nullptr;
    }
    if (ip_handler) {
        esp_event_handler_instance_unregister(IP_EVENT, ESP_EVENT_ANY_ID, ip_handler);
        ip_handler = nullptr;
    }
    if (driver_initialized && !KEEP_DRIVER) {
        esp_wifi_deinit();
        driver_initialized = false;
    }
    if (wifi_netif) {
        esp_netif_destroy_default_wifi(wifi_netif);
        wifi_netif = nullptr;
    }
    got_ip = false;
}

bool is_station_connected()
{
    return got_ip;
}

bool wifi_ip(uint32_t& addr)
{
    esp_netif_ip_info_t info{};
    if (!wifi_netif || esp_netif_get_ip_info(wifi_netif, &info) != ESP_OK) {
        return false;
    }
    addr = info.ip.addr;
    return true;
}

uint8_t wifi_clients()
{
    wifi_sta_list_t list{};
    return esp_wifi_ap_get_sta_list(&list) == ESP_OK ? static_cast<uint8_t>(list.num) : 0;
}

#else

bool start_station(const config_t&, const board_config_t&)
{
    M5_LIB_LOGE("Wi-Fi is not supported on this target");
    return false;
}

bool start_access_point(const config_t&, const board_config_t&)
{
    M5_LIB_LOGE("Wi-Fi is not supported on this target");
    return false;
}

void stop_wifi()
{
}

bool is_station_connected()
{
    return false;
}

bool wifi_ip(uint32_t&)
{
    return false;
}

uint8_t wifi_clients()
{
    return 0;
}

#endif

}  // namespace detail
}  // namespace net
}  // namespace utility
}  // namespace m5
