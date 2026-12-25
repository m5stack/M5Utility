/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
/*
  UnitTest for the hardware independent part of the network helpers
*/
#include <gtest/gtest.h>
#include <m5_utility/net/net.hpp>
#include <m5_utility/net/net_internal.hpp>
#include <m5_utility/net/ntp.hpp>

#include <cstring>
#include <memory>
#include <string>

using m5::utility::net::board_config_t;
using m5::utility::net::config_t;
using m5::utility::net::Family;
using m5::utility::net::IP_LENGTH;
using m5::utility::net::Mode;
using m5::utility::net::detail::AddressState;
using m5::utility::net::detail::arrange_dns;
using m5::utility::net::detail::build_ntp_request;
using m5::utility::net::detail::DHCP6_DELAY_MS;
using m5::utility::net::detail::dns_server_t;
using m5::utility::net::detail::driver_t;
using m5::utility::net::detail::family_order;
using m5::utility::net::detail::FAMILY_WAIT_MS;
using m5::utility::net::detail::format_ip;
using m5::utility::net::detail::format_ipv6;
using m5::utility::net::detail::ipv6_kind;
using m5::utility::net::detail::ipv6_t;
using m5::utility::net::detail::Ipv6Kind;
using m5::utility::net::detail::is_complete;
using m5::utility::net::detail::is_kiss_of_death;
using m5::utility::net::detail::is_valid_config;
using m5::utility::net::detail::NTP_PACKET_SIZE;
using m5::utility::net::detail::parse_ipv4;
using m5::utility::net::detail::parse_ntp_reply;
using m5::utility::net::detail::progress_t;
using m5::utility::net::detail::try_in_order;
using m5::utility::net::detail::wait_for_address;
using m5::utility::net::detail::wants_dhcp6;

namespace {

bool valid_station(const std::string& ssid, const std::string& password)
{
    config_t cfg{};
    cfg.useStation(ssid.c_str(), password.c_str());
    return is_valid_config(cfg);
}

bool valid_access_point(const std::string& ssid, const std::string& password)
{
    config_t cfg{};
    cfg.useAccessPoint(ssid.c_str(), password.c_str());
    return is_valid_config(cfg);
}

// The application filled a string itself, without the terminating null character. Everything from it to the end of
// config_t is filled too, so that reading for its length goes past the end (AddressSanitizer reports that)
template <size_t N>
bool valid_unterminated(const bool station, char (config_t::*const field)[N])
{
    std::unique_ptr<config_t> cfg{new config_t{}};
    if (station) {
        cfg->useStation("ssid", "password");
    } else {
        cfg->useAccessPoint("ssid", "password");
    }
    char* const begin = (*cfg).*field;
    char* const end   = reinterpret_cast<char*>(cfg.get()) + sizeof(config_t);
    std::memset(begin, 'a', static_cast<size_t>(end - begin));
    return is_valid_config(*cfg);
}

// Records the order of the calls: E/S/A = start Ethernet/station/access point, e/w = stop Ethernet/Wi-Fi
std::string calls{};
bool ethernet_works{}, station_works{}, access_point_works{};

const driver_t driver{
    [](const config_t&, const board_config_t&) {
        calls += 'E';
        return ethernet_works;
    },
    []() { calls += 'e'; },
    [](const config_t&, const board_config_t&) {
        calls += 'S';
        return station_works;
    },
    [](const config_t&, const board_config_t&) {
        calls += 'A';
        return access_point_works;
    },
    []() { calls += 'w'; },
};

void prepare(const bool ethernet, const bool station, const bool access_point)
{
    calls.clear();
    ethernet_works     = ethernet;
    station_works      = station;
    access_point_works = access_point;
}

config_t everything()
{
    config_t cfg{};
    cfg.useStation("ssid", "password");
    cfg.useAccessPoint("ap", "password");
    return cfg;
}

board_config_t wired_board()
{
    board_config_t board{};
    board.has_ethernet = true;
    return board;
}

}  // namespace

TEST(NetConfig, NothingSelectedIsValid)
{
    EXPECT_TRUE(is_valid_config(config_t{}));
}

TEST(NetConfig, StationTimeout)
{
#if defined(CONFIG_SOC_WIFI_SUPPORT_5G)
    EXPECT_EQ(config_t{}.station_timeout_ms, 40000U) << "a scan of both bands takes 12 seconds";
#else
    EXPECT_EQ(config_t{}.station_timeout_ms, 20000U);
#endif
}

TEST(NetConfig, Band)
{
    using m5::utility::net::Band;
    EXPECT_EQ(config_t{}.wifi_band, Band::Any);
    for (auto&& band : {Band::Any, Band::Prefer5GHz, Band::Only2_4GHz, Band::Only5GHz}) {
        config_t cfg{};
        cfg.useStation("ssid", "password");
        cfg.wifi_band = band;
#if defined(CONFIG_SOC_WIFI_SUPPORT_5G)
        EXPECT_TRUE(is_valid_config(cfg)) << static_cast<int>(band);
#else
        // Not on a chip without 5 GHz. Prefer5GHz only says what would be better
        EXPECT_EQ(is_valid_config(cfg), band != Band::Only5GHz) << static_cast<int>(band);
#endif
    }
}

TEST(NetConfig, SsidLength)
{
    EXPECT_TRUE(valid_station("", "")) << "use the stored config";
    EXPECT_TRUE(valid_station(std::string(32, 's'), "password"));
    EXPECT_FALSE(valid_station(std::string(33, 's'), "password"));
    EXPECT_FALSE(valid_station(std::string(40, 's'), "password"));

    EXPECT_FALSE(valid_access_point("", "password"));
    EXPECT_TRUE(valid_access_point("s", "password"));
    EXPECT_TRUE(valid_access_point(std::string(32, 's'), "password"));
    EXPECT_FALSE(valid_access_point(std::string(33, 's'), "password"));
}

TEST(NetConfig, PasswordLength)
{
    for (auto&& valid : {valid_station, valid_access_point}) {
        EXPECT_TRUE(valid("ssid", "")) << "open network";
        EXPECT_FALSE(valid("ssid", std::string(7, 'p')));
        EXPECT_TRUE(valid("ssid", std::string(8, 'p')));
        EXPECT_TRUE(valid("ssid", std::string(63, 'p')));
        EXPECT_FALSE(valid("ssid", std::string(65, 'a')));
    }
    // 64 hexadecimal digits are the key itself
    EXPECT_TRUE(valid_station("ssid", std::string(32, 'a') + std::string(16, 'F') + std::string(16, '0')));
    EXPECT_FALSE(valid_station("ssid", std::string(63, 'a') + 'g'));
    EXPECT_FALSE(valid_access_point("ssid", std::string(64, 'a')));
}

