/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
/*!
  @file ntp.cpp
  @brief NTP time synchronization helper for examples
*/
#include "ntp.hpp"
#include "net_internal.hpp"
#include "../log/library_log.hpp"

#if M5UTILITY_NET_HAS_SNTP
#if __has_include(<esp_netif_sntp.h>)
#include <esp_netif_sntp.h>
#endif
#include <esp_sntp.h>
#endif

namespace m5 {
namespace utility {
namespace net {

bool syncTime(const char* const*, const size_t, const uint32_t, wait_callback_t)
{
#if M5UTILITY_NET_HAS_SNTP
    sntp_get_sync_status();
#endif
    M5_LIB_LOGE("Not implemented");
    return false;
}

}  // namespace net
}  // namespace utility
}  // namespace m5
