/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
/*!
  @file net_internal.hpp
  @brief Shared by the sources of the network helpers. Not for users
*/
#ifndef M5_UTILITY_NET_NET_INTERNAL_HPP
#define M5_UTILITY_NET_NET_INTERNAL_HPP

#include "net.hpp"
#include "../compatibility_feature.hpp"
#include "../log/library_log.hpp"

#if defined(ESP_PLATFORM)
#include <sdkconfig.h>
#include <soc/soc_caps.h>
#include <esp_idf_version.h>
#endif

// The helpers use IPv4. A project for IPv6 only (CONFIG_LWIP_IPV4=n) has to build too, whether it uses them or not.
// That option does not exist before ESP-IDF 5.1
#if defined(ESP_PLATFORM)
#if ESP_IDF_VERSION < ESP_IDF_VERSION_VAL(5, 1, 0) || defined(CONFIG_LWIP_IPV4)
#define M5UTILITY_NET_HAS_IPV4 1
#endif
#endif
#if !defined(M5UTILITY_NET_HAS_IPV4)
#define M5UTILITY_NET_HAS_IPV4 0
#endif

// A component can be missing from an ESP-IDF build that limits COMPONENTS, hence the header checks.
// SOC_WIFI_SUPPORTED does not exist in ESP-IDF 4.4 (Arduino-ESP32 2.x), which has CONFIG_ESP32_WIFI_ENABLED.
// ESP32-P4 has esp_wifi.h even without a radio, so the header alone says nothing.
#if M5UTILITY_NET_HAS_IPV4 && \
    (SOC_WIFI_SUPPORTED || defined(CONFIG_ESP32_WIFI_ENABLED) || defined(CONFIG_ESP_WIFI_REMOTE_ENABLED))
#if defined(ARDUINO) && defined(CONFIG_IDF_TARGET_ESP32P4) && !__has_include(<esp32-hal-hosted.h>)
// Arduino-ESP32 before 3.3.1 can start ESP-Hosted only through <WiFi.h>
#elif __has_include(<esp_wifi.h>) && __has_include(<nvs_flash.h>)
#define M5UTILITY_NET_HAS_WIFI 1
#endif
#endif
#if !defined(M5UTILITY_NET_HAS_WIFI)
#define M5UTILITY_NET_HAS_WIFI 0
#endif

// esp_eth_phy_new_generic() exists from ESP-IDF 5.4
#if M5UTILITY_NET_HAS_IPV4 && defined(CONFIG_IDF_TARGET_ESP32P4)
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 4, 0) && defined(CONFIG_ETH_USE_ESP32_EMAC) && \
    __has_include(<esp_eth.h>) && __has_include(<nvs_flash.h>)
#define M5UTILITY_NET_HAS_ETHERNET 1
#endif
#endif
#if !defined(M5UTILITY_NET_HAS_ETHERNET)
#define M5UTILITY_NET_HAS_ETHERNET 0
#endif

#if M5UTILITY_NET_HAS_IPV4
#if __has_include(<esp_netif.h>) && __has_include(<lwip/sockets.h>)
#define M5UTILITY_NET_HAS_NTP 1
#endif
#endif
#if !defined(M5UTILITY_NET_HAS_NTP)
#define M5UTILITY_NET_HAS_NTP 0
#endif

#if M5UTILITY_NET_HAS_WIFI || M5UTILITY_NET_HAS_ETHERNET
#include <esp_err.h>
#endif

namespace m5 {
namespace utility {
namespace net {
//! @cond INTERNAL
namespace detail {

template <typename Predicate>
bool wait_until(Predicate predicate, const uint32_t timeout_ms)
{
    const auto start_at = m5::utility::millis();
    while (!predicate()) {
        if (m5::utility::hasElapsed(start_at, timeout_ms)) {
            return false;
        }
        m5::utility::delay(20);
    }
    return true;
}

#if M5UTILITY_NET_HAS_WIFI || M5UTILITY_NET_HAS_ETHERNET
inline bool succeeded(const esp_err_t err, const char* what)
{
    if (err != ESP_OK) {
        M5_LIB_LOGE("%s: %s", what, esp_err_to_name(err));
        return false;
    }
    return true;
}
#endif

// net.cpp
bool initialize_stack();  // NVS, esp_netif and the default event loop
bool is_valid_config(const config_t& cfg);

// The transports as functions, so that the order can be tested without hardware
struct driver_t {
    bool (*start_ethernet)(const config_t&, const board_config_t&);
    void (*stop_ethernet)();
    bool (*start_station)(const config_t&, const board_config_t&);
    bool (*start_access_point)(const config_t&, const board_config_t&);
    void (*stop_wifi)();
};
Mode try_in_order(const config_t& cfg, const board_config_t& board, const driver_t& driver);

bool format_ip(char* buf, const size_t len, const uint32_t addr);  // addr is in network byte order

// wifi.cpp
bool start_station(const config_t& cfg, const board_config_t& board);
bool start_access_point(const config_t& cfg, const board_config_t& board);
void stop_wifi();
bool is_station_connected();
bool wifi_ip(uint32_t& addr);  // Network byte order
uint8_t wifi_clients();

// ntp.cpp
constexpr size_t NTP_PACKET_SIZE{48};
// The server sends the cookie back, so a reply to something else can be told apart
void build_ntp_request(uint8_t (&packet)[NTP_PACKET_SIZE], const uint64_t cookie);
// unix_us is the time at the arrival of the reply, in microseconds since 1970
bool parse_ntp_reply(int64_t& unix_us, const uint8_t* packet, const size_t len, const uint64_t cookie,
                     const uint32_t round_trip_us);

// ethernet.cpp
bool start_ethernet(const config_t& cfg, const board_config_t& board);
void stop_ethernet();
bool is_ethernet_connected();
bool ethernet_ip(uint32_t& addr);  // Network byte order

}  // namespace detail
//! @endcond
}  // namespace net
}  // namespace utility
}  // namespace m5
#endif
