/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
/*
  Connection tests of the network helpers on hardware
*/
#include <gtest/gtest.h>
#include <M5Unified.h>
#include <M5Utility.h>
#include <m5_utility/net/net.hpp>
#include <m5_utility/net/ntp.hpp>

#include <esp_event.h>
#include <esp_netif.h>
#include <esp_wifi.h>
#include <lwip/dns.h>
#include <lwip/ip4_addr.h>
#include <lwip/netdb.h>
#include <lwip/sockets.h>
#include <nvs.h>
#include <nvs_flash.h>

#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>

#include <sys/time.h>

#if !defined(M5UTILITY_TEST_SSID)
#define M5UTILITY_TEST_SSID ""
#endif
#if !defined(M5UTILITY_TEST_PASS)
#define M5UTILITY_TEST_PASS ""
#endif
// CoreP4X: "1" with a LAN cable to a router, "0" without a cable
#if !defined(M5UTILITY_TEST_LAN_CABLE)
#define M5UTILITY_TEST_LAN_CABLE ""
#endif
// "1" if the test network gives global or unique local IPv6 addresses (and IPv4 addresses as well)
#if !defined(M5UTILITY_TEST_IPV6)
#define M5UTILITY_TEST_IPV6 ""
#endif
// The bands of the test network: "2.4" (also if empty), "5", or "2.4+5" for the same SSID in both
#if !defined(M5UTILITY_TEST_BANDS)
#define M5UTILITY_TEST_BANDS ""
#endif

// "1" if the test network reaches the Internet over IPv6
#if !defined(M5UTILITY_TEST_IPV6_INTERNET)
#define M5UTILITY_TEST_IPV6_INTERNET ""
#endif

// The servers that the tests reach on the Internet. Empty for the default in brackets.
// Set them where the default cannot be reached (www.google.com from mainland China, say)
// A host name for HTTP over IPv4 [m5stack.com]
#if !defined(M5UTILITY_TEST_HTTP_HOST)
#define M5UTILITY_TEST_HTTP_HOST ""
#endif
// A host name for HTTP over IPv6: it needs an AAAA record [www.google.com]
#if !defined(M5UTILITY_TEST_HTTP_HOST_IPV6)
#define M5UTILITY_TEST_HTTP_HOST_IPV6 ""
#endif
// The IPv6 address of an NTP server [2606:4700:f1::1, time.cloudflare.com]
#if !defined(M5UTILITY_TEST_NTP_IPV6)
#define M5UTILITY_TEST_NTP_IPV6 ""
#endif
// "1": the CoreP4X has the add-on board for Wi-Fi (Stamp-AddOn C6 For P4)
#if !defined(M5UTILITY_TEST_ADDON)
#define M5UTILITY_TEST_ADDON ""
#endif

namespace net = m5::utility::net;
using net::Mode;

namespace {

constexpr char AP_SSID[]{"M5Utility-test"};
constexpr char AP_PASS[]{"m5utility"};

const char* or_default(const char* const value, const char* const fallback)
{
    return value[0] ? value : fallback;
}

const char* const http_host      = or_default(M5UTILITY_TEST_HTTP_HOST, "m5stack.com");
const char* const http_host_ipv6 = or_default(M5UTILITY_TEST_HTTP_HOST_IPV6, "www.google.com");
const char* const ntp_ipv6       = or_default(M5UTILITY_TEST_NTP_IPV6, "2606:4700:f1::1");

// begin() with the settings of the board, and with Wi-Fi on the add-on board of CoreP4X
bool begin_net(const net::config_t& cfg)
{
    net::board_config_t board = net::boardConfig();
    if (std::strcmp(M5UTILITY_TEST_ADDON, "1") == 0) {
        board.has_wifi = true;
    }
    return net::begin(cfg, board);
}

net::config_t access_point_config()
{
    net::config_t cfg{};
    cfg.useAccessPoint(AP_SSID, AP_PASS);
    cfg.ethernet = false;  // CoreP4X with a cable would connect over Ethernet instead
    return cfg;
}

void expect_not_connected()
{
    char buf[16]{};
    EXPECT_EQ(net::mode(), Mode::None);
    EXPECT_FALSE(net::isConnected());
    EXPECT_FALSE(net::ip(buf, sizeof(buf)));
    EXPECT_EQ(net::clients(), 0U);
}

void expect_access_point()
{
    char buf[16]{};
    EXPECT_EQ(net::mode(), Mode::AccessPoint);
    EXPECT_TRUE(net::isConnected());
    EXPECT_TRUE(net::ip(buf, sizeof(buf)));
    EXPECT_STREQ(buf, "192.168.4.1");
    EXPECT_EQ(net::clients(), 0U);
}

bool has_test_network()
{
    return std::strlen(M5UTILITY_TEST_SSID) != 0;
}

bool has_ipv6_network()
{
    return std::strcmp(M5UTILITY_TEST_IPV6, "1") == 0;
}

std::string own_ip(const net::Family family = net::Family::Any)
{
    char buf[net::IP_LENGTH]{};
    const bool found{net::ip(buf, sizeof(buf), family)};
    EXPECT_EQ(found, buf[0] != '\0');
    return buf;
}

bool is_ipv6(const std::string& address)
{
    return address.find(':') != std::string::npos;
}

// The IPv6 address can come after begin()
bool wait_for_ipv6_address()
{
    const auto start_at = m5::utility::millis();
    while (own_ip(net::Family::IPv6).empty() && !m5::utility::hasElapsed(start_at, 15000)) {
        m5::utility::delay(100);
    }
    return !own_ip(net::Family::IPv6).empty();
}

// With prefer_ipv6. The address can come after begin(), if a packet got lost
bool wait_for_ipv6()
{
    const auto start_at = m5::utility::millis();
    while (own_ip(net::Family::IPv6).empty() && !m5::utility::hasElapsed(start_at, 15000)) {
        m5::utility::delay(100);
    }
    return is_ipv6(own_ip());
}

net::config_t station_config()
{
    net::config_t cfg{};
    cfg.useStation(M5UTILITY_TEST_SSID, M5UTILITY_TEST_PASS);
    cfg.ethernet = false;  // CoreP4X with a cable would connect over Ethernet instead
    return cfg;
}

// Name resolution and TCP: the first line of the reply to an HTTP request
std::string http_status_line(const char* const host, const int family = AF_INET)
{
    addrinfo hints{};
    hints.ai_family   = family;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* found{};
    if (getaddrinfo(host, "80", &hints, &found) != 0 || !found) {
        return "name not resolved";
    }
    const int fd = socket(found->ai_family, found->ai_socktype, 0);
    std::string result{"not connected"};
    if (fd >= 0) {
        timeval timeout{};
        timeout.tv_sec = 10;
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
        if (connect(fd, found->ai_addr, found->ai_addrlen) == 0) {
            const std::string request = std::string("GET / HTTP/1.0\r\nHost: ") + host + "\r\n\r\n";
            char buf[64]{};
            result = "no reply";
            if (send(fd, request.c_str(), request.size(), 0) == static_cast<int>(request.size()) &&
                recv(fd, buf, sizeof(buf) - 1, 0) > 0) {
                result = buf;
                result = result.substr(0, result.find('\r'));
            }
        }
        close(fd);
    }
    freeaddrinfo(found);
    return result;
}

#if LWIP_IPV4 && LWIP_IPV6
ip_addr_t server_address(const char* const address)
{
    ip_addr_t result{};
    EXPECT_NE(ipaddr_aton(address, &result), 0);
    return result;
}

std::string dns_server(const uint8_t index)
{
    char buf[net::IP_LENGTH]{};
    return ipaddr_ntoa_r(dns_getserver(index), buf, sizeof(buf)) ? buf : "";
}
#endif

constexpr time_t EPOCH_2026{1767225600};  // 2026-01-01 00:00:00 UTC
// TEST-NET-1 (RFC 5737): nobody answers there
const char* const NO_SERVER[]{"192.0.2.1"};

void set_clock(const time_t t)
{
    timeval tv{};
    tv.tv_sec = t;
    settimeofday(&tv, nullptr);
}

int wait_calls{};
uint32_t last_wait{};
bool wait_increases{true};
void on_wait(const uint32_t elapsed_ms)
{
    ++wait_calls;
    wait_increases = wait_increases && elapsed_ms > last_wait;
    last_wait      = elapsed_ms;
}

}  // namespace

