/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
/*!
  @file address.cpp
  @brief Network connection helpers for examples: IPv4 and IPv6 addresses, and which of them to use
*/
#include "net_internal.hpp"

#include <cstdio>
#include <cstring>

namespace {

constexpr size_t GROUPS{8};  // An IPv6 address has 8 groups of 16 bits

// The longest run of zeros, the first one if there are several. A single zero is not a run (RFC 5952)
void find_zeros(size_t& first, size_t& count, const uint16_t (&groups)[GROUPS])
{
    first = GROUPS;
    count = 1;
    for (size_t i = 0; i < GROUPS; ++i) {
        size_t length{};
        while (i + length < GROUPS && groups[i + length] == 0) {
            ++length;
        }
        if (length > count) {
            first = i;
            count = length;
        }
        i += length;
    }
}

}  // namespace

namespace m5 {
namespace utility {
namespace net {
namespace detail {

bool format_ip(char* buf, const size_t len, const uint32_t addr)
{
    if (!buf || len == 0) {
        return false;
    }
    uint8_t b[4]{};
    std::memcpy(b, &addr, sizeof(b));
    const int written = std::snprintf(buf, len, "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
    if (written < 0 || static_cast<size_t>(written) >= len) {
        buf[0] = '\0';
        return false;
    }
    return true;
}

bool format_ipv6(char* buf, const size_t len, const ipv6_t& address)
{
    if (!buf || len == 0) {
        return false;
    }
    uint16_t groups[GROUPS]{};
    for (size_t i = 0; i < GROUPS; ++i) {
        groups[i] = static_cast<uint16_t>((address.bytes[i * 2] << 8) | address.bytes[i * 2 + 1]);
    }
    size_t zeros{}, zeros_count{};
    find_zeros(zeros, zeros_count, groups);

    char text[IP_LENGTH]{};
    size_t used{};
    for (size_t i = 0; i < GROUPS; ++i) {
        if (i == zeros) {
            text[used++] = ':';
            text[used++] = ':';
            i += zeros_count - 1;
            continue;
        }
        const bool separator = i > 0 && text[used - 1] != ':';
        used += static_cast<size_t>(std::snprintf(text + used, sizeof(text) - used, separator ? ":%x" : "%x",
                                                  static_cast<unsigned>(groups[i])));
    }
    if (used >= len) {
        buf[0] = '\0';
        return false;
    }
    std::memcpy(buf, text, used + 1);
    return true;
}

Ipv6Kind ipv6_kind(const ipv6_t& address)
{
    if ((address.bytes[0] & 0xE0) == 0x20) {  // 2000::/3
        return Ipv6Kind::Global;
    }
    if ((address.bytes[0] & 0xFE) == 0xFC) {  // fc00::/7
        return Ipv6Kind::UniqueLocal;
    }
    return Ipv6Kind::None;
}

bool is_complete(const progress_t& p, const bool prefer_ipv6, const bool can_ipv4, const bool can_ipv6)
{
    const bool has_ipv6 = p.ipv6 != Ipv6Kind::None;
    if (prefer_ipv6 || !can_ipv4) {
        if (p.ipv4) {
            return has_ipv6 || !can_ipv6 || p.since_ipv4_ms >= FAMILY_WAIT_MS;
        }
        // Without IPv4 and without a DNS server, names cannot be resolved. One of them may be on its way
        return has_ipv6 && (p.dns || p.since_ipv6_ms >= FAMILY_WAIT_MS);
    }
    // A router that leads nowhere can give unique local addresses, so they do not end the wait for IPv4
    return p.ipv4 || (p.ipv6 == Ipv6Kind::Global && p.since_ipv6_ms >= FAMILY_WAIT_MS);
}

size_t family_order(Family (&families)[2], const bool prefer_ipv6, const bool has_ipv4, const bool has_ipv6)
{
    size_t count{};
    if (has_ipv6 && prefer_ipv6) {
        families[count++] = Family::IPv6;
    }
    if (has_ipv4) {
        families[count++] = Family::IPv4;
    }
    if (has_ipv6 && !prefer_ipv6) {
        families[count++] = Family::IPv6;
    }
    return count;
}

}  // namespace detail
}  // namespace net
}  // namespace utility
}  // namespace m5