TEST(NetConfig, NullIsEmpty)
{
    config_t cfg{};
    cfg.useStation(nullptr, nullptr);
    EXPECT_TRUE(cfg.use_station);
    EXPECT_STREQ(cfg.station_ssid, "");
    EXPECT_STREQ(cfg.station_password, "");
    EXPECT_TRUE(is_valid_config(cfg));

    config_t ap{};
    ap.useAccessPoint(nullptr, nullptr);
    EXPECT_FALSE(is_valid_config(ap));
}

TEST(NetConfig, AccessPointLimits)
{
    auto valid = [](const uint8_t channel, const uint8_t max_clients) {
        config_t cfg{};
        cfg.useAccessPoint("ssid", "password", channel, max_clients);
        return is_valid_config(cfg);
    };
    EXPECT_FALSE(valid(0, 4));
    EXPECT_TRUE(valid(1, 4));
    EXPECT_TRUE(valid(13, 4));
    EXPECT_FALSE(valid(14, 4));
    EXPECT_FALSE(valid(1, 0));
    EXPECT_TRUE(valid(1, 1));
    EXPECT_TRUE(valid(1, 10));
    EXPECT_FALSE(valid(1, 11));
}

TEST(NetConfig, AccessPointAddress)
{
    auto valid = [](const char* address) {
        config_t cfg{};
        cfg.useAccessPoint("ssid", "password");
        cfg.setAccessPointAddress(address);
        return is_valid_config(cfg);
    };
    // Empty for the default of ESP-IDF
    EXPECT_TRUE(valid(nullptr));
    EXPECT_TRUE(valid(""));
    EXPECT_TRUE(valid("10.10.0.1"));
    EXPECT_TRUE(valid("172.16.0.1"));
    EXPECT_TRUE(valid("192.168.100.254"));
    // Not an address of a host in its /24
    EXPECT_FALSE(valid("10.10.0.0"));
    EXPECT_FALSE(valid("10.10.0.255"));
    EXPECT_FALSE(valid("0.1.2.3"));
    EXPECT_FALSE(valid("127.0.0.1"));
    EXPECT_FALSE(valid("224.0.0.1"));
    EXPECT_FALSE(valid("255.255.255.254"));
    // Not an address
    EXPECT_FALSE(valid("10.10.0"));
    EXPECT_FALSE(valid("10.10.0.1.1"));
    EXPECT_FALSE(valid("10.10.0.256"));
    EXPECT_FALSE(valid("10.10.0.x"));
    EXPECT_FALSE(valid("10..0.1"));
    EXPECT_FALSE(valid(" 10.10.0.1"));
    EXPECT_FALSE(valid("10.10.0.1 "));
    EXPECT_FALSE(valid("010.10.0.1")) << "a leading zero is octal elsewhere";
    EXPECT_FALSE(valid("10.10.0.1000000000"));

    // Kept over useAccessPoint(), and not checked without an access point
    config_t cfg{};
    cfg.setAccessPointAddress("10.10.0.1");
    cfg.useAccessPoint("ssid", "password");
    EXPECT_STREQ(cfg.access_point_address, "10.10.0.1");
    config_t station{};
    station.useStation("ssid", "password");
    station.setAccessPointAddress("x");
    EXPECT_TRUE(is_valid_config(station));
}

TEST(NetConfig, Unterminated)
{
    EXPECT_FALSE(valid_unterminated(true, &config_t::station_ssid));
    EXPECT_FALSE(valid_unterminated(true, &config_t::station_password));
    EXPECT_FALSE(valid_unterminated(false, &config_t::access_point_ssid));
    EXPECT_FALSE(valid_unterminated(false, &config_t::access_point_password));
    EXPECT_FALSE(valid_unterminated(false, &config_t::access_point_address));
}

TEST(NetConfig, KeepsItsOwnCopy)
{
    char ssid[]     = "first";
    char password[] = "password1";
    config_t cfg{};
    cfg.useStation(ssid, password);
    std::memset(ssid, 'x', sizeof(ssid) - 1);
    std::memset(password, 'x', sizeof(password) - 1);
    EXPECT_STREQ(cfg.station_ssid, "first");
    EXPECT_STREQ(cfg.station_password, "password1");

    // A shorter string leaves nothing of the previous one
    cfg.useStation("2nd", "");
    EXPECT_STREQ(cfg.station_ssid, "2nd");
    EXPECT_STREQ(cfg.station_password, "");
}

TEST(NetOrder, EthernetFirst)
{
    prepare(true, true, true);
    EXPECT_EQ(try_in_order(everything(), wired_board(), driver), Mode::Ethernet);
    EXPECT_EQ(calls, "E");

    prepare(false, true, true);
    EXPECT_EQ(try_in_order(everything(), wired_board(), driver), Mode::Station);
    EXPECT_EQ(calls, "EeS");
}

TEST(NetOrder, FallsBackAndStops)
{
    prepare(false, false, true);
    EXPECT_EQ(try_in_order(everything(), wired_board(), driver), Mode::AccessPoint);
    EXPECT_EQ(calls, "EeSwA") << "what failed is stopped before the next one starts";
}

TEST(NetOrder, SkipsWhatIsNotAvailable)
{
    // The board has no Ethernet
    prepare(true, true, true);
    EXPECT_EQ(try_in_order(everything(), board_config_t{}, driver), Mode::Station);
    EXPECT_EQ(calls, "S");

    // Ethernet is not wanted
    config_t cfg = everything();
    cfg.ethernet = false;
    prepare(true, true, true);
    EXPECT_EQ(try_in_order(cfg, wired_board(), driver), Mode::Station);
    EXPECT_EQ(calls, "S");

    // Only what was asked for is tried
    config_t ap{};
    ap.useAccessPoint("ap", "password");
    prepare(true, true, true);
    EXPECT_EQ(try_in_order(ap, board_config_t{}, driver), Mode::AccessPoint);
    EXPECT_EQ(calls, "A");

    // The board has no radio
    board_config_t no_wifi{};
    no_wifi.has_wifi = false;
    prepare(true, true, true);
    EXPECT_EQ(try_in_order(everything(), no_wifi, driver), Mode::None);
    EXPECT_EQ(calls, "");
}

TEST(NetOrder, AllFail)
{
    prepare(false, false, false);
    EXPECT_EQ(try_in_order(everything(), wired_board(), driver), Mode::None);
    EXPECT_EQ(calls, "EeSwAw");
}