// First of all tests, so that nothing has initialized the network stack yet
TEST(Ntp, BeforeAnythingElse)
{
    const auto start_at = m5::utility::millis();
    EXPECT_FALSE(net::syncTime(NO_SERVER, 1, 1000));
    EXPECT_LT(m5::utility::elapsedSince(start_at), 3000U);
}

TEST(Net, ModeIsNoneBeforeBegin)
{
    expect_not_connected();
}

// The tests that need a network are skipped without it. This one fails, so that a forgotten SSID does not go unnoticed
TEST(Net, TestNetworkIsSet)
{
    EXPECT_TRUE(has_test_network())
        << "No network for the tests? Set M5_WIFI_SSID and M5_WIFI_PASSWORD in the environment when building";
}

TEST(Net, InvalidConfig)
{
    net::config_t cfg{};
    cfg.useAccessPoint(AP_SSID, "7 chars");
    EXPECT_FALSE(begin_net(cfg));
    expect_not_connected();
}

TEST(Net, AlreadyInitialized)
{
    // As an application that uses the network stack for something else
    const esp_err_t nvs = nvs_flash_init();
    EXPECT_EQ(nvs, ESP_OK);
    EXPECT_EQ(esp_netif_init(), ESP_OK);
    const esp_err_t loop = esp_event_loop_create_default();
    EXPECT_TRUE(loop == ESP_OK || loop == ESP_ERR_INVALID_STATE);

    EXPECT_TRUE(begin_net(access_point_config()));
    expect_access_point();
    net::end();

    // Still there for the application
    nvs_handle_t handle{};
    EXPECT_EQ(nvs_open("m5utility", NVS_READWRITE, &handle), ESP_OK);
    nvs_close(handle);
    EXPECT_EQ(esp_event_loop_create_default(), ESP_ERR_INVALID_STATE);
}

TEST(Net, AccessPoint)
{
    EXPECT_TRUE(begin_net(access_point_config()));
    expect_access_point();
    const auto end_at = m5::utility::millis();
    net::end();
    EXPECT_LT(m5::utility::elapsedSince(end_at), 500U) << "nothing to wait for";
}

TEST(Net, BeginTwice)
{
    EXPECT_TRUE(begin_net(access_point_config()));
    EXPECT_TRUE(begin_net(access_point_config()));
    expect_access_point();
    net::end();
}

TEST(Net, EndResetsState)
{
    EXPECT_TRUE(begin_net(access_point_config()));
    net::end();
    expect_not_connected();
    net::end();
    expect_not_connected();
}

TEST(Net, EndThenBegin)
{
    constexpr int REPEAT{5};
    uint32_t after_first{}, after_last{};
    for (int i = 0; i < REPEAT; ++i) {
        EXPECT_TRUE(begin_net(access_point_config())) << i;
        net::end();
        m5::utility::delay(200);  // Let the idle task free what the deleted tasks used
        after_last = esp_get_free_heap_size();
        if (i == 0) {
            after_first = after_last;
        }
    }
    const int32_t lost = static_cast<int32_t>(after_first - after_last);
    M5_LOGI("Free heap: %u -> %u", static_cast<unsigned>(after_first), static_cast<unsigned>(after_last));
    EXPECT_LT(lost, 256 * (REPEAT - 1)) << "memory is lost at every begin/end";
}

TEST(Net, Station)
{
    if (!has_test_network()) {
        GTEST_SKIP() << "M5UTILITY_TEST_SSID is not set";
    }
    char buf[16]{};
    for (int i = 0; i < 2; ++i) {
        const auto start_at = m5::utility::millis();
        EXPECT_TRUE(begin_net(station_config())) << i;
        M5_LOGI("Station: %lu ms", static_cast<unsigned long>(m5::utility::elapsedSince(start_at)));
        EXPECT_EQ(net::mode(), Mode::Station);
        EXPECT_TRUE(net::isConnected());
        EXPECT_TRUE(net::ip(buf, sizeof(buf)));
        EXPECT_STRNE(buf, "");
        EXPECT_STRNE(buf, "0.0.0.0");
        EXPECT_EQ(net::clients(), 0U);
        net::end();
        expect_not_connected();
    }
}

TEST(Net, StationIpv6)
{
    if (!has_test_network() || !has_ipv6_network()) {
        GTEST_SKIP() << "M5UTILITY_TEST_SSID is not set, or M5UTILITY_TEST_IPV6 is not 1";
    }
    EXPECT_TRUE(begin_net(station_config()));
    // IPv4 is the default. IPv6 comes on its own, before or after that
    EXPECT_FALSE(is_ipv6(own_ip())) << own_ip();
    const auto start_at = m5::utility::millis();
    while (own_ip(net::Family::IPv6).empty() && !m5::utility::hasElapsed(start_at, 10000)) {
        m5::utility::delay(100);
    }
    M5_LOGI("IPv6 address %lu ms after begin()", static_cast<unsigned long>(m5::utility::elapsedSince(start_at)));
    EXPECT_TRUE(is_ipv6(own_ip(net::Family::IPv6)));
    EXPECT_FALSE(is_ipv6(own_ip())) << own_ip();
    EXPECT_EQ(own_ip(net::Family::IPv4), own_ip());

    // Longer than the buffer for an IPv4 address: nothing rather than a part
    char small[16]{"garbage"};
    if (own_ip(net::Family::IPv6).size() >= sizeof(small)) {
        EXPECT_FALSE(net::ip(small, sizeof(small), net::Family::IPv6));
        EXPECT_STREQ(small, "");
    }
    net::end();
    expect_not_connected();
}

