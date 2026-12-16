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

#include <cstring>
#include <string>

using m5::utility::net::board_config_t;
using m5::utility::net::config_t;
using m5::utility::net::Mode;
using m5::utility::net::detail::driver_t;
using m5::utility::net::detail::format_ip;
using m5::utility::net::detail::is_valid_config;
using m5::utility::net::detail::try_in_order;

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

TEST(NetIp, Format)
{
    auto address = [](const uint8_t a, const uint8_t b, const uint8_t c, const uint8_t d) {
        const uint8_t bytes[4]{a, b, c, d};
        uint32_t addr{};
        std::memcpy(&addr, bytes, sizeof(addr));
        return addr;
    };
    char buf[16]{};
    EXPECT_TRUE(format_ip(buf, sizeof(buf), address(192, 168, 4, 1)));
    EXPECT_STREQ(buf, "192.168.4.1");
    EXPECT_TRUE(format_ip(buf, 16, address(255, 255, 255, 255)));
    EXPECT_STREQ(buf, "255.255.255.255");
    EXPECT_FALSE(format_ip(buf, 15, address(255, 255, 255, 255)));
    EXPECT_STREQ(buf, "");
    EXPECT_FALSE(format_ip(nullptr, 16, address(192, 168, 4, 1)));
    EXPECT_FALSE(format_ip(buf, 0, address(192, 168, 4, 1)));
}
