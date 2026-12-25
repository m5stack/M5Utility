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

#include <atomic>
#include <cctype>
#include <cstring>

#if M5UTILITY_NET_HAS_WIFI || M5UTILITY_NET_HAS_ETHERNET
#include <esp_event.h>
#include <esp_netif.h>
#include <nvs_flash.h>
#endif

namespace {

constexpr size_t SSID_MAX{32};
constexpr size_t PASSPHRASE_MIN{8};
constexpr size_t PASSPHRASE_MAX{63};
constexpr size_t KEY_LENGTH{64};  // The key itself in hexadecimal, instead of a passphrase
constexpr uint8_t CHANNEL_MAX{13};
constexpr uint8_t CLIENTS_MAX{10};

std::atomic<m5::utility::net::Mode> current_mode{m5::utility::net::Mode::None};
std::atomic<bool> prefer_ipv6{false};        // As in the last begin()
std::atomic<bool> stack_initialized{false};  // esp_netif_init() has been done, so the task of lwIP runs

// A string that does not fit fills dst up to the end, which is longer than any valid one
template <size_t N>
void copy_string(char (&dst)[N], const char* src)
{
    std::memset(dst, 0, N);
    for (size_t i = 0; src && i + 1 < N && src[i]; ++i) {
        dst[i] = src[i];
    }
}

// The application may fill the strings itself. Without the null character, reading for the length goes past the end
template <size_t N>
bool is_terminated(const char (&text)[N])
{
    return std::memchr(text, '\0', N) != nullptr;
}

bool is_valid_passphrase(const char* password)
{
    const size_t len = std::strlen(password);
    return len == 0 || (len >= PASSPHRASE_MIN && len <= PASSPHRASE_MAX);
}

bool is_key(const char* password)
{
    if (std::strlen(password) != KEY_LENGTH) {
        return false;
    }
    for (const char* p = password; *p; ++p) {
        if (!std::isxdigit(static_cast<unsigned char>(*p))) {
            return false;
        }
    }
    return true;
}

// A host in its /24 that is not loopback, multicast or reserved
bool is_valid_access_point_address(const char* text)
{
    uint32_t address{};
    if (!m5::utility::net::detail::parse_ipv4(text, address)) {
        return false;
    }
    uint8_t b[4]{};
    std::memcpy(b, &address, sizeof(b));
    return b[0] != 0 && b[0] != 127 && b[0] < 224 && b[3] != 0 && b[3] != 255;
}

}  // namespace