TEST(Net, StationPrefersIpv6)
{
    if (!has_test_network() || !has_ipv6_network()) {
        GTEST_SKIP() << "M5UTILITY_TEST_SSID is not set, or M5UTILITY_TEST_IPV6 is not 1";
    }
    net::config_t cfg = station_config();
    cfg.prefer_ipv6   = true;
    for (int i = 0; i < 2; ++i) {
        const auto start_at = m5::utility::millis();
        EXPECT_TRUE(begin_net(cfg)) << i;
        M5_LOGI("Station with IPv6: %lu ms", static_cast<unsigned long>(m5::utility::elapsedSince(start_at)));
        EXPECT_TRUE(wait_for_ipv6()) << i;
        EXPECT_FALSE(is_ipv6(own_ip(net::Family::IPv4))) << i;

        // Nothing of it is left for the next connection
        EXPECT_TRUE(begin_net(station_config())) << i;
        EXPECT_FALSE(is_ipv6(own_ip())) << i;
        net::end();
        expect_not_connected();
        EXPECT_EQ(own_ip(net::Family::IPv6), "") << i;
    }
}

#if defined(CONFIG_SOC_WIFI_SUPPORT_5G)
namespace {

// The channel of the access point after begin(), 0 if there is none
uint8_t connect_with(const net::Band band, uint32_t& elapsed)
{
    net::config_t cfg   = station_config();
    cfg.wifi_band       = band;
    const auto start_at = m5::utility::millis();
    const bool ok       = begin_net(cfg);
    elapsed             = static_cast<uint32_t>(m5::utility::elapsedSince(start_at));
    wifi_ap_record_t ap{};
    const uint8_t channel = (ok && esp_wifi_sta_get_ap_info(&ap) == ESP_OK) ? ap.primary : 0;
    M5_LOGI("Band %d: channel %u, %lu ms", static_cast<int>(band), channel, static_cast<unsigned long>(elapsed));
    net::end();
    return channel;
}

constexpr uint8_t LAST_2_4GHZ_CHANNEL{14};

}  // namespace

TEST(Net, Band)
{
    if (!has_test_network()) {
        GTEST_SKIP() << "M5UTILITY_TEST_SSID is not set";
    }
    const std::string bands = std::strlen(M5UTILITY_TEST_BANDS) ? M5UTILITY_TEST_BANDS : "2.4";
    const bool has_2_4ghz   = bands.find("2.4") != std::string::npos;
    const bool has_5ghz     = bands.find('5') != std::string::npos;
    uint32_t elapsed{};
    for (int i = 0; i < 3; ++i) {
        if (has_2_4ghz) {
            const uint8_t channel = connect_with(net::Band::Only2_4GHz, elapsed);
            EXPECT_GE(channel, 1) << i;
            EXPECT_LE(channel, LAST_2_4GHZ_CHANNEL) << i;
            EXPECT_LT(elapsed, 12000U) << i << ": no scan of 5 GHz";
        }
        if (has_5ghz) {
            EXPECT_GT(connect_with(net::Band::Only5GHz, elapsed), LAST_2_4GHZ_CHANNEL) << i;
            EXPECT_GT(connect_with(net::Band::Prefer5GHz, elapsed), LAST_2_4GHZ_CHANNEL) << i;
        }
        if (has_2_4ghz && has_5ghz) {
            // The driver keeps the band: the next begin() must not be stuck with it
            EXPECT_LE(connect_with(net::Band::Only2_4GHz, elapsed), LAST_2_4GHZ_CHANNEL) << i;
        }
        EXPECT_GT(connect_with(net::Band::Any, elapsed), 0) << i;
    }
}

TEST(Net, BandIsNotKept)
{
    // Not stuck on 5 GHz for an access point after a station of 5 GHz only
    net::config_t cfg = access_point_config();
    cfg.useStation("M5Utility-no-such-network", "password");
    cfg.wifi_band          = net::Band::Only5GHz;
    cfg.station_timeout_ms = 3000;
    EXPECT_TRUE(begin_net(cfg));
    expect_access_point();
    wifi_band_mode_t mode{};
    EXPECT_EQ(esp_wifi_get_band_mode(&mode), ESP_OK);
    EXPECT_EQ(mode, WIFI_BAND_MODE_AUTO);
    net::end();
}

TEST(Net, Prefer5GHzOnlyIfNotTooWeak)
{
    if (!has_test_network()) {
        GTEST_SKIP() << "M5UTILITY_TEST_SSID is not set";
    }
    net::config_t cfg = station_config();
    cfg.wifi_band     = net::Band::Prefer5GHz;
    EXPECT_TRUE(begin_net(cfg));
    wifi_config_t used{};
    EXPECT_EQ(esp_wifi_get_config(WIFI_IF_STA, &used), ESP_OK);
    EXPECT_EQ(used.sta.scan_method, WIFI_ALL_CHANNEL_SCAN);
    // 5 GHz wins unless it is more than 20 dB weaker than 2.4 GHz (docs/network.md)
    EXPECT_EQ(used.sta.threshold.rssi_5g_adjustment, 20);
    net::end();
}
#endif

TEST(Net, StationReachesInternet)
{
    if (!has_test_network()) {
        GTEST_SKIP() << "M5UTILITY_TEST_SSID is not set";
    }
    EXPECT_TRUE(begin_net(station_config()));
    // Any reply of the server will do: it takes the name resolution and TCP to get one
    const std::string status = http_status_line(http_host);
    EXPECT_EQ(status.substr(0, 7), "HTTP/1.") << status;
    net::end();
}

TEST(Net, ReachesInternetOverIpv6)
{
    if (!has_test_network() || std::strcmp(M5UTILITY_TEST_IPV6_INTERNET, "1") != 0) {
        GTEST_SKIP() << "M5UTILITY_TEST_SSID is not set, or M5UTILITY_TEST_IPV6_INTERNET is not 1";
    }
    net::config_t cfg = station_config();
    cfg.prefer_ipv6   = true;
    EXPECT_TRUE(begin_net(cfg));
    EXPECT_TRUE(wait_for_ipv6());
    const std::string status = http_status_line(http_host_ipv6, AF_INET6);
    EXPECT_EQ(status.substr(0, 7), "HTTP/1.") << status;
    net::end();
}

namespace {
// Store the config in use, as an application does with esp_wifi. begin() keeps it in RAM only
void store_station_config()
{
    wifi_config_t stored{};
    EXPECT_EQ(esp_wifi_get_config(WIFI_IF_STA, &stored), ESP_OK);
    EXPECT_EQ(esp_wifi_set_storage(WIFI_STORAGE_FLASH), ESP_OK);
    // ESP-IDF 5.5 writes nothing when the config does not change: give another one first
    wifi_config_t other{};
    EXPECT_EQ(esp_wifi_set_config(WIFI_IF_STA, &other), ESP_OK);
    EXPECT_EQ(esp_wifi_set_config(WIFI_IF_STA, &stored), ESP_OK);
}
}  // namespace