TEST(NetBoard, CoreP4X)
{
    const board_config_t board = m5::utility::net::boardConfigCoreP4X();
    EXPECT_FALSE(board.has_wifi) << "Wi-Fi needs an add-on board";
    EXPECT_TRUE(board.has_ethernet);
    EXPECT_EQ(board.eth_mdc, 31);
    EXPECT_EQ(board.eth_mdio, 36);
    EXPECT_EQ(board.eth_reset, 52);
    EXPECT_EQ(board.eth_phy_addr, 1);
    const int8_t rmii[7]{32, 33, 41, 35, 28, 29, 30};
    const int8_t sdio[7]{43, 44, 45, 46, 47, 48, 42};
    for (int i = 0; i < 7; ++i) {
        EXPECT_EQ(board.eth_rmii[i], rmii[i]) << i;
        EXPECT_EQ(board.sdio[i], sdio[i]) << i;
    }

    // With and without the add-on board
    prepare(false, true, true);
    EXPECT_EQ(try_in_order(everything(), board, driver), Mode::None);
    EXPECT_EQ(calls, "Ee");
    board_config_t with_wifi = board;
    with_wifi.has_wifi       = true;
    prepare(false, true, true);
    EXPECT_EQ(try_in_order(everything(), with_wifi, driver), Mode::Station);
    EXPECT_EQ(calls, "EeS");
}

TEST(NetBoard, Tab5)
{
    const board_config_t board = m5::utility::net::boardConfigTab5();
    EXPECT_TRUE(board.has_wifi) << "ESP32-C6 on the board";
    EXPECT_FALSE(board.has_ethernet);
    const int8_t sdio[7]{12, 13, 11, 10, 9, 8, 15};
    for (int i = 0; i < 7; ++i) {
        EXPECT_EQ(board.sdio[i], sdio[i]) << i;
    }
}

// This file does not include M5Unified, which only ESP32-P4 needs
#if !defined(CONFIG_IDF_TARGET_ESP32P4)
TEST(NetBoard, WithoutM5Unified)
{
    const board_config_t board = m5::utility::net::boardConfig();
    EXPECT_TRUE(board.has_wifi);
    EXPECT_FALSE(board.has_ethernet);
    // Not called, because that would initialize the network stack on hardware
    bool (*const begin)(const config_t&) = &m5::utility::net::begin;
    EXPECT_NE(begin, nullptr);
}
#endif

namespace {

uint32_t make_ipv4(const uint8_t a, const uint8_t b, const uint8_t c, const uint8_t d)
{
    const uint8_t bytes[4]{a, b, c, d};
    uint32_t address{};
    std::memcpy(&address, bytes, sizeof(address));
    return address;
}

}  // namespace

TEST(NetIp, Format)
{
    char buf[16]{};
    EXPECT_TRUE(format_ip(buf, sizeof(buf), make_ipv4(192, 168, 4, 1)));
    EXPECT_STREQ(buf, "192.168.4.1");
    EXPECT_TRUE(format_ip(buf, 16, make_ipv4(255, 255, 255, 255)));
    EXPECT_STREQ(buf, "255.255.255.255");
    EXPECT_FALSE(format_ip(buf, 15, make_ipv4(255, 255, 255, 255)));
    EXPECT_STREQ(buf, "");
    EXPECT_FALSE(format_ip(nullptr, 16, make_ipv4(192, 168, 4, 1)));
    EXPECT_FALSE(format_ip(buf, 0, make_ipv4(192, 168, 4, 1)));
}

namespace {

ipv6_t make_ipv6(const uint16_t g0, const uint16_t g1, const uint16_t g2, const uint16_t g3, const uint16_t g4,
                 const uint16_t g5, const uint16_t g6, const uint16_t g7)
{
    const uint16_t groups[8]{g0, g1, g2, g3, g4, g5, g6, g7};
    ipv6_t address{};
    for (size_t i = 0; i < 8; ++i) {
        address.bytes[i * 2]     = static_cast<uint8_t>(groups[i] >> 8);
        address.bytes[i * 2 + 1] = static_cast<uint8_t>(groups[i] & 0xFF);
    }
    return address;
}

std::string to_string(const ipv6_t& address)
{
    char buf[IP_LENGTH]{};
    EXPECT_TRUE(format_ipv6(buf, sizeof(buf), address));
    return buf;
}

// What has arrived, and how long ago
progress_t progress(const bool ipv4, const Ipv6Kind ipv6, const bool dns, const uint32_t elapsed_ms)
{
    progress_t p{};
    p.ipv4          = ipv4;
    p.ipv6          = ipv6;
    p.dns           = dns;
    p.since_ipv4_ms = ipv4 ? elapsed_ms : 0;
    p.since_ipv6_ms = ipv6 != Ipv6Kind::None ? elapsed_ms : 0;
    return p;
}

}  // namespace

TEST(NetIp, Parse)
{
    uint32_t address{};
    EXPECT_TRUE(parse_ipv4("192.168.4.1", address));
    EXPECT_EQ(address, make_ipv4(192, 168, 4, 1));
    EXPECT_TRUE(parse_ipv4("255.255.255.255", address));
    EXPECT_EQ(address, make_ipv4(255, 255, 255, 255));
    EXPECT_TRUE(parse_ipv4("0.0.0.0", address));
    EXPECT_EQ(address, make_ipv4(0, 0, 0, 0));
    EXPECT_FALSE(parse_ipv4(nullptr, address));
    EXPECT_FALSE(parse_ipv4("", address));
    EXPECT_FALSE(parse_ipv4("1.2.3", address));
    EXPECT_FALSE(parse_ipv4("1.2.3.4.", address));
    EXPECT_FALSE(parse_ipv4("1.2.3.-4", address));
    EXPECT_FALSE(parse_ipv4("1.2.3.0x4", address));
    EXPECT_FALSE(parse_ipv4("1.2.3.04", address));
    EXPECT_FALSE(parse_ipv4("1.2.3.1000", address));
}

