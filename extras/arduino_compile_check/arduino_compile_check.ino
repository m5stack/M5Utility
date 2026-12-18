/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
/*
  Minimal sketch for the Arduino CI compile check (CI only)
*/
#include <M5Utility.h>
#if defined(ARDUINO_ARCH_ESP32)
#include <m5_utility/net/net.hpp>
#include <m5_utility/net/ntp.hpp>
#endif

void setup()
{
    m5::utility::delay(1);

#if defined(ARDUINO_ARCH_ESP32)
    // The opt-in network helpers: only to link them
    namespace net = m5::utility::net;
    net::config_t cfg{};
    cfg.useStation("M5Utility", "");
    cfg.useAccessPoint("M5Utility", "");
#if defined(CONFIG_IDF_TARGET_ESP32P4)
    // Wired Ethernet and the Wi-Fi of the companion chip (CoreP4X with the add-on board)
    auto board     = net::boardConfigCoreP4X();
    board.has_wifi = true;
#else
    const net::board_config_t board{};
#endif
    const char* const servers[] = {"pool.ntp.org"};
    if (net::begin(cfg, board)) {
        net::syncTime(servers, 1);
        net::end();
    }
#endif
}

void loop()
{
    M5_LIB_LOGI("t=%lu", m5::utility::millis());
    m5::utility::delay(1000);
}