namespace m5 {
namespace utility {
namespace net {

void config_t::useStation(const char* ssid, const char* password)
{
    use_station = true;
    copy_string(station_ssid, ssid);
    copy_string(station_password, password);
}

void config_t::useAccessPoint(const char* ssid, const char* password, const uint8_t channel, const uint8_t max_clients)
{
    use_access_point = true;
    copy_string(access_point_ssid, ssid);
    copy_string(access_point_password, password);
    access_point_channel     = channel;
    access_point_max_clients = max_clients;
}

void config_t::setAccessPointAddress(const char* address)
{
    copy_string(access_point_address, address);
}

board_config_t boardConfigTab5()
{
    constexpr int8_t sdio[7]{12, 13, 11, 10, 9, 8, 15};
    board_config_t board{};
    for (int i = 0; i < 7; ++i) {
        board.sdio[i] = sdio[i];
    }
    return board;
}

board_config_t boardConfigCoreP4X()
{
    constexpr int8_t sdio[7]{43, 44, 45, 46, 47, 48, 42};
    constexpr int8_t rmii[7]{32, 33, 41, 35, 28, 29, 30};
    board_config_t board{};
    for (int i = 0; i < 7; ++i) {
        board.sdio[i]     = sdio[i];
        board.eth_rmii[i] = rmii[i];
    }
    board.has_wifi     = false;
    board.has_ethernet = true;
    board.eth_mdc      = 31;
    board.eth_mdio     = 36;
    board.eth_reset    = 52;
    board.eth_phy_addr = 1;
    return board;
}

/// @cond
namespace detail {

bool prefers_ipv6()
{
    return prefer_ipv6;
}

bool is_stack_initialized()
{
    return stack_initialized;
}

bool is_valid_config(const config_t& cfg)
{
    if (cfg.use_station) {
        if (!is_terminated(cfg.station_ssid) || !is_terminated(cfg.station_password)) {
            M5_LIB_LOGE("Station: the SSID and the password have to end with a null character");
            return false;
        }
        if (std::strlen(cfg.station_ssid) > SSID_MAX) {
            M5_LIB_LOGE("Station: the SSID is longer than 32 characters");
            return false;
        }
        if (!is_valid_passphrase(cfg.station_password) && !is_key(cfg.station_password)) {
            M5_LIB_LOGE("Station: the password has to be 8 to 63 characters (or a key of 64 hexadecimal digits)");
            return false;
        }
        if (cfg.wifi_band == Band::Only5GHz && !M5UTILITY_NET_HAS_5GHZ) {
            M5_LIB_LOGE("Station: this chip has no 5 GHz");
            return false;
        }
    }
    if (cfg.use_access_point) {
        if (!is_terminated(cfg.access_point_ssid) || !is_terminated(cfg.access_point_password) ||
            !is_terminated(cfg.access_point_address)) {
            M5_LIB_LOGE("Access point: the SSID, the password and the address have to end with a null character");
            return false;
        }
        const size_t len = std::strlen(cfg.access_point_ssid);
        if (len == 0 || len > SSID_MAX) {
            M5_LIB_LOGE("Access point: the SSID has to be 1 to 32 characters");
            return false;
        }
        if (!is_valid_passphrase(cfg.access_point_password)) {
            M5_LIB_LOGE("Access point: the password has to be 8 to 63 characters");
            return false;
        }
        if (cfg.access_point_channel == 0 || cfg.access_point_channel > CHANNEL_MAX) {
            M5_LIB_LOGE("Access point: the channel has to be 1 to 13");
            return false;
        }
        if (cfg.access_point_max_clients == 0 || cfg.access_point_max_clients > CLIENTS_MAX) {
            M5_LIB_LOGE("Access point: the number of clients has to be 1 to 10");
            return false;
        }
        if (cfg.access_point_address[0] && !is_valid_access_point_address(cfg.access_point_address)) {
            M5_LIB_LOGE("Access point: the address has to be an IPv4 address of a host, such as 10.10.0.1");
            return false;
        }
    }
    return true;
}

Mode try_in_order(const config_t& cfg, const board_config_t& board, const driver_t& driver)
{
    const bool try_ethernet = cfg.ethernet && board.has_ethernet;
    if (!try_ethernet && !cfg.use_station && !cfg.use_access_point) {
        M5_LIB_LOGE("Nothing to try: call useStation() or useAccessPoint()");
    }
    if (try_ethernet) {
        if (driver.start_ethernet(cfg, board)) {
            return Mode::Ethernet;
        }
        driver.stop_ethernet();
    }
    if ((cfg.use_station || cfg.use_access_point) && !board.has_wifi) {
        M5_LIB_LOGW("Wi-Fi is not tried: board_config_t::has_wifi is false (CoreP4X: set it if the add-on is there)");
    }
    if (cfg.use_station && board.has_wifi) {
        if (driver.start_station(cfg, board)) {
            return Mode::Station;
        }
        driver.stop_wifi();
    }
    if (cfg.use_access_point && board.has_wifi) {
        if (driver.start_access_point(cfg, board)) {
            return Mode::AccessPoint;
        }
        driver.stop_wifi();
    }
    return Mode::None;
}

bool initialize_stack()
{
#if M5UTILITY_NET_HAS_WIFI || M5UTILITY_NET_HAS_ETHERNET
    // Wi-Fi keeps its calibration data and the station config in NVS. These two errors mean that the partition has
    // to be erased before it can be used at all; with any other error the content is left alone
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        err = nvs_flash_erase();
        if (err == ESP_OK) {
            err = nvs_flash_init();
        }
    }
    if (err != ESP_OK) {
        M5_LIB_LOGE("nvs_flash_init: %s", esp_err_to_name(err));
        return false;
    }
    // ESP_ERR_INVALID_STATE: the application (or the Arduino core) has done it already
    err = esp_netif_init();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        M5_LIB_LOGE("esp_netif_init: %s", esp_err_to_name(err));
        return false;
    }
    stack_initialized = true;

    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        M5_LIB_LOGE("esp_event_loop_create_default: %s", esp_err_to_name(err));
        return false;
    }
    return true;
#elif defined(ESP_PLATFORM) && !M5UTILITY_NET_HAS_IP
    M5_LIB_LOGE("Without IPv4, this needs CONFIG_LWIP_IPV6 and CONFIG_LWIP_IPV6_AUTOCONFIG");
    return false;
#else
    M5_LIB_LOGE("Not supported on this target");
    return false;
#endif
}

}  // namespace detail
/// @endcond

