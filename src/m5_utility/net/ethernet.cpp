/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
/*!
  @file ethernet.cpp
  @brief Network connection helpers for examples: wired Ethernet of CoreP4X
*/
#include "net_internal.hpp"
#include "../log/library_log.hpp"

#if M5UTILITY_NET_HAS_ETHERNET
#include <esp_eth.h>
#include <esp_event.h>
#include <esp_netif.h>
#endif

namespace m5 {
namespace utility {
namespace net {
namespace detail {

bool start_ethernet(const config_t&, const board_config_t&)
{
#if M5UTILITY_NET_HAS_ETHERNET
    const eth_phy_config_t phy_cfg = ETH_PHY_DEFAULT_CONFIG();
    esp_eth_phy_t* phy             = esp_eth_phy_new_generic(&phy_cfg);
    if (phy) {
        phy->del(phy);
    }
#endif
    return false;
}

void stop_ethernet()
{
}

bool is_ethernet_connected()
{
    return false;
}

bool ethernet_ip(uint32_t&)
{
    return false;
}

}  // namespace detail
}  // namespace net
}  // namespace utility
}  // namespace m5
