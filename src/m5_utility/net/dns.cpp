/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
/*!
  @file dns.cpp
  @brief Network connection helpers for examples: the DNS servers of lwIP
*/
#include "net_internal.hpp"

#if M5UTILITY_NET_HAS_WIFI || M5UTILITY_NET_HAS_ETHERNET
#include <lwip/dns.h>
#endif

namespace m5 {
namespace utility {
namespace net {
namespace detail {

bool has_dns()
{
#if M5UTILITY_NET_HAS_WIFI || M5UTILITY_NET_HAS_ETHERNET
    for (uint8_t i = 0; i < DNS_MAX_SERVERS; ++i) {
        const ip_addr_t* server = dns_getserver(i);
        if (server && !ip_addr_isany(server)) {
            return true;
        }
    }
#endif
    return false;
}

}  // namespace detail
}  // namespace net
}  // namespace utility
}  // namespace m5
