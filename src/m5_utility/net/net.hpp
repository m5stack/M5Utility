/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
/*!
  @file net.hpp
  @brief Opt-in network connection helpers (wired Ethernet / Wi-Fi station / access point)

  @details
  Used by the examples of M5Unit-*, and free to use in your own sketches and applications. The code is the same on
  Arduino and ESP-IDF. If you need finer control (power saving, roaming, enterprise authentication etc.), use
  esp_wifi / esp_eth directly.

  @code
  #include <M5Unified.h>
  #include <M5Utility.h>
  #include <m5_utility/net/net.hpp>
  namespace net = m5::utility::net;

  net::config_t cfg{};
  cfg.useStation("ssid", "password");
  if (net::begin(cfg)) {
      char ip[net::IP_LENGTH]{};
      net::ip(ip, sizeof(ip));
  }
  @endcode
  For an access point call useAccessPoint() instead. With both, it opens the access point if it cannot connect.

  @note M5Utility.h does not include this header.
  @note With M5Unified, include <M5Unified.h> BEFORE this header on any board: the same code then builds on ESP32-P4
  (Tab5, CoreP4X) as well, where begin(const config_t&) looks up the board with it (M5GFX 0.2.28 or later). Without
  M5Unified, only ESP32-P4 needs the settings of the board: begin(const config_t&, const board_config_t&).
  @note Do not use <WiFi.h> or <ETH.h> to connect as well. Servers and clients on top of the connection (WebServer,
  esp_http_server, sockets etc.) are fine.
  @note The reason of a failure is in the log. Build with M5_LOG_LEVEL=2 or more to see it (without M5_LOG_LEVEL,
  CORE_DEBUG_LEVEL counts: "Core Debug Level" of Arduino IDE). NDEBUG turns the log off.

  @par More
  docs/network.md of the repository describes what each board needs (Tab5 and IPv6 need settings on ESP-IDF), how IPv4
  and IPv6 are chosen, and what to check if it does not work.
*/
#ifndef M5_UTILITY_NET_NET_HPP
#define M5_UTILITY_NET_NET_HPP

#include <cstddef>
#include <cstdint>

#if defined(ESP_PLATFORM)
#include <sdkconfig.h>
#endif

namespace m5 {
namespace utility {
/*!
  @namespace net
  @brief Network connection helpers
 */
namespace net {

//! @brief How the board is connected
enum class Mode : uint8_t {
    None,         //!< Not connected
    Ethernet,     //!< Wired Ethernet
    Station,      //!< Wi-Fi station
    AccessPoint,  //!< Wi-Fi access point
};

//! @brief The kind of an address
enum class Family : uint8_t {
    Any,   //!< The preferred one if there is one, or else the other
    IPv4,  //!< Only IPv4
    IPv6,  //!< Only IPv6
};

//! @brief Which Wi-Fi band a station uses. Only ESP32-C5 has 5 GHz
enum class Band : uint8_t {
    Any,         //!< The access point that is found first, in either band
    Prefer5GHz,  //!< 5 GHz if the access point is there, unless it is more than 20 dB weaker than 2.4 GHz. It scans
                 //!< all the channels first (ESP32-C5: 13 seconds or more). Like Any on the chips without 5 GHz
    Only2_4GHz,  //!< 2.4 GHz only. Does not wait for the scan of 5 GHz
    Only5GHz,    //!< 5 GHz only. begin() fails on the chips without 5 GHz
};

constexpr size_t IP_LENGTH{46};  //!< Enough for any address as a string, including the terminator

#if defined(CONFIG_SOC_WIFI_SUPPORT_5G)
// ESP32-C5: if the first scan misses the access point, it scans all the channels of both bands first (about 12 seconds
// in Japan with the default settings of ESP-IDF)
constexpr uint32_t DEFAULT_STATION_TIMEOUT_MS{40000};  //!< Initial value of config_t::station_timeout_ms
#else
constexpr uint32_t DEFAULT_STATION_TIMEOUT_MS{20000};  //!< Initial value of config_t::station_timeout_ms
#endif

/*!
  @struct config_t
  @brief What begin() tries, in the order of wired Ethernet, station and access point
 */
struct config_t {
    bool ethernet{true};                      //!< Try wired Ethernet on the boards that have it
    uint32_t ethernet_link_timeout_ms{5000};  //!< How long to wait for the link (is a cable connected?)
    uint32_t ethernet_ip_timeout_ms{10000};   //!< How long to wait for an address after the link is up
    //! How long to wait for the station to connect and get an address (40 seconds on chips with 5 GHz)
    uint32_t station_timeout_ms{DEFAULT_STATION_TIMEOUT_MS};
    /*!
      Use IPv6 if the network has both, or IPv4 if no IPv6 address arrives within 10 seconds. A network with IPv4 only
      takes that much longer. An IPv6 address does not mean that the Internet can be reached with it
     */
    bool prefer_ipv6{};
    Band wifi_band{Band::Any};  //!< Which band the station uses. The access point is always on 2.4 GHz

