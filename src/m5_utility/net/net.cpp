/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
/*!
  @file net.cpp
  @brief Network connection helpers for examples: the transport selection and the state
*/
#include "net.hpp"
#include "net_internal.hpp"
#include "../log/library_log.hpp"

#if M5UTILITY_NET_HAS_WIFI || M5UTILITY_NET_HAS_ETHERNET
#include <esp_event.h>
#include <esp_netif.h>
#include <nvs_flash.h>
#endif

namespace m5 {
namespace utility {
namespace net {

void config_t::useStation(const char*, const char*)
{
    use_station = true;
}

void config_t::useAccessPoint(const char*, const char*, const uint8_t channel, const uint8_t max_clients)
{
    use_access_point         = true;
    access_point_channel     = channel;
    access_point_max_clients = max_clients;
}

namespace detail {

bool initialize_stack()
{
#if M5UTILITY_NET_HAS_WIFI || M5UTILITY_NET_HAS_ETHERNET
    return nvs_flash_init() == ESP_OK && esp_netif_init() == ESP_OK && esp_event_loop_create_default() == ESP_OK;
#else
    return false;
#endif
}

}  // namespace detail

bool begin(const config_t& cfg, const board_config_t& board)
{
    if (detail::initialize_stack() && (detail::start_ethernet(cfg, board) || detail::start_station(cfg, board) ||
                                       detail::start_access_point(cfg, board))) {
        return true;
    }
    M5_LIB_LOGE("Not implemented");
    return false;
}

void end()
{
    detail::stop_wifi();
    detail::stop_ethernet();
}

Mode mode()
{
    return Mode::None;
}

bool isConnected()
{
    return false;
}

bool ip(char*, const size_t)
{
    return false;
}

uint8_t clients()
{
    return 0;
}

}  // namespace net
}  // namespace utility
}  // namespace m5
