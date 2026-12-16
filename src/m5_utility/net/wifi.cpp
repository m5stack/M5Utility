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
#include "../log/library_log.hpp"

#if M5UTILITY_NET_HAS_WIFI
#include <esp_event.h>
#include <esp_netif.h>
#include <esp_wifi.h>
#if defined(ARDUINO) && defined(CONFIG_ESP_WIFI_REMOTE_ENABLED)
#include <esp32-hal-hosted.h>
#endif
#endif

namespace m5 {
namespace utility {
namespace net {
namespace detail {

#if M5UTILITY_NET_HAS_WIFI

bool start_station(const config_t&, const board_config_t&)
{
#if defined(ARDUINO) && defined(CONFIG_ESP_WIFI_REMOTE_ENABLED)
    if (!hostedInitWiFi()) {
        return false;
    }
#endif
    const wifi_init_config_t init_cfg = WIFI_INIT_CONFIG_DEFAULT();
    esp_wifi_init(&init_cfg);
    return false;
}

#else

bool start_station(const config_t&, const board_config_t&)
{
    return false;
}

#endif

bool start_access_point(const config_t&, const board_config_t&)
{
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

}  // namespace detail
}  // namespace net
}  // namespace utility
}  // namespace m5