TEST(NetIpv6, Format)
{
    // The examples of RFC 5952: lower case, no leading zeros, the longest run of zeros becomes "::"
    EXPECT_EQ(to_string(make_ipv6(0x2001, 0xdb8, 0, 0, 0, 0, 0, 0x1234)), "2001:db8::1234");
    EXPECT_EQ(to_string(make_ipv6(0, 0, 0, 0, 0, 0, 0, 0)), "::");
    EXPECT_EQ(to_string(make_ipv6(0, 0, 0, 0, 0, 0, 0, 1)), "::1");
    EXPECT_EQ(to_string(make_ipv6(0x2001, 0, 0, 0, 0, 0, 0, 0)), "2001::");
    EXPECT_EQ(to_string(make_ipv6(0xfe80, 0, 0, 0, 0, 0, 0, 1)), "fe80::1");
    EXPECT_EQ(to_string(make_ipv6(0x2001, 0xdb8, 0, 1, 1, 1, 1, 1)), "2001:db8:0:1:1:1:1:1") << "a single zero stays";
    EXPECT_EQ(to_string(make_ipv6(0x2001, 0xdb8, 0, 0, 1, 0, 0, 1)), "2001:db8::1:0:0:1") << "the first of the same";
    EXPECT_EQ(to_string(make_ipv6(0x2001, 0, 0, 1, 0, 0, 0, 1)), "2001:0:0:1::1") << "the longest";
    EXPECT_EQ(to_string(make_ipv6(0x2001, 0xDB8, 0xABCD, 0xEF01, 0x10, 0x200, 0x3000, 0xF)),
              "2001:db8:abcd:ef01:10:200:3000:f");
    EXPECT_EQ(to_string(make_ipv6(0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF)),
              "ffff:ffff:ffff:ffff:ffff:ffff:ffff:ffff");
}

TEST(NetIpv6, FormatBuffer)
{
    const ipv6_t longest = make_ipv6(0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF);
    char buf[IP_LENGTH]{};
    EXPECT_TRUE(format_ipv6(buf, 40, longest));
    EXPECT_EQ(std::strlen(buf), 39U);
    EXPECT_FALSE(format_ipv6(buf, 39, longest));
    EXPECT_STREQ(buf, "") << "not a part of the address";
    EXPECT_FALSE(format_ipv6(nullptr, sizeof(buf), longest));
    EXPECT_FALSE(format_ipv6(buf, 0, longest));
}

TEST(NetIpv6, Kind)
{
    EXPECT_EQ(ipv6_kind(make_ipv6(0x2001, 0xdb8, 0, 0, 0, 0, 0, 1)), Ipv6Kind::Global);
    EXPECT_EQ(ipv6_kind(make_ipv6(0x2000, 0, 0, 0, 0, 0, 0, 0)), Ipv6Kind::Global);
    EXPECT_EQ(ipv6_kind(make_ipv6(0x3fff, 0, 0, 0, 0, 0, 0, 1)), Ipv6Kind::Global);
    EXPECT_EQ(ipv6_kind(make_ipv6(0xfd00, 0, 0, 0, 0, 0, 0, 1)), Ipv6Kind::UniqueLocal);
    EXPECT_EQ(ipv6_kind(make_ipv6(0xfc00, 0, 0, 0, 0, 0, 0, 1)), Ipv6Kind::UniqueLocal);

    EXPECT_EQ(ipv6_kind(make_ipv6(0xfe80, 0, 0, 0, 0, 0, 0, 1)), Ipv6Kind::None) << "link-local";
    EXPECT_EQ(ipv6_kind(make_ipv6(0, 0, 0, 0, 0, 0, 0, 1)), Ipv6Kind::None) << "loopback";
    EXPECT_EQ(ipv6_kind(make_ipv6(0, 0, 0, 0, 0, 0, 0, 0)), Ipv6Kind::None) << "unspecified";
    EXPECT_EQ(ipv6_kind(make_ipv6(0xff02, 0, 0, 0, 0, 0, 0, 1)), Ipv6Kind::None) << "multicast";
    EXPECT_EQ(ipv6_kind(make_ipv6(0x4000, 0, 0, 0, 0, 0, 0, 1)), Ipv6Kind::None) << "not assigned";
    EXPECT_EQ(ipv6_kind(make_ipv6(0, 0, 0, 0, 0, 0xffff, 0xc000, 0x201)), Ipv6Kind::None) << "IPv4-mapped";
}

TEST(NetComplete, PrefersIpv4)
{
    auto complete = [](const progress_t& p) { return is_complete(p, false, true, true); };

    EXPECT_FALSE(complete(progress(false, Ipv6Kind::None, false, 0)));
    EXPECT_FALSE(complete(progress(false, Ipv6Kind::None, true, 60000))) << "a DNS server alone is not an address";
    EXPECT_TRUE(complete(progress(true, Ipv6Kind::None, false, 0))) << "as fast as without IPv6";
    EXPECT_TRUE(complete(progress(true, Ipv6Kind::Global, false, 0)));

    EXPECT_FALSE(complete(progress(false, Ipv6Kind::Global, true, FAMILY_WAIT_MS - 1))) << "IPv4 may be slower";
    EXPECT_TRUE(complete(progress(false, Ipv6Kind::Global, true, FAMILY_WAIT_MS)));
    EXPECT_TRUE(complete(progress(false, Ipv6Kind::Global, false, FAMILY_WAIT_MS)));
    EXPECT_FALSE(complete(progress(false, Ipv6Kind::UniqueLocal, true, 60000))) << "may lead nowhere";
}

TEST(NetComplete, PrefersIpv6)
{
    auto complete = [](const progress_t& p) { return is_complete(p, true, true, true); };

    EXPECT_FALSE(complete(progress(false, Ipv6Kind::None, true, 60000)));
    EXPECT_FALSE(complete(progress(true, Ipv6Kind::None, true, FAMILY_WAIT_MS - 1))) << "IPv6 may be slower";
    EXPECT_TRUE(complete(progress(true, Ipv6Kind::None, true, FAMILY_WAIT_MS)));
    EXPECT_TRUE(complete(progress(true, Ipv6Kind::UniqueLocal, false, 0)));
    EXPECT_TRUE(complete(progress(true, Ipv6Kind::Global, false, 0)));

    for (auto&& kind : {Ipv6Kind::UniqueLocal, Ipv6Kind::Global}) {
        EXPECT_TRUE(complete(progress(false, kind, true, 0)));
        EXPECT_FALSE(complete(progress(false, kind, false, FAMILY_WAIT_MS - 1))) << "names cannot be resolved yet";
        EXPECT_TRUE(complete(progress(false, kind, false, FAMILY_WAIT_MS)));

        // Out of reach without an IPv4 address
        progress_t p = progress(false, kind, false, 0);
        p.ipv4_dns   = true;
        EXPECT_FALSE(complete(p));
    }
}

