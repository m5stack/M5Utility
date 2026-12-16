/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
/*!
  @file ntp.hpp
  @brief Opt-in NTP time synchronization helper for the examples of M5Unit-*
  @note M5Utility.h does not include this header
*/
#ifndef M5_UTILITY_NET_NTP_HPP
#define M5_UTILITY_NET_NTP_HPP

#include <cstddef>
#include <cstdint>

namespace m5 {
namespace utility {
namespace net {

//! @brief Called about every second while syncTime() waits. elapsed_ms is the time since it started
using wait_callback_t = void (*)(uint32_t elapsed_ms);

/*!
  @brief Set the system clock (time()) from NTP servers, once
  @param servers Server names. They have to stay valid until this returns
  @param count Number of servers. Up to CONFIG_LWIP_SNTP_MAX_SERVERS are used (ESP-IDF default: 1), from the first
  @param timeout_ms How long to wait for a reply
  @param on_wait Called about every second while waiting, e.g. to show the progress. Can be null
  @return True if the clock has been set
  @note Sets UTC, and leaves the time zone alone. For localtime(), set it in the application:
  @code
  setenv("TZ", "JST-9", 1);
  tzset();
  @endcode
 */
bool syncTime(const char* const* servers, const size_t count, const uint32_t timeout_ms = 10000,
              wait_callback_t on_wait = nullptr);

}  // namespace net
}  // namespace utility
}  // namespace m5
#endif