TEST(Net, StoredStation)
{
    if (!has_test_network()) {
        GTEST_SKIP() << "M5UTILITY_TEST_SSID is not set";
    }
    // As an application that stores its network in the Wi-Fi driver (as WiFi.begin() of Arduino does)
    EXPECT_TRUE(begin_net(station_config()));
    store_station_config();
    net::end();

    // An empty SSID uses that stored config
    net::config_t cfg{};
    cfg.useStation("", "");
    EXPECT_TRUE(begin_net(cfg));
    EXPECT_EQ(net::mode(), Mode::Station);
    net::end();
}

TEST(Net, DoesNotStoreItsConfig)
{
    if (!has_test_network()) {
        GTEST_SKIP() << "M5UTILITY_TEST_SSID is not set";
    }
#if defined(CONFIG_IDF_TARGET_ESP32P4)
    GTEST_SKIP() << "The driver keeps running on ESP32-P4, so the last config stays in it until restart";
#endif
    EXPECT_TRUE(begin_net(station_config()));
    store_station_config();
    net::end();

    // A network that is not there. Stored, it would replace the config above
    net::config_t probe = station_config();
    probe.useStation("m5utility-nvs-probe", "probe-password-1");
    probe.station_timeout_ms = 3000;
    EXPECT_FALSE(begin_net(probe));
    net::end();

    net::config_t cfg{};
    cfg.useStation("", "");
    EXPECT_TRUE(begin_net(cfg));
    net::end();
}

TEST(Net, StoredConfigIsKept)
{
    if (!has_test_network()) {
        GTEST_SKIP() << "M5UTILITY_TEST_SSID is not set";
    }
    // A stored config of the application's own: a scan of all the channels
    EXPECT_TRUE(begin_net(station_config()));
    wifi_config_t stored{};
    EXPECT_EQ(esp_wifi_get_config(WIFI_IF_STA, &stored), ESP_OK);
    stored.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    EXPECT_EQ(esp_wifi_set_storage(WIFI_STORAGE_FLASH), ESP_OK);
    EXPECT_EQ(esp_wifi_set_config(WIFI_IF_STA, &stored), ESP_OK);
    net::end();

    // No band is asked for: the stored config is used as it is
    net::config_t cfg{};
    cfg.useStation("", "");
    EXPECT_TRUE(begin_net(cfg));
    wifi_config_t used{};
    EXPECT_EQ(esp_wifi_get_config(WIFI_IF_STA, &used), ESP_OK);
    EXPECT_EQ(used.sta.scan_method, WIFI_ALL_CHANNEL_SCAN);
    net::end();

    // Back to the usual config for the other tests
    EXPECT_TRUE(begin_net(station_config()));
    store_station_config();
    net::end();
}

TEST(Net, SwitchAtOnce)
{
    if (!has_test_network()) {
        GTEST_SKIP() << "M5UTILITY_TEST_SSID is not set";
    }
    // Without a pause in between, the next start must not overtake the previous one
    for (int i = 0; i < 3; ++i) {
        EXPECT_TRUE(begin_net(access_point_config())) << i;
        EXPECT_TRUE(begin_net(station_config())) << i;
        EXPECT_EQ(net::mode(), Mode::Station) << i;
    }
    net::end();
}

TEST(Net, NoStoredStation)
{
    // Forget the stored config. The driver has to be running for that
    EXPECT_TRUE(begin_net(access_point_config()));
    EXPECT_EQ(esp_wifi_restore(), ESP_OK);
    const auto end_at = m5::utility::millis();
    net::end();
    EXPECT_LT(m5::utility::elapsedSince(end_at), 500U) << "the band mode is already back";

    net::config_t cfg{};
    cfg.useStation("", "");
    cfg.ethernet        = false;  // Without a cable, CoreP4X would wait for the link first
    const auto start_at = m5::utility::millis();
    EXPECT_FALSE(begin_net(cfg));
    EXPECT_LT(m5::utility::elapsedSince(start_at), 3000U) << "there is nothing to wait for";
    expect_not_connected();
}

TEST(Net, NoTimeForTheStation)
{
    // The station is stopped while it is still starting
    net::config_t cfg = access_point_config();
    cfg.useStation("M5Utility-no-such-network", "password");
    cfg.station_timeout_ms = 0;
    for (int i = 0; i < 5; ++i) {
        EXPECT_TRUE(begin_net(cfg)) << i;
        expect_access_point();
    }
    net::end();
}

TEST(Net, WifiAlreadyInUse)
{
    // The application has the default interface already, as with <WiFi.h>
    EXPECT_EQ(esp_netif_init(), ESP_OK);
    esp_netif_t* netif = esp_netif_create_default_wifi_sta();
    net::config_t cfg  = access_point_config();
    cfg.useStation("M5Utility-no-such-network", "password");
    EXPECT_FALSE(begin_net(cfg));
    expect_not_connected();
    EXPECT_EQ(esp_netif_get_handle_from_ifkey("WIFI_STA_DEF"), netif) << "left to the application";
    esp_netif_destroy_default_wifi(netif);

    // Usable again after that
    EXPECT_TRUE(begin_net(access_point_config()));
    net::end();
}

TEST(Net, WrongSsidFallsBackToAccessPoint)
{
    net::config_t cfg = access_point_config();
    cfg.useStation("M5Utility-no-such-network", "password");
    cfg.station_timeout_ms = 5000;

    const auto start_at = m5::utility::millis();
    EXPECT_TRUE(begin_net(cfg));
    EXPECT_LT(m5::utility::elapsedSince(start_at), 15000U);
    expect_access_point();
    net::end();
}

TEST(Net, AccessPointAddress)
{
    char buf[16]{};
    net::config_t cfg = access_point_config();
    cfg.setAccessPointAddress("10.10.0.1");
    EXPECT_TRUE(begin_net(cfg));
    EXPECT_EQ(net::mode(), Mode::AccessPoint);
    EXPECT_TRUE(net::ip(buf, sizeof(buf)));
    EXPECT_STREQ(buf, "10.10.0.1");
    esp_netif_ip_info_t info{};
    EXPECT_EQ(esp_netif_get_ip_info(esp_netif_get_handle_from_ifkey("WIFI_AP_DEF"), &info), ESP_OK);
    EXPECT_EQ(info.gw.addr, info.ip.addr);
    EXPECT_EQ(info.netmask.addr, esp_netif_htonl(0xFFFFFF00U));
    net::end();

    // Also when the station cannot connect
    cfg.useStation("M5Utility-no-such-network", "password");
    cfg.station_timeout_ms = 0;
    EXPECT_TRUE(begin_net(cfg));
    EXPECT_TRUE(net::ip(buf, sizeof(buf)));
    EXPECT_STREQ(buf, "10.10.0.1");
    net::end();

    // Not kept for the next begin()
    EXPECT_TRUE(begin_net(access_point_config()));
    expect_access_point();
    net::end();
}