bool begin(const config_t& cfg, const board_config_t& board)
{
    end();
    if (!detail::is_valid_config(cfg) || !detail::initialize_stack()) {
        return false;
    }
    prefer_ipv6 = cfg.prefer_ipv6;
    if (cfg.prefer_ipv6 && !M5UTILITY_NET_HAS_IPV6) {
        M5_LIB_LOGW("prefer_ipv6 is ignored: this build has no IPv6 (CONFIG_LWIP_IPV6, CONFIG_LWIP_IPV6_AUTOCONFIG)");
    }
    const detail::driver_t driver{detail::start_ethernet, detail::stop_ethernet, detail::start_station,
                                  detail::start_access_point, detail::stop_wifi};
    current_mode = detail::try_in_order(cfg, board, driver);
    if (current_mode == Mode::None) {
        M5_LIB_LOGE("Failed to connect");
        return false;
    }
    if (current_mode != Mode::AccessPoint) {
        detail::keep_dns_order(cfg.prefer_ipv6);
        char ipv4[IP_LENGTH]{};
        const detail::dns_families_t dns = detail::find_dns();
        if (!ip(ipv4, sizeof(ipv4), Family::IPv4) && !dns.ipv6) {
            M5_LIB_LOGW("No DNS server: names cannot be resolved (CONFIG_LWIP_IPV6_RDNSS_MAX_DNS_SERVERS?)");
        } else if (!dns.any) {
            // ESP-IDF keeps the last place for a fallback, and the DHCP client does not write there
            M5_LIB_LOGW("No DNS server: names cannot be resolved (CONFIG_LWIP_DNS_MAX_SERVERS must be 2 or more)");
        }
    }
    return true;
}

void end()
{
    switch (current_mode.exchange(Mode::None)) {
        case Mode::Ethernet:
            detail::stop_ethernet();
            break;
        case Mode::Station:
        case Mode::AccessPoint:
            detail::stop_wifi();
            break;
        default:
            break;
    }
}

Mode mode()
{
    return current_mode;
}

bool isConnected()
{
    switch (mode()) {
        case Mode::Ethernet:
            return detail::is_ethernet_connected();
        case Mode::Station:
            return detail::is_station_connected();
        case Mode::AccessPoint:
            return true;
        default:
            return false;
    }
}

bool ip(char* buf, const size_t len, const Family family)
{
    if (buf && len) {
        buf[0] = '\0';
    }
    switch (mode()) {
        case Mode::Ethernet:
            return detail::ethernet_ip(buf, len, family, prefer_ipv6);
        case Mode::Station:
            return detail::wifi_ip(buf, len, family, prefer_ipv6);
        case Mode::AccessPoint:
            detail::refresh_access_point_ip();
            return detail::wifi_ip(buf, len, family, prefer_ipv6);
        default:
            return false;
    }
}

uint8_t clients()
{
    return mode() == Mode::AccessPoint ? detail::wifi_clients() : 0;
}

}  // namespace net
}  // namespace utility
}  // namespace m5