TEST(NetComplete, OnlyOneFamilyIsPossible)
{
    // IPv6 never comes, so there is nothing to wait for
    EXPECT_TRUE(is_complete(progress(true, Ipv6Kind::None, true, 0), true, true, false));
    // IPv4 never comes, whatever is preferred
    EXPECT_TRUE(is_complete(progress(false, Ipv6Kind::Global, true, 0), false, false, true));
    EXPECT_TRUE(is_complete(progress(false, Ipv6Kind::UniqueLocal, true, 0), false, false, true));
    EXPECT_FALSE(is_complete(progress(false, Ipv6Kind::UniqueLocal, false, FAMILY_WAIT_MS - 1), false, false, true));
    EXPECT_TRUE(is_complete(progress(false, Ipv6Kind::UniqueLocal, false, FAMILY_WAIT_MS), false, false, true));
}

namespace {

constexpr uint32_t ADDRESS_WAIT_MS{30};
constexpr uint32_t ADDRESS_DELAY_MS{ADDRESS_WAIT_MS + 5};  // delay() can be a little shorter on hardware

// The address as a string, empty if there is none
std::string get(const AddressState& state, const Family family, const bool prefer_ipv6 = false)
{
    char buf[IP_LENGTH]{"garbage"};
    const bool result = state.get(buf, sizeof(buf), family, prefer_ipv6);
    EXPECT_EQ(result, buf[0] != '\0');
    return buf;
}

}  // namespace

TEST(NetAddress, Preference)
{
    AddressState state{};
    EXPECT_FALSE(state.any());
    for (auto&& family : {Family::Any, Family::IPv4, Family::IPv6}) {
        EXPECT_EQ(get(state, family), "");
    }

    state.setIpv4(make_ipv4(192, 168, 1, 10));
    EXPECT_TRUE(state.any());
    for (auto&& prefer : {false, true}) {
        EXPECT_EQ(get(state, Family::Any, prefer), "192.168.1.10") << prefer;
        EXPECT_EQ(get(state, Family::IPv4, prefer), "192.168.1.10") << prefer;
        EXPECT_EQ(get(state, Family::IPv6, prefer), "") << prefer;
    }

    state.addIpv6(make_ipv6(0x2001, 0xdb8, 0, 0, 0, 0, 0, 1));
    EXPECT_EQ(get(state, Family::Any, false), "192.168.1.10");
    EXPECT_EQ(get(state, Family::Any, true), "2001:db8::1");
    for (auto&& prefer : {false, true}) {
        EXPECT_EQ(get(state, Family::IPv4, prefer), "192.168.1.10") << prefer;
        EXPECT_EQ(get(state, Family::IPv6, prefer), "2001:db8::1") << prefer;
    }

    char small[16]{"garbage"};
    EXPECT_FALSE(state.get(small, 8, Family::IPv6, false));
    EXPECT_STREQ(small, "");
    EXPECT_FALSE(state.get(nullptr, 16, Family::Any, false));
}

TEST(NetAddress, GlobalBeforeUniqueLocal)
{
    const ipv6_t unique_local = make_ipv6(0xfd00, 0, 0, 0, 0, 0, 0, 1);
    const ipv6_t global       = make_ipv6(0x2001, 0xdb8, 0, 0, 0, 0, 0, 1);

    AddressState state{};
    state.addIpv6(unique_local);
    EXPECT_TRUE(state.any());
    EXPECT_EQ(get(state, Family::IPv6), "fd00::1");
    EXPECT_EQ(state.progress(false).ipv6, Ipv6Kind::UniqueLocal);
    state.addIpv6(global);
    EXPECT_EQ(get(state, Family::IPv6), "2001:db8::1");
    EXPECT_EQ(state.progress(false).ipv6, Ipv6Kind::Global);

    state.clear();
    state.addIpv6(global);
    state.addIpv6(unique_local);
    EXPECT_EQ(get(state, Family::IPv6), "2001:db8::1");
    EXPECT_EQ(state.progress(false).ipv6, Ipv6Kind::Global);
}

TEST(NetAddress, LateIpv4)
{
    AddressState state{};
    state.addIpv6(make_ipv6(0x2001, 0xdb8, 0, 0, 0, 0, 0, 1));
    EXPECT_EQ(get(state, Family::Any), "2001:db8::1");
    EXPECT_TRUE(state.any());
    state.setIpv4(make_ipv4(192, 168, 1, 10));
    EXPECT_TRUE(state.any());
    EXPECT_EQ(get(state, Family::Any), "192.168.1.10");
}

TEST(NetAddress, LostIpv4)
{
    AddressState state{};
    state.setIpv4(make_ipv4(192, 168, 1, 10));
    state.addIpv6(make_ipv6(0x2001, 0xdb8, 0, 0, 0, 0, 0, 1));
    state.setIpv4(0);
    EXPECT_TRUE(state.any());
    EXPECT_EQ(get(state, Family::Any), "2001:db8::1");
    EXPECT_EQ(get(state, Family::IPv4), "");
    EXPECT_FALSE(state.progress(false).ipv4);
}

TEST(NetAddress, LinkLocalIsIgnored)
{
    AddressState state{};
    state.addIpv6(make_ipv6(0xfe80, 0, 0, 0, 0, 0, 0, 1));
    EXPECT_FALSE(state.any());
    EXPECT_EQ(get(state, Family::IPv6), "");
    EXPECT_EQ(state.progress(false).ipv6, Ipv6Kind::None);
}

TEST(NetAddress, Progress)
{
    const uint32_t ipv4 = make_ipv4(192, 168, 1, 10);
    const ipv6_t global = make_ipv6(0x2001, 0xdb8, 0, 0, 0, 0, 0, 1);
    AddressState state{};
    EXPECT_TRUE(state.progress(true).dns);
    EXPECT_FALSE(state.progress(true).ipv4_dns);
    EXPECT_FALSE(state.progress(false, true).dns);
    EXPECT_TRUE(state.progress(false, true).ipv4_dns);

    state.setIpv4(ipv4);
    m5::utility::delay(ADDRESS_DELAY_MS);
    state.addIpv6(global);
    EXPECT_GE(state.progress(false).since_ipv4_ms, ADDRESS_WAIT_MS);
    EXPECT_LT(state.progress(false).since_ipv6_ms, ADDRESS_WAIT_MS);

    // The same address once more (DHCP renewal, router advertisement) does not start the time again
    m5::utility::delay(ADDRESS_DELAY_MS);
    state.setIpv4(ipv4);
    state.addIpv6(global);
    EXPECT_GE(state.progress(false).since_ipv4_ms, ADDRESS_WAIT_MS * 2);
    EXPECT_GE(state.progress(false).since_ipv6_ms, ADDRESS_WAIT_MS);
}

