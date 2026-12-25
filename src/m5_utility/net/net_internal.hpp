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

//! @cond INTERNAL

#include "net.hpp"
#include "../compatibility_feature.hpp"
#include "../log/library_log.hpp"

#if defined(ESP_PLATFORM)
#include <sdkconfig.h>
#include <soc/soc_caps.h>
#include <esp_idf_version.h>
#endif

// Either family will do. The option to leave IPv4 out does not exist before ESP-IDF 5.1
#if defined(ESP_PLATFORM)
#if ESP_IDF_VERSION < ESP_IDF_VERSION_VAL(5, 1, 0) || defined(CONFIG_LWIP_IPV4)
#define M5UTILITY_NET_HAS_IPV4 1
#endif
#endif
#if !defined(M5UTILITY_NET_HAS_IPV4)
#define M5UTILITY_NET_HAS_IPV4 0
#endif

// Without the autoconfiguration there are no addresses to wait for (ESP-IDF: off unless the project turns it on)
#if defined(CONFIG_LWIP_IPV6) && defined(CONFIG_LWIP_IPV6_AUTOCONFIG)
#define M5UTILITY_NET_HAS_IPV6 1
#else
#define M5UTILITY_NET_HAS_IPV6 0
#endif

#define M5UTILITY_NET_HAS_IP (M5UTILITY_NET_HAS_IPV4 || M5UTILITY_NET_HAS_IPV6)

#if defined(CONFIG_SOC_WIFI_SUPPORT_5G)
#define M5UTILITY_NET_HAS_5GHZ 1
#else
#define M5UTILITY_NET_HAS_5GHZ 0
#endif

// A component can be missing from an ESP-IDF build that limits COMPONENTS, hence the header checks.
// SOC_WIFI_SUPPORTED does not exist in ESP-IDF 4.4 (Arduino-ESP32 2.x), which has CONFIG_ESP32_WIFI_ENABLED.
// ESP32-P4 has esp_wifi.h even without a radio, so the header alone says nothing.
#if M5UTILITY_NET_HAS_IP && \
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
#if M5UTILITY_NET_HAS_IP && defined(CONFIG_IDF_TARGET_ESP32P4)
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 4, 0) && defined(CONFIG_ETH_USE_ESP32_EMAC) && \
    __has_include(<esp_eth.h>) && __has_include(<nvs_flash.h>)
#define M5UTILITY_NET_HAS_ETHERNET 1
#endif
#endif
#if !defined(M5UTILITY_NET_HAS_ETHERNET)
#define M5UTILITY_NET_HAS_ETHERNET 0
#endif

// Does not need the autoconfiguration: the application can have set the address
#if M5UTILITY_NET_HAS_IPV4 || defined(CONFIG_LWIP_IPV6)
#if __has_include(<esp_netif.h>) && __has_include(<lwip/sockets.h>)
#define M5UTILITY_NET_HAS_NTP 1
#endif
#endif
#if !defined(M5UTILITY_NET_HAS_NTP)
#define M5UTILITY_NET_HAS_NTP 0
#endif

#if M5UTILITY_NET_HAS_WIFI || M5UTILITY_NET_HAS_ETHERNET
#include <esp_err.h>
#include <esp_netif.h>
#endif

