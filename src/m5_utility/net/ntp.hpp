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

//! @brief Number of servers in each of the lists below
constexpr size_t NTP_SERVER_COUNT{3};
/*!
  @name NTP servers by region
  For syncTime(). For another region, or a server of your own, give your own list
  @note These are public services. Synchronize only now and then (NICT: 20 times an hour at most, on average)
 */
///@{
constexpr const char* NTP_SERVERS_JP[NTP_SERVER_COUNT]{"ntp.nict.jp", "ntp.jst.mfeed.ad.jp", "time.cloudflare.com"};
constexpr const char* NTP_SERVERS_US[NTP_SERVER_COUNT]{"time.cloudflare.com", "time.nist.gov", "time-a-g.nist.gov"};
constexpr const char* NTP_SERVERS_EU[NTP_SERVER_COUNT]{"time.cloudflare.com", "ptbtime1.ptb.de", "ptbtime4.ptb.de"};
constexpr const char* NTP_SERVERS_CN[NTP_SERVER_COUNT]{"ntp.aliyun.com", "ntp.tencent.com", "time.cloudflare.com"};
///@}

//! @brief Called about every second while syncTime() waits. elapsed_ms is the time since it started
using wait_callback_t = void (*)(uint32_t elapsed_ms);

/*!
  @brief Set the system clock (time()) from NTP servers, once
  @param servers Server names or IPv4 addresses. They have to stay valid until this returns
  @param count Number of servers. They are asked one after the other, until one replies. Give more than one, because a
  server can be down, and the same server is asked again only after 4.5 seconds
  @param timeout_ms How long to try. One server takes up to 4 seconds: 2.5 for its address and 1.5 for its reply
  @param on_wait Called about every second while waiting, e.g. to show the progress. Can be null. Keep it short: a reply
  that arrives meanwhile is seen late, which makes the time wrong by up to half of that
  @return True if the clock has been set
  @note Connect to a network first, with net::begin() or in any other way. Returns false at once in the access point
  mode of net::begin()
  @note Only IPv4 so far
  @note Does not use SNTP of ESP-IDF (esp_sntp, configTime()). If that runs too, both set the clock
  @note Not for calls from several tasks at the same time
  @note Sets UTC, and leaves the time zone alone. For localtime(), set it in the application:
  @code
  setenv("TZ", "JST-9", 1);
  tzset();
  @endcode
  @code
  net::syncTime(net::NTP_SERVERS_JP, net::NTP_SERVER_COUNT);

  const char* const servers[] = {"ntp.example.org", "192.168.1.10"};
  net::syncTime(servers, 2);
  @endcode
 */
bool syncTime(const char* const* servers, const size_t count, const uint32_t timeout_ms = 15000,
              const wait_callback_t on_wait = nullptr);

}  // namespace net
}  // namespace utility
}  // namespace m5
#endif