TEST(NetAddress, Clear)
{
    AddressState state{};
    state.setIpv4(make_ipv4(192, 168, 1, 10));
    state.addIpv6(make_ipv6(0x2001, 0xdb8, 0, 0, 0, 0, 0, 1));
    state.addIpv6(make_ipv6(0xfd00, 0, 0, 0, 0, 0, 0, 1));
    m5::utility::delay(ADDRESS_DELAY_MS);
    state.clear();
    EXPECT_FALSE(state.any());
    EXPECT_EQ(get(state, Family::Any), "");
    EXPECT_FALSE(state.progress(false).ipv4);
    EXPECT_EQ(state.progress(false).ipv6, Ipv6Kind::None);

    state.setIpv4(make_ipv4(192, 168, 1, 10));
    state.addIpv6(make_ipv6(0x2001, 0xdb8, 0, 0, 0, 0, 0, 1));
    EXPECT_LT(state.progress(false).since_ipv4_ms, ADDRESS_WAIT_MS);
    EXPECT_LT(state.progress(false).since_ipv6_ms, ADDRESS_WAIT_MS);
}

TEST(NetAddress, WaitTimesOut)
{
    AddressState state{};
    auto start_at = m5::utility::millis();
    EXPECT_FALSE(wait_for_address(state, false, ADDRESS_WAIT_MS));
    EXPECT_GE(m5::utility::elapsedSince(start_at), ADDRESS_WAIT_MS);

    // Not what was waited for, but better than nothing
    state.addIpv6(make_ipv6(0xfd00, 0, 0, 0, 0, 0, 0, 1));
    start_at = m5::utility::millis();
    EXPECT_TRUE(wait_for_address(state, false, ADDRESS_WAIT_MS));
    EXPECT_GE(m5::utility::elapsedSince(start_at), ADDRESS_WAIT_MS);
}

TEST(NetAddress, WaitAsksForDnsOnce)
{
    static int calls{};
    calls            = 0;
    const auto count = []() {
        ++calls;
        return true;
    };

    AddressState state{};
    state.addIpv6(make_ipv6(0xfd00, 0, 0, 0, 0, 0, 0, 1));
    EXPECT_TRUE(wait_for_address(state, true, ADDRESS_WAIT_MS * 3, count));
    EXPECT_EQ(calls, 1);

    state.setIpv4(make_ipv4(192, 168, 1, 10));
    EXPECT_TRUE(wait_for_address(state, true, ADDRESS_WAIT_MS * 3, count));
    EXPECT_EQ(calls, 1) << "IPv4 brings its own DNS server";
}

TEST(NetAddress, WaitAsksAgainUntilItCan)
{
    // Not before the link is up: the interface is set up again then, which drops what was started
    static int calls{};
    calls                = 0;
    const auto link_late = []() { return ++calls >= 3; };
    AddressState state{};
    state.addIpv6(make_ipv6(0xfd00, 0, 0, 0, 0, 0, 0, 1));
    EXPECT_TRUE(wait_for_address(state, true, ADDRESS_WAIT_MS * 5, link_late));
    EXPECT_EQ(calls, 3);
}

TEST(NetAddress, WantsDhcp6)
{
    // All of it has to fit into the time of Ethernet: the address, and asking the router again (both up to 4 seconds)
    EXPECT_LT(4000 + DHCP6_DELAY_MS + 4000, config_t{}.ethernet_ip_timeout_ms);
    for (auto&& kind : {Ipv6Kind::UniqueLocal, Ipv6Kind::Global}) {
        EXPECT_TRUE(wants_dhcp6(progress(false, kind, false, 0), true, true));
        EXPECT_TRUE(wants_dhcp6(progress(false, kind, false, 0), false, false));
        EXPECT_FALSE(wants_dhcp6(progress(false, kind, false, DHCP6_DELAY_MS - 1), false, true))
            << "IPv4 is on its way";
        EXPECT_TRUE(wants_dhcp6(progress(false, kind, false, DHCP6_DELAY_MS), false, true));
        for (auto&& prefer : {false, true}) {
            EXPECT_FALSE(wants_dhcp6(progress(false, kind, true, DHCP6_DELAY_MS), prefer, true)) << "there is a server";
            EXPECT_FALSE(wants_dhcp6(progress(true, kind, false, DHCP6_DELAY_MS), prefer, true))
                << "it would be overwritten";
        }
    }
    EXPECT_FALSE(wants_dhcp6(progress(false, Ipv6Kind::None, false, DHCP6_DELAY_MS), true, true));

    // Nothing to wait for without IPv4: the first router advertisement can start it then
    EXPECT_TRUE(wants_dhcp6(progress(false, Ipv6Kind::None, false, 0), false, false));

    // The server of IPv4 is there some time before its address
    progress_t p = progress(false, Ipv6Kind::Global, false, DHCP6_DELAY_MS);
    p.ipv4_dns   = true;
    EXPECT_FALSE(wants_dhcp6(p, true, true));
    EXPECT_FALSE(wants_dhcp6(p, false, true));
}

namespace {

// A server is a letter: A to C came with the IPv4 address, U is an IPv4 one of the user, X to Z are IPv6, - is empty
dns_server_t make_server(const char c)
{
    dns_server_t server{};
    if (c == '-') {
        return server;
    }
    server.family   = c >= 'X' ? Family::IPv6 : Family::IPv4;
    server.words[0] = static_cast<uint32_t>(c);
    if (c >= 'X') {
        server.words[3] = 1;
        server.zone     = static_cast<uint8_t>(c - 'W');
    }
    return server;
}

constexpr size_t TABLE_MAX{4};

// The table afterwards, with a '*' if it is said to have changed
std::string arrange(const bool prefer_ipv6, const std::string& before, const std::string& learned)
{
    dns_server_t table[TABLE_MAX]{}, known[TABLE_MAX]{};
    for (size_t i = 0; i < before.size(); ++i) {
        table[i] = make_server(before[i]);
    }
    for (size_t i = 0; i < learned.size(); ++i) {
        known[i] = make_server(learned[i]);
    }
    const bool changed = arrange_dns(table, before.size(), known, learned.size(), prefer_ipv6);

    std::string after{};
    for (size_t i = 0; i < before.size(); ++i) {
        const char c                = table[i].family == Family::Any ? '-' : static_cast<char>(table[i].words[0]);
        const dns_server_t expected = make_server(c);
        EXPECT_EQ(table[i].family, expected.family);
        EXPECT_EQ(table[i].zone, expected.zone) << "the zone belongs to the server";
        EXPECT_EQ(table[i].words[3], expected.words[3]);
        after += c;
    }
    EXPECT_EQ(changed, after != before) << before << " " << after;
    return changed ? after + '*' : after;
}

}  // namespace

