/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
/*!
  @file ethernet.cpp
  @brief Network connection helpers for examples: wired Ethernet
  @note Supports a PHY on the RMII pins of ESP32-P4. Ethernet chips on SPI (W5500 etc.) are not supported
*/
#include "net_internal.hpp"

#if M5UTILITY_NET_HAS_ETHERNET
#include <atomic>

#include <esp_eth.h>
#include <esp_eth_mac_esp.h>
#include <esp_event.h>
#include <esp_netif.h>

namespace {

using m5::utility::net::board_config_t;
using m5::utility::net::detail::lose_addresses;
using m5::utility::net::detail::lose_ipv4;
using m5::utility::net::detail::receive_ipv4;
using m5::utility::net::detail::receive_ipv6;
using m5::utility::net::detail::start_ipv6;
using m5::utility::net::detail::succeeded;
using m5::utility::net::detail::wait_until;

constexpr uint32_t LINK_CHECK_INTERVAL_MS{200};
constexpr uint32_t STOP_TIMEOUT_MS{1000};
// The PHY makes the clock of the MAC, and only after its reset
constexpr uint32_t RESET_US{10000};
constexpr uint32_t RESET_WAIT_MS{100};

// Used by begin()/end() only
esp_eth_mac_t* mac{};
esp_eth_phy_t* phy{};
esp_eth_handle_t driver{};
esp_netif_t* eth_netif{};
esp_eth_netif_glue_handle_t glue{};
esp_event_handler_instance_t eth_handler{};
esp_event_handler_instance_t ip_handler{};
bool driver_started{};

// Shared with the event handler
std::atomic<bool> link_up{false};
std::atomic<bool> stopped{false};
m5::utility::net::detail::AddressState addresses{};

void on_event(void*, esp_event_base_t base, int32_t id, void* data)
{
    if (base == IP_EVENT) {
        // The application can have another Ethernet interface (with another key), e.g. a chip on SPI
        if (id == IP_EVENT_ETH_GOT_IP || id == IP_EVENT_ETH_LOST_IP) {
            const auto* event = static_cast<const ip_event_got_ip_t*>(data);
            if (event && event->esp_netif == eth_netif) {
                if (id == IP_EVENT_ETH_GOT_IP) {
                    receive_ipv4(addresses, event->ip_info.ip.addr);
                } else {
                    lose_ipv4(addresses);
                }
            }
        } else if (id == IP_EVENT_GOT_IP6) {
            receive_ipv6(addresses, eth_netif, data);
        }
        return;
    }
    if (!data || *static_cast<const esp_eth_handle_t*>(data) != driver) {
        return;
    }
    if (id == ETHERNET_EVENT_CONNECTED) {
        link_up = true;
        start_ipv6(eth_netif);
    } else if (id == ETHERNET_EVENT_DISCONNECTED || id == ETHERNET_EVENT_STOP) {
        link_up = false;
        lose_addresses(addresses);
        if (id == ETHERNET_EVENT_STOP) {
            stopped = true;
        }
    }
}

// What fails here is cleaned up by stop_ethernet()
bool install_driver(const board_config_t& board)
{
    // ETH_ESP32_EMAC_DEFAULT_CONFIG() of ESP-IDF 5.5 does not compile as C++20 and later
    eth_esp32_emac_config_t emac_cfg{};
    const eth_mac_config_t mac_cfg               = ETH_MAC_DEFAULT_CONFIG();
    emac_cfg.smi_gpio.mdc_num                    = board.eth_mdc;
    emac_cfg.smi_gpio.mdio_num                   = board.eth_mdio;
    emac_cfg.interface                           = EMAC_DATA_INTERFACE_RMII;
    emac_cfg.dma_burst_len                       = ETH_DMA_BURST_LEN_32;
    emac_cfg.clock_config_out_in.rmii.clock_mode = EMAC_CLK_EXT_IN;
    emac_cfg.clock_config_out_in.rmii.clock_gpio = -1;
    emac_cfg.clock_config.rmii.clock_mode        = EMAC_CLK_EXT_IN;
    emac_cfg.clock_config.rmii.clock_gpio        = board.eth_rmii[0];
    emac_cfg.emac_dataif_gpio.rmii.tx_en_num     = board.eth_rmii[1];
    emac_cfg.emac_dataif_gpio.rmii.txd0_num      = board.eth_rmii[2];
    emac_cfg.emac_dataif_gpio.rmii.txd1_num      = board.eth_rmii[3];
    emac_cfg.emac_dataif_gpio.rmii.crs_dv_num    = board.eth_rmii[4];
    emac_cfg.emac_dataif_gpio.rmii.rxd0_num      = board.eth_rmii[5];
    emac_cfg.emac_dataif_gpio.rmii.rxd1_num      = board.eth_rmii[6];
    mac                                          = esp_eth_mac_new_esp32(&emac_cfg, &mac_cfg);

    eth_phy_config_t phy_cfg        = ETH_PHY_DEFAULT_CONFIG();
    phy_cfg.phy_addr                = board.eth_phy_addr;
    phy_cfg.reset_gpio_num          = board.eth_reset;
    phy_cfg.hw_reset_assert_time_us = RESET_US;
    phy_cfg.post_hw_reset_delay_ms  = RESET_WAIT_MS;
    phy_cfg.autonego_timeout_ms     = 0;  // esp_eth_start() would wait for 4 seconds without a cable
    phy                             = esp_eth_phy_new_generic(&phy_cfg);
    if (!mac || !phy) {
        M5_LIB_LOGE("Ethernet: cannot create the MAC or the PHY");
        return false;
    }
    esp_eth_config_t eth_cfg     = ETH_DEFAULT_CONFIG(mac, phy);
    eth_cfg.check_link_period_ms = LINK_CHECK_INTERVAL_MS;
    if (!succeeded(esp_eth_driver_install(&eth_cfg, &driver), "esp_eth_driver_install")) {
        // The PHY makes the clock that the MAC needs
        M5_LIB_LOGE("Ethernet: is the PHY powered? (M5.begin() does that on CoreP4X)");
        return false;
    }
#if M5UTILITY_NET_HAS_IPV6 && ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 5, 0)
    // The MAC drops the multicasts that nobody has asked for, and nobody asks for the one of the router advertisements
    // (ff02::1): lwIP takes it for granted. Until ESP-IDF 5.4 all of them were received
    bool on{true};
    if (!succeeded(esp_eth_ioctl(driver, ETH_CMD_S_ALL_MULTICAST, &on), "ETH_CMD_S_ALL_MULTICAST")) {
        return false;
    }
#endif
    return true;
}

bool start_driver()
{
    const esp_netif_config_t netif_cfg = ESP_NETIF_DEFAULT_ETH();
    eth_netif                          = esp_netif_new(&netif_cfg);
    glue                               = esp_eth_new_netif_glue(driver);
    if (!eth_netif || !glue) {
        M5_LIB_LOGE("Ethernet: cannot create the network interface");
        return false;
    }
    if (!succeeded(esp_netif_attach(eth_netif, glue), "esp_netif_attach") ||
        !succeeded(esp_event_handler_instance_register(ETH_EVENT, ESP_EVENT_ANY_ID, on_event, nullptr, &eth_handler),
                   "register ETH_EVENT") ||
        !succeeded(esp_event_handler_instance_register(IP_EVENT, ESP_EVENT_ANY_ID, on_event, nullptr, &ip_handler),
                   "register IP_EVENT")) {
        return false;
    }
    driver_started = true;  // Even if it fails: it can be half way, and has to be stopped then
    return succeeded(esp_eth_start(driver), "esp_eth_start");
}

}  // namespace
#endif

