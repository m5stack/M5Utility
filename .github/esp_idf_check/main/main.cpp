/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
/*!
  @file main.cpp
  @brief Minimal app for the ESP-IDF native compile check (CI only)
*/
#include <M5Utility.h>
#include <m5_utility/net/net.hpp>
#include <m5_utility/net/ntp.hpp>

extern "C" void app_main(void)
{
    M5_LIB_LOGI("t=%ld", static_cast<long>(m5::utility::millis()));
    m5::utility::delay(10);

    // The opt-in network helpers: only to link them
    m5::utility::net::config_t cfg{};
    cfg.useAccessPoint("M5Utility", "");
    const char* const servers[] = {"pool.ntp.org"};
    if (m5::utility::net::begin(cfg, m5::utility::net::board_config_t{})) {
        m5::utility::net::syncTime(servers, 1);
        m5::utility::net::end();
    }
}