TEST(Net, AccessPointAddressChangedByTheApplication)
{
    EXPECT_TRUE(begin_net(access_point_config()));
    esp_netif_t* netif = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
    esp_netif_ip_info_t info{};
    IP4_ADDR(&info.ip, 10, 20, 0, 1);
    IP4_ADDR(&info.gw, 10, 20, 0, 1);
    IP4_ADDR(&info.netmask, 255, 255, 255, 0);
    esp_netif_dhcps_stop(netif);
    EXPECT_EQ(esp_netif_set_ip_info(netif, &info), ESP_OK);
    EXPECT_EQ(esp_netif_dhcps_start(netif), ESP_OK);

    char buf[16]{};
    EXPECT_TRUE(net::ip(buf, sizeof(buf)));
    EXPECT_STREQ(buf, "10.20.0.1") << "follows the interface";
    net::end();
}

TEST(Ntp, InvalidArguments)
{
    const char* const null_server[]{nullptr};
    const char* const empty_server[]{""};
    const auto start_at = m5::utility::millis();
    EXPECT_FALSE(net::syncTime(nullptr, 1));
    EXPECT_FALSE(net::syncTime(net::NTP_SERVERS_JP, 0));
    EXPECT_FALSE(net::syncTime(null_server, 1));
    EXPECT_FALSE(net::syncTime(empty_server, 1));
    EXPECT_LT(m5::utility::elapsedSince(start_at), 100U) << "there is nothing to wait for";
}

TEST(Ntp, AccessPointFailsAtOnce)
{
    EXPECT_TRUE(begin_net(access_point_config()));
    const auto start_at = m5::utility::millis();
    EXPECT_FALSE(net::syncTime(net::NTP_SERVERS_JP, net::NTP_SERVER_COUNT));
    EXPECT_LT(m5::utility::elapsedSince(start_at), 100U);
    net::end();
}

TEST(Ntp, NotConnected)
{
    set_clock(1000);
    const auto start_at = m5::utility::millis();
    EXPECT_FALSE(net::syncTime(net::NTP_SERVERS_JP, net::NTP_SERVER_COUNT, 2000));
    const auto elapsed = m5::utility::elapsedSince(start_at);
    EXPECT_GE(elapsed, 2000U);
    EXPECT_LT(elapsed, 3000U);
    EXPECT_GE(time(nullptr), 1000);
    EXPECT_LE(time(nullptr), 1005) << "the clock is left alone";
}

TEST(Ntp, SlowCallback)
{
    static int calls{};
    calls = 0;
    // Longer than the interval: the calls do not pile up
    EXPECT_FALSE(net::syncTime(NO_SERVER, 1, 6000, [](uint32_t) {
        ++calls;
        m5::utility::delay(1500);
    }));
    EXPECT_GE(calls, 2);
    EXPECT_LE(calls, 3);
}

TEST(Ntp, Sync)
{
    if (!has_test_network()) {
        GTEST_SKIP() << "M5UTILITY_TEST_SSID is not set";
    }
    EXPECT_TRUE(begin_net(station_config()));
    // Twice, each time from a wrong clock
    for (int i = 0; i < 2; ++i) {
        set_clock(1000);
        EXPECT_TRUE(net::syncTime(net::NTP_SERVERS_JP, net::NTP_SERVER_COUNT)) << i;
        EXPECT_GT(time(nullptr), EPOCH_2026) << i;
    }
    net::end();
}

TEST(Ntp, FirstServerDoesNotAnswer)
{
    if (!has_test_network()) {
        GTEST_SKIP() << "M5UTILITY_TEST_SSID is not set";
    }
    // The same as a reply that gets lost, which happens with UDP: it must not use up the whole time
    const char* const servers[]{NO_SERVER[0], "time.cloudflare.com", "ntp.nict.jp"};
    EXPECT_TRUE(begin_net(station_config()));
    set_clock(1000);
    EXPECT_TRUE(net::syncTime(servers, 3));
    EXPECT_GT(time(nullptr), EPOCH_2026);
    net::end();
}

TEST(Ntp, StartsAtRandom)
{
    if (!has_test_network()) {
        GTEST_SKIP() << "M5UTILITY_TEST_SSID is not set";
    }
    // When the one that does not answer comes first, it takes 1.5 seconds more
    const char* const servers[]{NO_SERVER[0], "time.cloudflare.com"};
    EXPECT_TRUE(begin_net(station_config()));
    int fast{}, slow{};
    for (int i = 0; i < 10; ++i) {
        const auto start_at = m5::utility::millis();
        EXPECT_TRUE(net::syncTime(servers, 2)) << i;
        (m5::utility::elapsedSince(start_at) < 1000 ? fast : slow) += 1;
    }
    M5_LOGI("First the one that answers: %d, the other one: %d", fast, slow);
    EXPECT_GT(fast, 0);
    EXPECT_GT(slow, 0);
    net::end();
}

TEST(Ntp, Timeout)
{
    if (!has_test_network()) {
        GTEST_SKIP() << "M5UTILITY_TEST_SSID is not set";
    }
    EXPECT_TRUE(begin_net(station_config()));
    set_clock(1000);
    wait_calls          = 0;
    last_wait           = 0;
    wait_increases      = true;
    const auto start_at = m5::utility::millis();
    EXPECT_FALSE(net::syncTime(NO_SERVER, 1, 3000, on_wait));
    const auto elapsed = m5::utility::elapsedSince(start_at);
    EXPECT_GE(elapsed, 3000U);
    EXPECT_LT(elapsed, 4000U);
    EXPECT_GE(wait_calls, 2);
    EXPECT_LE(wait_calls, 4);
    EXPECT_TRUE(wait_increases);
    EXPECT_LE(time(nullptr), 1010) << "the clock is left alone";

    // A failure does not get in the way of the next one
    EXPECT_TRUE(net::syncTime(net::NTP_SERVERS_JP, net::NTP_SERVER_COUNT));
    EXPECT_GT(time(nullptr), EPOCH_2026);
    net::end();
}