    ///@name Set by useStation() and useAccessPoint()
    ///@note The strings have room for one more character than is valid, so that a too long one can be detected
    ///@{
    bool use_station{};
    bool use_access_point{};
    char station_ssid[34]{};
    char station_password[66]{};
    char access_point_ssid[34]{};
    char access_point_password[66]{};
    uint8_t access_point_channel{1};
    uint8_t access_point_max_clients{4};
    ///@}
    //! Set by setAccessPointAddress(). Empty for the default of ESP-IDF (192.168.4.1)
    char access_point_address[17]{};

    /*!
      @brief Try to connect as a Wi-Fi station
      @param ssid SSID (up to 32 characters). Null or empty to use the config that the Wi-Fi driver has stored, such as
      the one that WiFi.begin() of Arduino saves. That config is used as it is, unless wifi_band is other than Any
      (ESP32-C5: its scan settings are then changed)
      @note begin() does not store the config in the Wi-Fi driver. To connect to the same network after a restart, save
      the SSID and the password in the storage of the application. On ESP32-P4 the driver keeps running, so until a
      restart an empty SSID uses the config of the last begin()
      @param password Password. Null or empty for an open network
     */
    void useStation(const char* ssid, const char* password);
    /*!
      @brief Open a Wi-Fi access point if nothing else is connected
      @param ssid SSID (1 to 32 characters)
      @param password Password (8 to 63 characters). Null or empty for an open network
      @param channel Channel (1 to 13)
      @param max_clients How many stations can connect (1 to 10)
     */
    void useAccessPoint(const char* ssid, const char* password, const uint8_t channel = 1,
                        const uint8_t max_clients = 4);
    /*!
      @brief The IPv4 address of the access point, instead of 192.168.4.1 of ESP-IDF
      @param address Such as "10.10.0.1". The netmask is 255.255.255.0, and the stations get their addresses from the
      same /24. Null or empty for the default
     */
    void setAccessPointAddress(const char* address);
};

/*!
  @struct board_config_t
  @brief What begin() has to know about the board
  @note boardConfig(), boardConfigTab5() or boardConfigCoreP4X() fills this in. The initial values are for a chip with
  Wi-Fi
 */
struct board_config_t {
    bool has_wifi{true};                             //!< False not to try Wi-Fi
    int8_t sdio[7]{-1, -1, -1, -1, -1, -1, -1};      //!< CLK, CMD, D0, D1, D2, D3, RESET of ESP-Hosted. -1: leave as is
    bool has_ethernet{};                             //!< True if there is a PHY on the RMII pins
    int8_t eth_mdc{-1};                              //!< MDC of the PHY
    int8_t eth_mdio{-1};                             //!< MDIO of the PHY
    int8_t eth_reset{-1};                            //!< Reset of the PHY. -1 if it is not connected
    int8_t eth_rmii[7]{-1, -1, -1, -1, -1, -1, -1};  //!< REF_CLK, TX_EN, TXD0, TXD1, CRS_DV, RXD0, RXD1
    int32_t eth_phy_addr{-1};                        //!< -1 to detect
};

/*!
  @brief Connect with the first transport that works
  @param cfg What to try
  @param board Board dependent settings
  @return True if connected. False if nothing works, or cfg is invalid
  @note Blocks until connected, up to the sum of the timeouts
  @warning If the NVS partition has no free pages, or holds data of a newer version of NVS, the whole partition is
  erased before it is initialized, as the Arduino core does at startup. What the application has stored there is lost
 */
bool begin(const config_t& cfg, const board_config_t& board);
/*!
  @brief Disconnect. begin() can be called again
  @note Close the sockets, and stop the servers and clients that use the connection first. Data that they have not read
  belongs to the network interface, which goes away here
 */
void end();
//! @brief The transport in use
Mode mode();
/*!
  @brief Does the network hold an address now?
  @return True in access point mode, and for a station or Ethernet that holds an address. False when not started, and
  once the driver reports that the link or the address is lost
  @note It follows the reports of the driver and does not test the network: it stays true while nothing is reported,
  e.g. when the ESP32-C6 that runs Wi-Fi for an ESP32-P4 stops answering, or when an IPv6 address expires. To notice
  that, count the failures of your own traffic
 */
bool isConnected();
/*!
  @brief Gets the own address as a string
  @param[out] buf Output buffer. Empty if there is no such address, or it does not fit
  @param len Size of buf (IP_LENGTH is enough for any address)
  @param family Which address, if there is one of each kind
  @return True if there is an address and it fits
  @note An IPv6 address comes without brackets. A URL needs them: http://[2001:db8::1234]/
 */
bool ip(char* buf, const size_t len, const Family family = Family::Any);
//! @brief How many stations are connected to the access point (0 in the other modes)
uint8_t clients();

/*!
  @brief The settings of Tab5, for a build without M5Unified
  @note Wi-Fi is done by the ESP32-C6 on the board. On Arduino this gives its SDIO pins, which M5.begin() sets
  otherwise. On ESP-IDF the pins come from sdkconfig (docs/network.md), and these are not used
 */
board_config_t boardConfigTab5();

/*!
  @brief The settings of CoreP4X, for a build without M5Unified
  @warning The PHY of wired Ethernet is on the shared 3.3 V rail, which is off after power on. M5.begin() turns it on.
  Without M5Unified the application has to do that before net::begin(): set gpio12 of the I/O expander M5IOE1 on the
  internal I2C bus to output, push-pull, high. Otherwise net::begin() fails, unless the rail is still on from an
  earlier firmware
  @note Only wired Ethernet, because Wi-Fi needs an add-on board. With that, set has_wifi to true:
  @code
  auto board     = net::boardConfig();  // Or boardConfigCoreP4X()
  board.has_wifi = true;                // Only if the add-on board (ESP32-C6) is there
  net::begin(cfg, board);
  @endcode
  On ESP-IDF, the SDIO pins of the add-on board have to be set in sdkconfig as well (docs/network.md)
  @warning Do not set has_wifi without the add-on board: each attempt takes 3.5 seconds and about 9 KB of memory that is
  not given back (sdmmc_card_init() of ESP-IDF 5.5 and 6.1, fixed in its master branch)
 */
board_config_t boardConfigCoreP4X();

// Only ESP32-P4 depends on the board
#if defined(__M5UNIFIED_HPP__) || !defined(CONFIG_IDF_TARGET_ESP32P4)
/*!
  @brief Gets the settings of the board
  @note On ESP32-P4 this needs M5Unified, which detects the board: include <M5Unified.h> BEFORE this header, and call
  M5.begin() first. Does not exist otherwise
 */
inline board_config_t boardConfig()
{
#if defined(CONFIG_IDF_TARGET_ESP32P4)
    board_config_t board{};
    switch (M5.getBoard()) {
        case m5::board_t::board_M5Tab5:
        case m5::board_t::board_M5Tab5X:
            // M5.begin() (Arduino) or the ESP-Hosted preset (ESP-IDF) has set the SDIO pins
            break;
        case m5::board_t::board_M5CoreP4X:
            return boardConfigCoreP4X();
        default:
            // ESP32-P4 has no radio, and where the companion chip is (if any) is not known
            board.has_wifi = false;
            break;
    }
    return board;
#else
    return board_config_t{};
#endif
}

//! @brief Connect with the settings of boardConfig(). @sa begin(const config_t&, const board_config_t&)
inline bool begin(const config_t& cfg)
{
    return begin(cfg, boardConfig());
}
#endif

}  // namespace net
}  // namespace utility
}  // namespace m5
#endif