namespace m5 {
namespace utility {
namespace net {
/// @cond
namespace detail {

#if M5UTILITY_NET_HAS_ETHERNET

bool start_ethernet(const config_t& cfg, const board_config_t& board)
{
    if (esp_netif_get_handle_from_ifkey("ETH_DEF")) {
        M5_LIB_LOGE("The application uses Ethernet already (<ETH.h>?)");
        return false;
    }
    if (!install_driver(board) || !start_driver()) {
        return false;
    }
    if (!wait_until([] { return link_up.load(); }, cfg.ethernet_link_timeout_ms)) {
        M5_LIB_LOGW("Ethernet: no link within %lu ms (no cable?)",
                    static_cast<unsigned long>(cfg.ethernet_link_timeout_ms));
        return false;
    }
    if (!wait_for_address(addresses, cfg.prefer_ipv6, cfg.ethernet_ip_timeout_ms, [] {
            start_dhcp6(eth_netif);  // The link is up here
            return true;
        })) {
        M5_LIB_LOGW("Ethernet: no address within %lu ms", static_cast<unsigned long>(cfg.ethernet_ip_timeout_ms));
        return false;
    }
    return true;
}

void stop_ethernet()
{
    if (driver_started) {
        stopped = false;
        // Let the handlers finish, before what they use goes away
        if (succeeded(esp_eth_stop(driver), "esp_eth_stop") &&
            !wait_until([] { return stopped.load(); }, STOP_TIMEOUT_MS)) {
            M5_LIB_LOGW("Ethernet: no stop event");
        }
        driver_started = false;
    }
    if (eth_handler) {
        esp_event_handler_instance_unregister(ETH_EVENT, ESP_EVENT_ANY_ID, eth_handler);
        eth_handler = nullptr;
    }
    if (ip_handler) {
        esp_event_handler_instance_unregister(IP_EVENT, ESP_EVENT_ANY_ID, ip_handler);
        ip_handler = nullptr;
    }
    if (glue) {
        esp_eth_del_netif_glue(glue);
        glue = nullptr;
    }
    stop_dhcp6();
    if (eth_netif) {
        esp_netif_destroy(eth_netif);
        eth_netif = nullptr;
    }
    // A driver that is still there uses the PHY and the MAC
    const bool uninstalled = !driver || succeeded(esp_eth_driver_uninstall(driver), "esp_eth_driver_uninstall");
    if (phy && uninstalled) {
        phy->del(phy);
    }
    if (mac && uninstalled) {
        mac->del(mac);
    }
    driver  = nullptr;
    phy     = nullptr;
    mac     = nullptr;
    link_up = false;
    addresses.clear();
}

bool is_ethernet_connected()
{
    return link_up && addresses.any();
}

bool ethernet_ip(char* buf, const size_t len, const Family family, const bool prefer_ipv6)
{
    return addresses.get(buf, len, family, prefer_ipv6);
}

#else

bool start_ethernet(const config_t&, const board_config_t&)
{
    M5_LIB_LOGW("Wired Ethernet is not supported in this build");
    return false;
}

void stop_ethernet()
{
}

bool is_ethernet_connected()
{
    return false;
}

bool ethernet_ip(char*, const size_t, const Family, const bool)
{
    return false;
}

#endif

}  // namespace detail
/// @endcond
}  // namespace net
}  // namespace utility
}  // namespace m5