#if LWIP_IPV4 && LWIP_IPV6
TEST(Ntp, DnsServerOverwritten)
{
    if (!has_test_network()) {
        GTEST_SKIP() << "M5UTILITY_TEST_SSID is not set";
    }
    // A network with IPv6 Internet advertises DNS servers of its own, and that can come in between at any time
    const bool advertised = std::strcmp(M5UTILITY_TEST_IPV6_INTERNET, "1") == 0;
    // As a router advertisement does it, with a server that does not answer (2001:db8::/32 is for documentation)
    const ip_addr_t silent = server_address("2001:db8::1");
    EXPECT_TRUE(begin_net(station_config()));
    const std::string router = dns_server(0);
    EXPECT_FALSE(is_ipv6(router)) << router;
    constexpr int REPEAT{3};
    int in_order{};
    for (int i = 0; i < REPEAT; ++i) {
        dns_setserver(0, &silent);
        const auto start_at = m5::utility::millis();
        EXPECT_TRUE(net::syncTime(net::NTP_SERVERS_JP, net::NTP_SERVER_COUNT)) << i;
        EXPECT_LT(m5::utility::elapsedSince(start_at), 4000U) << i;
        const bool ok = dns_server(0) == router && (advertised || dns_server(1) == "2001:DB8::1");
        M5_LOGI("DNS servers: %s %s", dns_server(0).c_str(), dns_server(1).c_str());
        in_order += ok ? 1 : 0;
    }
    EXPECT_GE(in_order, advertised ? 1 : REPEAT);
    net::end();
    for (uint8_t i = 0; i < DNS_MAX_SERVERS; ++i) {
        EXPECT_TRUE(ip_addr_isany(dns_getserver(i))) << dns_server(i) << " is left";
    }
}

TEST(Ntp, FirstDnsServerDoesNotAnswer)
{
    if (!has_test_network() || !has_ipv6_network()) {
        GTEST_SKIP() << "M5UTILITY_TEST_SSID is not set, or M5UTILITY_TEST_IPV6 is not 1";
    }
    // Both families, and the first server does not answer (TEST-NET-1): lwIP turns to the next one after 7 seconds
    EXPECT_TRUE(begin_net(station_config()));
    EXPECT_TRUE(wait_for_ipv6_address());
    const ip_addr_t silent = server_address("192.0.2.1");
    const ip_addr_t router = *dns_getserver(0);
    dns_setserver(0, &silent);
    dns_setserver(1, &router);
    // Names that no other test has asked for, so that they are not in the cache
    const char* const servers[]{"ptbtime1.ptb.de", "ptbtime2.ptb.de", "ptbtime4.ptb.de"};
    set_clock(1000);
    const auto start_at = m5::utility::millis();
    EXPECT_TRUE(net::syncTime(servers, 3));
    const auto elapsed = m5::utility::elapsedSince(start_at);
    M5_LOGI("With the first DNS server silent: %lu ms", static_cast<unsigned long>(elapsed));
    EXPECT_LT(elapsed, 14000U) << "the time is 15 seconds";
    net::end();
}

TEST(Ntp, Ipv4Lost)
{
    if (!has_test_network() || !has_ipv6_network()) {
        GTEST_SKIP() << "M5UTILITY_TEST_SSID is not set, or M5UTILITY_TEST_IPV6 is not 1";
    }
    // As if the DHCP lease had run out: the DNS server of IPv4 cannot be reached then, and is not put first again
    EXPECT_TRUE(begin_net(station_config()));
    EXPECT_TRUE(wait_for_ipv6_address());
    const std::string router = dns_server(0);
    EXPECT_EQ(esp_event_post(IP_EVENT, IP_EVENT_STA_LOST_IP, nullptr, 0, portMAX_DELAY), ESP_OK);
    m5::utility::delay(200);
    const ip_addr_t ipv6 = server_address("2001:db8::1");
    dns_setserver(0, &ipv6);
    net::syncTime(NO_SERVER, 1, 100);  // Only for the order of the DNS servers
    EXPECT_NE(dns_server(0), router);
    net::end();
}

TEST(Ntp, DnsServerOfTheApplication)
{
    if (!has_test_network()) {
        GTEST_SKIP() << "M5UTILITY_TEST_SSID is not set";
    }
    const bool advertised  = std::strcmp(M5UTILITY_TEST_IPV6_INTERNET, "1") == 0;  // As above
    const ip_addr_t own    = server_address("1.1.1.1");
    const ip_addr_t silent = server_address("2001:db8::1");
    EXPECT_TRUE(begin_net(station_config()));
    constexpr int REPEAT{3};
    int untouched{};
    for (int i = 0; i < REPEAT; ++i) {
        dns_setserver(0, &own);
        dns_setserver(1, &silent);
        EXPECT_TRUE(net::syncTime(net::NTP_SERVERS_JP, net::NTP_SERVER_COUNT)) << i;
        M5_LOGI("DNS servers: %s %s", dns_server(0).c_str(), dns_server(1).c_str());
        untouched += (dns_server(0) == "1.1.1.1" && dns_server(1) == "2001:DB8::1") ? 1 : 0;
    }
    EXPECT_GE(untouched, advertised ? 1 : REPEAT);
    net::end();
}
#endif

namespace {

// From a wrong clock. Returns how long it took, or 0 if it has failed
uint32_t sync_with(const char* const server, const uint32_t timeout_ms = 15000)
{
    set_clock(1000);
    const auto start_at    = m5::utility::millis();
    const bool result      = net::syncTime(&server, 1, timeout_ms);
    const uint32_t elapsed = static_cast<uint32_t>(m5::utility::elapsedSince(start_at));
    M5_LOGI("%s: %s, %lu ms", server, result ? "ok" : "failed", static_cast<unsigned long>(elapsed));
    EXPECT_EQ(time(nullptr) > EPOCH_2026, result);
    return result ? elapsed : 0;
}

net::config_t prefer_ipv6_config()
{
    net::config_t cfg = station_config();
    cfg.prefer_ipv6   = true;
    return cfg;
}

}  // namespace

TEST(Ntp, Ipv4OnlyServer)
{
    if (!has_test_network() || !has_ipv6_network()) {
        GTEST_SKIP() << "M5UTILITY_TEST_SSID is not set, or M5UTILITY_TEST_IPV6 is not 1";
    }
    EXPECT_TRUE(begin_net(prefer_ipv6_config()));
    EXPECT_TRUE(wait_for_ipv6());
    // It has no IPv6 address, which the DNS server says at once
    uint32_t elapsed{};
    // Once more if a packet gets lost
    for (int i = 0; i < 3 && (elapsed == 0 || elapsed >= 2000); ++i) {
        elapsed = sync_with("ntp.jst.mfeed.ad.jp");
    }
    EXPECT_GT(elapsed, 0U);
    EXPECT_LT(elapsed, 2000U);
    EXPECT_GT(sync_with("133.243.238.243"), 0U) << "ntp.nict.jp as an IPv4 address";
    net::end();
}