TEST(NetDns, ArrangePrefersIpv4)
{
    EXPECT_EQ(arrange(false, "A--", "A"), "A--");
    EXPECT_EQ(arrange(false, "X--", "A"), "AX-*");
    EXPECT_EQ(arrange(false, "XY-", "A"), "AXY*");
    EXPECT_EQ(arrange(false, "XYA", "A"), "AXY*");
    EXPECT_EQ(arrange(false, "AXY", "A"), "AXY");
    EXPECT_EQ(arrange(false, "X", "A"), "A*") << "room for only one";
    EXPECT_EQ(arrange(false, "XYZ", "A"), "AXY*");
    // The router gave two of them
    EXPECT_EQ(arrange(false, "XB-", "AB"), "ABX*");
    EXPECT_EQ(arrange(false, "XY-", "AB"), "ABX*");
    EXPECT_EQ(arrange(false, "AB-", "AB"), "AB-");
    EXPECT_EQ(arrange(false, "XY-", "ABC"), "ABX*") << "one of the others stays";
    // The next router advertisement writes from the first place again, over what has been arranged
    EXPECT_EQ(arrange(false, "XX-", "A"), "AX-*");
    EXPECT_EQ(arrange(false, "XYY", "A"), "AXY*");
}

TEST(NetDns, ArrangePrefersIpv6)
{
    EXPECT_EQ(arrange(true, "XY-", "A"), "XYA*");
    EXPECT_EQ(arrange(true, "X--", "A"), "XA-*");
    EXPECT_EQ(arrange(true, "AX-", "A"), "XA-*");
    EXPECT_EQ(arrange(true, "XA-", "A"), "XA-");
    EXPECT_EQ(arrange(true, "A--", "A"), "A--");
    EXPECT_EQ(arrange(true, "XYZ", "A"), "XYA*") << "one of the others stays";
    EXPECT_EQ(arrange(true, "X", "A"), "X") << "room for only one";
    EXPECT_EQ(arrange(true, "XB-", "AB"), "XAB*");
}

TEST(NetDns, ArrangeLeavesTheUserAlone)
{
    for (auto&& prefer : {false, true}) {
        EXPECT_EQ(arrange(prefer, "U--", "A"), "U--");
        EXPECT_EQ(arrange(prefer, "UX-", "A"), "UX-");
        EXPECT_EQ(arrange(prefer, "XU-", "A"), "XU-");
        EXPECT_EQ(arrange(prefer, "X--", ""), "X--") << "nothing is known of IPv4";
        EXPECT_EQ(arrange(prefer, "U--", ""), "U--");
        EXPECT_EQ(arrange(prefer, "---", "A"), "---") << "cleared";
    }
}

TEST(NetFamilyOrder, All)
{
    auto order = [](const bool prefer_ipv6, const bool has_ipv4, const bool has_ipv6) {
        Family families[2]{Family::Any, Family::Any};
        const size_t count = family_order(families, prefer_ipv6, has_ipv4, has_ipv6);
        std::string result{};
        for (size_t i = 0; i < count; ++i) {
            result += families[i] == Family::IPv4 ? '4' : families[i] == Family::IPv6 ? '6' : '?';
        }
        return result;
    };
    EXPECT_EQ(order(false, false, false), "");
    EXPECT_EQ(order(false, true, false), "4");
    EXPECT_EQ(order(false, false, true), "6");
    EXPECT_EQ(order(false, true, true), "46");
    EXPECT_EQ(order(true, false, false), "");
    EXPECT_EQ(order(true, true, false), "4");
    EXPECT_EQ(order(true, false, true), "6");
    EXPECT_EQ(order(true, true, true), "64");
}

namespace {

constexpr uint64_t COOKIE{0x0123456789ABCDEFULL};
constexpr uint32_t NTP_2026{3976214400UL};  // 2026-01-01 00:00:00 UTC, in seconds since 1900
constexpr int64_t UNIX_2026_US{1767225600LL * 1000000};

struct ntp_reply_t {
    uint8_t packet[NTP_PACKET_SIZE]{};

    ntp_reply_t()
    {
        packet[0] = 0x24;  // No leap second warning, version 4, server
        packet[1] = 2;     // Stratum
        put(24, 0x01234567, 0x89ABCDEF);
        put(32, NTP_2026, 0);
        put(40, NTP_2026, 0);
    }
    void put(const size_t offset, const uint32_t seconds, const uint32_t fraction)
    {
        for (size_t i = 0; i < 4; ++i) {
            packet[offset + i]     = static_cast<uint8_t>(seconds >> (24 - 8 * i));
            packet[offset + 4 + i] = static_cast<uint8_t>(fraction >> (24 - 8 * i));
        }
    }
    bool parse(int64_t& unix_us, const uint32_t round_trip_us = 0) const
    {
        return parse_ntp_reply(unix_us, packet, sizeof(packet), COOKIE, round_trip_us);
    }
    bool rejected() const
    {
        int64_t unix_us{-1};
        return !parse(unix_us) && unix_us == -1;
    }
};

}  // namespace

TEST(NetNtp, Request)
{
    uint8_t packet[NTP_PACKET_SIZE]{};
    std::memset(packet, 0xFF, sizeof(packet));
    build_ntp_request(packet, COOKIE);
    EXPECT_EQ(packet[0], 0x23) << "version 4, client";
    for (size_t i = 1; i < 40; ++i) {
        EXPECT_EQ(packet[i], 0) << i;
    }
    const uint8_t expected[8]{0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF};
    EXPECT_EQ(std::memcmp(packet + 40, expected, sizeof(expected)), 0);
}

TEST(NetNtp, Reply)
{
    ntp_reply_t reply{};
    int64_t unix_us{};
    EXPECT_TRUE(reply.parse(unix_us));
    EXPECT_EQ(unix_us, UNIX_2026_US);

    // Half of the way there and back
    EXPECT_TRUE(reply.parse(unix_us, 30000));
    EXPECT_EQ(unix_us, UNIX_2026_US + 15000);

    // The server held the request for 0.25 seconds, which is not a part of the way
    reply.put(40, NTP_2026, 0x40000000);
    EXPECT_TRUE(reply.parse(unix_us, 270000));
    EXPECT_EQ(unix_us, UNIX_2026_US + 250000 + 10000);

    // A server that claims more than the whole round trip
    EXPECT_TRUE(reply.parse(unix_us, 100000));
    EXPECT_EQ(unix_us, UNIX_2026_US + 250000);
}

