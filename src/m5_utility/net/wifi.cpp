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
#if defined(ARDUINO) && defined(CONFIG_ESP_WIFI_REMOTE_ENABLED)
#include <esp32-hal-hosted.h>
#endif

namespace {

constexpr uint32_t POLL_INTERVAL_MS{20};

// Written by begin()/end() only, except for the flags, which the event handler shares
esp_netif_t* wifi_netif{};
esp_event_handler_instance_t wifi_handler{};
esp_event_handler_instance_t ip_handler{};
bool driver_initialized{};
std::atomic<bool> keep_connecting{false};
std::atomic<bool> got_ip{false};

void on_event(void*, esp_event_base_t base, int32_t id, void*)
{
    if (base == IP_EVENT) {
        if (id == IP_EVENT_STA_GOT_IP) {
            got_ip = true;
        } else if (id == IP_EVENT_STA_LOST_IP) {
            got_ip = false;
        }
    } else if (id == WIFI_EVENT_STA_START) {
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

bool succeeded(const esp_err_t err, const char* what)
{
    if (err != ESP_OK) {
        M5_LIB_LOGE("%s: %s", what, esp_err_to_name(err));
        return false;
    }
    return true;
}

// What fails here is cleaned up by stop_wifi()
bool initialize_driver(const wifi_mode_t mode)
{
    wifi_netif = (mode == WIFI_MODE_AP) ? esp_netif_create_default_wifi_ap() : esp_netif_create_default_wifi_sta();
    if (!wifi_netif) {
        M5_LIB_LOGE("Failed to create the network interface");
        return false;
    }
    const wifi_init_config_t init_cfg = WIFI_INIT_CONFIG_DEFAULT();
    if (!succeeded(esp_wifi_init(&init_cfg), "esp_wifi_init")) {
        return false;
    }
    driver_initialized = true;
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

bool start_station(const config_t& cfg, const board_config_t&)
{
    if (!initialize_driver(WIFI_MODE_STA)) {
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

    got_ip              = false;
    keep_connecting     = true;
    const auto start_at = m5::utility::millis();
    if (!succeeded(esp_wifi_start(), "esp_wifi_start")) {
        return false;
    }
    while (!got_ip && !m5::utility::hasElapsed(start_at, cfg.station_timeout_ms)) {
        m5::utility::delay(POLL_INTERVAL_MS);
    }
    if (!got_ip) {
        M5_LIB_LOGW("Station: no connection within %u ms", static_cast<unsigned>(cfg.station_timeout_ms));
    }
    return got_ip;
}

bool start_access_point(const config_t& cfg, const board_config_t&)
{
    if (!initialize_driver(WIFI_MODE_AP)) {
        return false;
    }
    wifi_config_t wifi_cfg{};
    wifi_cfg.ap.ssid_len = static_cast<uint8_t>(copy_bytes(wifi_cfg.ap.ssid, cfg.access_point_ssid));
    copy_bytes(wifi_cfg.ap.password, cfg.access_point_password);
    wifi_cfg.ap.channel        = cfg.access_point_channel;
    wifi_cfg.ap.max_connection = cfg.access_point_max_clients;
    wifi_cfg.ap.authmode       = cfg.access_point_password[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    return succeeded(esp_wifi_set_config(WIFI_IF_AP, &wifi_cfg), "esp_wifi_set_config") &&
           succeeded(esp_wifi_start(), "esp_wifi_start");
}

void stop_wifi()
{
    // No more reconnecting, and no more events, before anything is taken apart
    keep_connecting = false;
    if (wifi_handler) {
        esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_handler);
        wifi_handler = nullptr;
    }
    if (ip_handler) {
        esp_event_handler_instance_unregister(IP_EVENT, ESP_EVENT_ANY_ID, ip_handler);
        ip_handler = nullptr;
    }
    if (driver_initialized) {
        esp_wifi_stop();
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