#if LWIP_IPV4 && LWIP_IPV6
TEST(Ntp, FallsBackToIpv4)
{
    if (!has_test_network() || !has_ipv6_network() || std::strcmp(M5UTILITY_TEST_IPV6_INTERNET, "1") == 0) {
        GTEST_SKIP() << "Needs a network with IPv6 addresses that do not reach the Internet";
    }
    // A router in such a network can leave the IPv6 addresses out of its answers
    const ip_addr_t public_dns = server_address("1.1.1.1");
    EXPECT_TRUE(begin_net(prefer_ipv6_config()));
    EXPECT_TRUE(wait_for_ipv6());
    dns_setserver(0, &public_dns);
    EXPECT_GE(sync_with("ntp.nict.jp"), 1500U) << "asked over IPv6 first";
    net::end();

    // Not with the default
    EXPECT_TRUE(begin_net(station_config()));
    dns_setserver(0, &public_dns);
    uint32_t elapsed{};
    for (int i = 0; i < 3 && (elapsed == 0 || elapsed >= 1500); ++i) {
        elapsed = sync_with("ntp.nict.jp");
    }
    EXPECT_GT(elapsed, 0U);
    EXPECT_LT(elapsed, 1500U);
    net::end();
}
#endif

TEST(Ntp, Ipv6Literal)
{
    if (!has_test_network() || !has_ipv6_network()) {
        GTEST_SKIP() << "M5UTILITY_TEST_SSID is not set, or M5UTILITY_TEST_IPV6 is not 1";
    }
    EXPECT_TRUE(begin_net(prefer_ipv6_config()));
    const auto start_at = m5::utility::millis();
    EXPECT_EQ(sync_with("2001:db8::1", 3000), 0U) << "nobody answers there";
    const auto elapsed = m5::utility::elapsedSince(start_at);
    EXPECT_GE(elapsed, 3000U);
    EXPECT_LT(elapsed, 4000U);
    net::end();
}

TEST(Ntp, OverIpv6)
{
    if (!has_test_network() || std::strcmp(M5UTILITY_TEST_IPV6_INTERNET, "1") != 0) {
        GTEST_SKIP() << "M5UTILITY_TEST_SSID is not set, or M5UTILITY_TEST_IPV6_INTERNET is not 1";
    }
    // An address, so that it cannot fall back to IPv4
    for (const auto& cfg : {station_config(), prefer_ipv6_config()}) {
        EXPECT_TRUE(begin_net(cfg));
        const auto start_at = m5::utility::millis();
        while (own_ip(net::Family::IPv6).empty() && !m5::utility::hasElapsed(start_at, 10000)) {
            m5::utility::delay(100);
        }
        EXPECT_GT(sync_with(ntp_ipv6), 0U);
        net::end();
    }
}

// The time zones of docs/network.md, at fixed times: no network needed
TEST(Ntp, TimeZonesOfTheDocument)
{
    // Days since 1970-01-01 (proleptic Gregorian)
    auto days_from_civil = [](int y, const unsigned m, const unsigned d) {
        y -= m <= 2;
        const int era      = (y >= 0 ? y : y - 399) / 400;
        const unsigned yoe = static_cast<unsigned>(y - era * 400);
        const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
        const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
        return era * 146097 + static_cast<int>(doe) - 719468;
    };
    auto utc = [&](const unsigned m, const unsigned d, const int h, const int min, const int sec) {
        return static_cast<time_t>(days_from_civil(2026, m, d)) * 86400 + h * 3600 + min * 60 + sec;
    };
    // Hours ahead of UTC
    auto offset = [&](const time_t t) {
        tm local{};
        localtime_r(&t, &local);
        const time_t as_utc = static_cast<time_t>(days_from_civil(local.tm_year + 1900, local.tm_mon + 1, local.tm_mday)) *
                                  86400 +
                              local.tm_hour * 3600 + local.tm_min * 60 + local.tm_sec;
        return static_cast<int>(as_utc - t) / 3600;
    };
    struct case_t {
        const char* tz;
        time_t at;
        int hours;
    };
    const case_t cases[] = {
        {"JST-9", utc(1, 15, 12, 0, 0), 9},
        {"JST-9", utc(7, 15, 12, 0, 0), 9},
        {"CST-8", utc(1, 15, 12, 0, 0), 8},
        {"CST-8", utc(7, 15, 12, 0, 0), 8},
        // Last Sunday of March / October at 01:00 UTC
        {"CET-1CEST,M3.5.0,M10.5.0/3", utc(1, 15, 12, 0, 0), 1},
        {"CET-1CEST,M3.5.0,M10.5.0/3", utc(3, 29, 0, 59, 59), 1},
        {"CET-1CEST,M3.5.0,M10.5.0/3", utc(3, 29, 1, 0, 0), 2},
        {"CET-1CEST,M3.5.0,M10.5.0/3", utc(10, 25, 0, 59, 59), 2},
        {"CET-1CEST,M3.5.0,M10.5.0/3", utc(10, 25, 1, 0, 0), 1},
        {"GMT0BST,M3.5.0/1,M10.5.0", utc(1, 15, 12, 0, 0), 0},
        {"GMT0BST,M3.5.0/1,M10.5.0", utc(3, 29, 0, 59, 59), 0},
        {"GMT0BST,M3.5.0/1,M10.5.0", utc(3, 29, 1, 0, 0), 1},
        {"GMT0BST,M3.5.0/1,M10.5.0", utc(10, 25, 0, 59, 59), 1},
        {"GMT0BST,M3.5.0/1,M10.5.0", utc(10, 25, 1, 0, 0), 0},
        // Second Sunday of March / first of November at 02:00 local time
        {"EST5EDT,M3.2.0,M11.1.0", utc(1, 15, 12, 0, 0), -5},
        {"EST5EDT,M3.2.0,M11.1.0", utc(3, 8, 6, 59, 59), -5},
        {"EST5EDT,M3.2.0,M11.1.0", utc(3, 8, 7, 0, 0), -4},
        {"EST5EDT,M3.2.0,M11.1.0", utc(11, 1, 5, 59, 59), -4},
        {"EST5EDT,M3.2.0,M11.1.0", utc(11, 1, 6, 0, 0), -5},
        {"PST8PDT,M3.2.0,M11.1.0", utc(1, 15, 12, 0, 0), -8},
        {"PST8PDT,M3.2.0,M11.1.0", utc(3, 8, 9, 59, 59), -8},
        {"PST8PDT,M3.2.0,M11.1.0", utc(3, 8, 10, 0, 0), -7},
        {"PST8PDT,M3.2.0,M11.1.0", utc(11, 1, 8, 59, 59), -7},
        {"PST8PDT,M3.2.0,M11.1.0", utc(11, 1, 9, 0, 0), -8},
    };
    const char* const saved = getenv("TZ");
    const std::string before = saved ? saved : "";
    for (const auto& c : cases) {
        setenv("TZ", c.tz, 1);
        tzset();
        EXPECT_EQ(offset(c.at), c.hours) << c.tz << " at " << static_cast<long long>(c.at);
    }
    if (saved) {
        setenv("TZ", before.c_str(), 1);
    } else {
        unsetenv("TZ");
    }
    tzset();
}