TEST(NetNtp, ReplyAfter2036)
{
    // The seconds start from 0 again at 2036-02-07 06:28:16 UTC
    ntp_reply_t reply{};
    int64_t unix_us{};
    reply.put(32, 0xFFFFFFFF, 0);
    reply.put(40, 0xFFFFFFFF, 0);
    EXPECT_TRUE(reply.parse(unix_us));
    EXPECT_EQ(unix_us, 2085978495LL * 1000000);
    reply.put(32, 1, 0);
    reply.put(40, 1, 0);
    EXPECT_TRUE(reply.parse(unix_us));
    EXPECT_EQ(unix_us, 2085978497LL * 1000000);
}

TEST(NetNtp, ReplyRejected)
{
    const ntp_reply_t good{};
    int64_t unix_us{-1};
    EXPECT_FALSE(parse_ntp_reply(unix_us, nullptr, NTP_PACKET_SIZE, COOKIE, 0));
    EXPECT_FALSE(parse_ntp_reply(unix_us, good.packet, NTP_PACKET_SIZE - 1, COOKIE, 0));
    EXPECT_FALSE(parse_ntp_reply(unix_us, good.packet, NTP_PACKET_SIZE, COOKIE + 1, 0)) << "reply to something else";
    EXPECT_EQ(unix_us, -1);

    ntp_reply_t reply{};
    reply.packet[0] = 0x23;
    EXPECT_TRUE(reply.rejected()) << "not from a server";
    reply.packet[0] = 0xE4;
    EXPECT_TRUE(reply.rejected()) << "the server is not synchronized";

    reply           = ntp_reply_t{};
    reply.packet[1] = 0;
    EXPECT_TRUE(reply.rejected()) << "kiss-o'-death";
    reply.packet[1] = 16;
    EXPECT_TRUE(reply.rejected()) << "the server is not synchronized";

    reply = ntp_reply_t{};
    reply.put(40, 0, 0);
    EXPECT_TRUE(reply.rejected()) << "no time";

    // The clock of the server itself is wrong
    constexpr uint32_t ntp_1970{2208988800UL};
    constexpr uint32_t ntp_2020{3786825600UL};
    reply.put(40, ntp_1970 + 100, 0);
    EXPECT_TRUE(reply.rejected()) << "1970";
    reply.put(40, ntp_1970 - 100, 0);
    EXPECT_TRUE(reply.rejected()) << "1969";
    reply.put(40, ntp_2020 - 1, 0);
    EXPECT_TRUE(reply.rejected()) << "2019";
    reply.put(40, ntp_2020, 0);
    EXPECT_FALSE(reply.rejected()) << "2020";
}

TEST(NetNtp, KissOfDeath)
{
    ntp_reply_t reply{};
    reply.packet[1] = 0;
    std::memcpy(reply.packet + 12, "RATE", 4);
    char code[5]{"xxxx"};
    EXPECT_TRUE(is_kiss_of_death(code, reply.packet, NTP_PACKET_SIZE, COOKIE));
    EXPECT_STREQ(code, "RATE");
    std::memcpy(reply.packet + 12, "DENY", 4);
    EXPECT_TRUE(is_kiss_of_death(code, reply.packet, NTP_PACKET_SIZE, COOKIE));
    EXPECT_STREQ(code, "DENY");
    std::memcpy(reply.packet + 12, "RSTR", 4);
    EXPECT_TRUE(is_kiss_of_death(code, reply.packet, NTP_PACKET_SIZE, COOKIE));
    EXPECT_STREQ(code, "RSTR");

    // The other codes say nothing about asking again (RFC 5905 7.4)
    std::memcpy(reply.packet + 12, "INIT", 4);
    EXPECT_FALSE(is_kiss_of_death(code, reply.packet, NTP_PACKET_SIZE, COOKIE)) << "not synchronized yet";
    std::memcpy(reply.packet + 12, "XABC", 4);
    EXPECT_FALSE(is_kiss_of_death(code, reply.packet, NTP_PACKET_SIZE, COOKIE)) << "experimental: ignored";
    std::memcpy(reply.packet + 12, "DENY", 4);

    // Only from the server, to our request
    EXPECT_FALSE(is_kiss_of_death(code, reply.packet, NTP_PACKET_SIZE, COOKIE + 1)) << "to another request";
    EXPECT_FALSE(is_kiss_of_death(code, reply.packet, NTP_PACKET_SIZE - 1, COOKIE));
    EXPECT_FALSE(is_kiss_of_death(code, nullptr, NTP_PACKET_SIZE, COOKIE));
    reply.packet[0] = 0x23;
    EXPECT_FALSE(is_kiss_of_death(code, reply.packet, NTP_PACKET_SIZE, COOKIE)) << "not from a server";

    // A reply with a time is not one
    const ntp_reply_t good{};
    EXPECT_FALSE(is_kiss_of_death(code, good.packet, NTP_PACKET_SIZE, COOKIE));
}

TEST(NetNtp, ReplyAccepted)
{
    ntp_reply_t reply{};
    int64_t unix_us{};
    reply.packet[0] = 0x1C;
    EXPECT_TRUE(reply.parse(unix_us)) << "version 3";
    reply.packet[0] = 0x64;
    EXPECT_TRUE(reply.parse(unix_us)) << "a leap second is announced";
    reply.packet[1] = 15;
    EXPECT_TRUE(reply.parse(unix_us));
    // A longer packet has extension fields
    uint8_t longer[NTP_PACKET_SIZE + 20]{};
    std::memcpy(longer, reply.packet, NTP_PACKET_SIZE);
    EXPECT_TRUE(parse_ntp_reply(unix_us, longer, sizeof(longer), COOKIE, 0));
}

TEST(NetNtp, ServerLists)
{
    using namespace m5::utility::net;
    for (const auto* servers : {NTP_SERVERS_JP, NTP_SERVERS_US, NTP_SERVERS_EU, NTP_SERVERS_CN}) {
        for (size_t i = 0; i < NTP_SERVER_COUNT; ++i) {
            EXPECT_FALSE(std::string(servers[i]).empty());
            EXPECT_STRNE(servers[i], servers[(i + 1) % NTP_SERVER_COUNT]);
        }
    }
    EXPECT_STREQ(NTP_SERVERS_CN[0], "ntp.aliyun.com");
    EXPECT_STREQ(NTP_SERVERS_CN[1], "ntp.tencent.com");
    EXPECT_STREQ(NTP_SERVERS_CN[2], "time.cloudflare.com") << "the only one of them with IPv6";
}