namespace m5 {
namespace utility {
namespace net {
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
bool prefers_ipv6();  // As in the last begin()

// The transports as functions, so that the order can be tested without hardware
struct driver_t {
    bool (*start_ethernet)(const config_t&, const board_config_t&);
    void (*stop_ethernet)();
    bool (*start_station)(const config_t&, const board_config_t&);
    bool (*start_access_point)(const config_t&, const board_config_t&);
    void (*stop_wifi)();
};
Mode try_in_order(const config_t& cfg, const board_config_t& board, const driver_t& driver);

// address.cpp
bool format_ip(char* buf, const size_t len, const uint32_t addr);  // addr is in network byte order
bool parse_ipv4(const char* text, uint32_t& address);  // Dotted decimal only. address is in network byte order

struct ipv6_t {
    uint8_t bytes[16];  // Network byte order
};
enum class Ipv6Kind : uint8_t { None, UniqueLocal, Global };  // Link-local and all the others are None
Ipv6Kind ipv6_kind(const ipv6_t& address);
bool format_ipv6(char* buf, const size_t len, const ipv6_t& address);  // As in RFC 5952

// What has arrived since the link is up
struct progress_t {
    bool ipv4;
    Ipv6Kind ipv6;
    bool dns;                // A DNS server with an IPv6 address is known, which does not need IPv4
    bool ipv4_dns;           // One with an IPv4 address. DHCP sets it 1 to 2 seconds before the own address
    uint32_t since_ipv4_ms;  // Valid if there is an IPv4 address
    uint32_t since_ipv6_ms;  // Valid if there is an IPv6 address
};
// How long one family waits for the other. Measured on Wi-Fi: up to 4.6 seconds apart, and lwIP asks the router again
// only every 4 seconds if a packet gets lost
constexpr uint32_t FAMILY_WAIT_MS{10000};
// How long IPv6 is alone before it asks for a DNS server, if IPv4 is preferred
constexpr uint32_t DHCP6_DELAY_MS{1000};
// Is that enough to call it connected? can_ipv4 and can_ipv6 are false if such an address never comes in this build
bool is_complete(const progress_t& p, const bool prefer_ipv6, const bool can_ipv4, const bool can_ipv6);
// Which family to try first. Returns how many of them there are
size_t family_order(Family (&families)[2], const bool prefer_ipv6, const bool has_ipv4, const bool has_ipv6);

// The own addresses of one transport. The event task writes them, any task reads them. They are copies, because end()
// can destroy the interface while another task asks for the address
class AddressState {
public:
    void clear();
    void setIpv4(const uint32_t address);  // Network byte order, 0 if it is lost
    void addIpv6(const ipv6_t& address);   // Keeps the latest global and the latest unique local one
    bool any() const;
    // Writes an empty string if there is no such address, or it does not fit
    bool get(char* buf, const size_t len, const Family family, const bool prefer_ipv6) const;
    progress_t progress(const bool dns, const bool ipv4_dns = false) const;

private:
    struct {
        uint32_t ipv4{};
        ipv6_t global{};
        ipv6_t unique_local{};
        bool has_global{};
        bool has_unique_local{};
        // When the first one of each arrived
        elapsed_time_t ipv4_at{};
        elapsed_time_t global_at{};
        elapsed_time_t unique_local_at{};
    } _data{};
};
// False if there is no address at all in time. An address of the other family will do then
// request_dns is called if it is time for start_dhcp6(), until it returns true
bool wait_for_address(const AddressState& state, const bool prefer_ipv6, const uint32_t timeout_ms,
                      bool (*request_dns)() = nullptr);
// Is it time for DHCPv6, to get a DNS server? Not with IPv4, because the answer would replace the servers of that
bool wants_dhcp6(const progress_t& p, const bool prefer_ipv6, const bool can_ipv4);
#if M5UTILITY_NET_HAS_WIFI || M5UTILITY_NET_HAS_ETHERNET
// When the link is up. The addresses arrive with IP_EVENT_GOT_IP6
void start_ipv6(esp_netif_t* netif);
// IP_EVENT_GOT_IP6. Ignores the other interfaces
void receive_ipv6(AddressState& state, const esp_netif_t* netif, const void* event_data);
// The address came with DHCP, and the DNS servers with it
void receive_ipv4(AddressState& state, const uint32_t address);
// The IPv4 address is gone, but not the link
void lose_ipv4(AddressState& state);
// When the link is lost
void lose_addresses(AddressState& state);
#endif

// dns.cpp
// lwIP has one table of DNS servers for both families. Each DHCP reply and router advertisement writes from its first
// place on, over the servers of the other family. The functions below put them in order again
struct dns_server_t {
    Family family;      // Any: empty
    uint32_t words[4];  // IPv4 uses only the first one
    uint8_t zone;       // IPv6: the interface of a link-local address
};
// learned: the IPv4 servers that came with the address. Returns true if the table has changed. Does nothing if there is
// another IPv4 server in it, because only the application can have set that
bool arrange_dns(dns_server_t* table, const size_t count, const dns_server_t* learned, const size_t learned_count,
                 const bool prefer_ipv6);

#if M5UTILITY_NET_HAS_WIFI || M5UTILITY_NET_HAS_ETHERNET || M5UTILITY_NET_HAS_NTP
// Waits until function is done. The functions of lwIP have to be called in its own task. False if it was not called
bool run_in_tcpip(void (*function)(void*), void* arg);
#endif
struct dns_families_t {
    bool ipv4;
    bool ipv6;
    bool any;  // A server in any place, the fallback included
};
bool is_stack_initialized();  // Has begin() initialized the network stack?
dns_families_t find_dns();    // What kinds of servers are set? None before begin()
void remember_ipv4_dns();     // When the IPv4 address has arrived
// The IPv4 address is gone, and with it the way to those servers
void forget_ipv4_dns();
void keep_dns_order(const bool prefer_ipv6);  // Before names are resolved
void forget_dns();                            // When the connection is lost
#if M5UTILITY_NET_HAS_WIFI || M5UTILITY_NET_HAS_ETHERNET
// Asks for DNS servers if the router says that there are some. One interface at a time. Does nothing without
// CONFIG_LWIP_IPV6_DHCP6
void start_dhcp6(esp_netif_t* netif);
void stop_dhcp6();  // Before the interface goes away
#endif

// wifi.cpp
bool start_station(const config_t& cfg, const board_config_t& board);
bool start_access_point(const config_t& cfg, const board_config_t& board);
// The application can change the address of the access point with the API of ESP-IDF: read it again
void refresh_access_point_ip();
void stop_wifi();
bool is_station_connected();
bool wifi_ip(char* buf, const size_t len, const Family family, const bool prefer_ipv6);
uint8_t wifi_clients();

// ntp.cpp
constexpr size_t NTP_PACKET_SIZE{48};
// The server sends the cookie back, so a reply to something else can be told apart
void build_ntp_request(uint8_t (&packet)[NTP_PACKET_SIZE], const uint64_t cookie);
// unix_us is the time at the arrival of the reply, in microseconds since 1970
bool parse_ntp_reply(int64_t& unix_us, const uint8_t* packet, const size_t len, const uint64_t cookie,
                     const uint32_t round_trip_us);
// Kiss-o'-Death: the server says not to ask it (code is DENY, RSTR or RATE)
bool is_kiss_of_death(char (&code)[5], const uint8_t* packet, const size_t len, const uint64_t cookie);

// ethernet.cpp
bool start_ethernet(const config_t& cfg, const board_config_t& board);
void stop_ethernet();
bool is_ethernet_connected();
bool ethernet_ip(char* buf, const size_t len, const Family family, const bool prefer_ipv6);

}  // namespace detail
}  // namespace net
}  // namespace utility
}  // namespace m5
//! @endcond
#endif