TEST(Ntp, KeepsTimeZone)
{
    if (!has_test_network()) {
        GTEST_SKIP() << "M5UTILITY_TEST_SSID is not set";
    }
    const char* const saved  = getenv("TZ");
    const std::string before = saved ? saved : "";
    setenv("TZ", "JST-9", 1);
    tzset();
    EXPECT_TRUE(begin_net(station_config()));
    EXPECT_TRUE(net::syncTime(net::NTP_SERVERS_JP, net::NTP_SERVER_COUNT));
    net::end();

    EXPECT_STREQ(getenv("TZ"), "JST-9");
    const time_t now = time(nullptr);
    tm utc{}, local{};
    gmtime_r(&now, &utc);
    localtime_r(&now, &local);
    EXPECT_EQ((local.tm_hour - utc.tm_hour + 24) % 24, 9) << "time() is UTC, localtime() is the time zone";
    if (saved) {
        setenv("TZ", before.c_str(), 1);
    } else {
        unsetenv("TZ");
    }
    tzset();
}

TEST(Ethernet, Connected)
{
    if (std::string(M5UTILITY_TEST_LAN_CABLE) != "1") {
        GTEST_SKIP() << "M5UTILITY_TEST_LAN_CABLE is not 1";
    }
    // The station is not tried when there is a cable
    net::config_t cfg{};
    cfg.useStation("M5Utility-no-such-ap", "m5utility");
    uint32_t heap{};
    for (int i = 0; i < 4; ++i) {
        const auto start_at = m5::utility::millis();
        EXPECT_TRUE(begin_net(cfg)) << i;
        M5_LOGI("Ethernet: %lu ms", static_cast<unsigned long>(m5::utility::elapsedSince(start_at)));
        char buf[16]{};
        EXPECT_EQ(net::mode(), Mode::Ethernet) << i;
        EXPECT_TRUE(net::isConnected()) << i;
        EXPECT_TRUE(net::ip(buf, sizeof(buf))) << i;
        EXPECT_STRNE(buf, "0.0.0.0") << i;
        net::end();
        expect_not_connected();
        if (i == 0) {
            heap = esp_get_free_heap_size();  // The first time includes what stays allocated
        }
    }
    const uint32_t last = esp_get_free_heap_size();
    M5_LOGI("Free heap: %lu -> %lu", static_cast<unsigned long>(heap), static_cast<unsigned long>(last));
    EXPECT_LE(heap, last + 512);
}

TEST(Ethernet, PrefersIpv6)
{
    if (std::string(M5UTILITY_TEST_LAN_CABLE) != "1" || !has_ipv6_network()) {
        GTEST_SKIP() << "M5UTILITY_TEST_LAN_CABLE or M5UTILITY_TEST_IPV6 is not 1";
    }
    net::config_t cfg{};
    cfg.prefer_ipv6 = true;
    for (int i = 0; i < 2; ++i) {
        const auto start_at = m5::utility::millis();
        EXPECT_TRUE(begin_net(cfg)) << i;
        M5_LOGI("Ethernet with IPv6: %lu ms", static_cast<unsigned long>(m5::utility::elapsedSince(start_at)));
        EXPECT_EQ(net::mode(), Mode::Ethernet) << i;
        EXPECT_TRUE(wait_for_ipv6()) << i;
        const std::string ipv4 = own_ip(net::Family::IPv4);
        EXPECT_FALSE(ipv4.empty()) << i;
        EXPECT_FALSE(is_ipv6(ipv4)) << i;

        // Nothing of it is left for the next connection
        EXPECT_TRUE(begin_net(net::config_t{})) << i;
        EXPECT_FALSE(is_ipv6(own_ip())) << i;
        net::end();
        expect_not_connected();
        EXPECT_EQ(own_ip(net::Family::IPv6), "") << i;
    }
}

TEST(Ethernet, ReachesInternet)
{
    if (std::string(M5UTILITY_TEST_LAN_CABLE) != "1") {
        GTEST_SKIP() << "M5UTILITY_TEST_LAN_CABLE is not 1";
    }
    EXPECT_TRUE(begin_net(net::config_t{}));
    const std::string status = http_status_line(http_host);
    EXPECT_EQ(status.substr(0, 7), "HTTP/1.") << status;
    set_clock(1000);
    EXPECT_TRUE(net::syncTime(net::NTP_SERVERS_JP, net::NTP_SERVER_COUNT));
    EXPECT_GT(time(nullptr), EPOCH_2026);
    net::end();
}

TEST(Ethernet, ReachesInternetOverIpv6)
{
    if (std::string(M5UTILITY_TEST_LAN_CABLE) != "1" || std::strcmp(M5UTILITY_TEST_IPV6_INTERNET, "1") != 0) {
        GTEST_SKIP() << "M5UTILITY_TEST_LAN_CABLE or M5UTILITY_TEST_IPV6_INTERNET is not 1";
    }
    net::config_t cfg{};
    cfg.prefer_ipv6 = true;
    EXPECT_TRUE(begin_net(cfg));
    EXPECT_EQ(net::mode(), Mode::Ethernet);
    EXPECT_TRUE(wait_for_ipv6());
    // An AAAA record and an IPv6 socket: it cannot fall back to IPv4
    const std::string status = http_status_line(http_host_ipv6, AF_INET6);
    EXPECT_EQ(status.substr(0, 7), "HTTP/1.") << status;
    // An address, so that it cannot fall back to IPv4
    EXPECT_GT(sync_with(ntp_ipv6), 0U);
    net::end();
}

TEST(Ethernet, NoAddressInTime)
{
    if (std::string(M5UTILITY_TEST_LAN_CABLE) != "1") {
        GTEST_SKIP() << "M5UTILITY_TEST_LAN_CABLE is not 1";
    }
    // The same as a cable to something without a DHCP server
    net::config_t cfg{};
    cfg.ethernet_ip_timeout_ms = 1;
    EXPECT_FALSE(begin_net(cfg));
    expect_not_connected();
    // A failure does not get in the way of the next one
    EXPECT_TRUE(begin_net(net::config_t{}));
    EXPECT_EQ(net::mode(), Mode::Ethernet);
    net::end();
}

TEST(Ethernet, NoCable)
{
    if (std::string(M5UTILITY_TEST_LAN_CABLE) != "0") {
        GTEST_SKIP() << "M5UTILITY_TEST_LAN_CABLE is not 0";
    }
    // Wi-Fi is not tried, because it needs an add-on board
    net::config_t cfg{};
    cfg.useStation("M5Utility-no-such-ap", "m5utility");
    for (int i = 0; i < 2; ++i) {
        const auto start_at = m5::utility::millis();
        EXPECT_FALSE(begin_net(cfg));
        const auto elapsed = m5::utility::elapsedSince(start_at);
        EXPECT_GE(elapsed, cfg.ethernet_link_timeout_ms);
        EXPECT_LT(elapsed, cfg.ethernet_link_timeout_ms + 2000U);
        expect_not_connected();
    }
}
