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

#if defined(ESP_PLATFORM)
#include <freertos/FreeRTOS.h>
#endif

namespace {

#if defined(ESP_PLATFORM)
portMUX_TYPE address_mux = portMUX_INITIALIZER_UNLOCKED;
#endif

// An IPv6 address is too long for std::atomic. Nothing but a few copies while it is locked
struct lock_t {
    lock_t()
    {
#if defined(ESP_PLATFORM)
        portENTER_CRITICAL(&address_mux);
#endif
    }
    ~lock_t()
    {
#if defined(ESP_PLATFORM)
        portEXIT_CRITICAL(&address_mux);
#endif
    }
    lock_t(const lock_t&)            = delete;
    lock_t& operator=(const lock_t&) = delete;
};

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
/// @cond
namespace detail {

bool parse_ipv4(const char* text, uint32_t& address)
{
    if (!text) {
        return false;
    }
    uint8_t b[4]{};
    const char* p = text;
    for (int i = 0; i < 4; ++i) {
        if (i > 0 && *p++ != '.') {
            return false;
        }
        if (*p < '0' || *p > '9' || (p[0] == '0' && p[1] >= '0' && p[1] <= '9')) {
            return false;  // A leading zero means octal to inet_aton()
        }
        unsigned value{};
        for (int digits = 0; *p >= '0' && *p <= '9'; ++p) {
            if (++digits > 3) {
                return false;
            }
            value = value * 10 + static_cast<unsigned>(*p - '0');
        }
        if (value > 255) {
            return false;
        }
        b[i] = static_cast<uint8_t>(value);
    }
    if (*p) {
        return false;
    }
    std::memcpy(&address, b, sizeof(address));
    return true;
}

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

void AddressState::clear()
{
    const decltype(_data) none{};
    const lock_t lock{};
    _data = none;
}

void AddressState::setIpv4(const uint32_t address)
{
    const auto now = m5::utility::millis();
    const lock_t lock{};
    if (_data.ipv4 == 0) {
        _data.ipv4_at = now;
    }
    _data.ipv4 = address;
}

void AddressState::addIpv6(const ipv6_t& address)
{
    const Ipv6Kind kind = ipv6_kind(address);
    const auto now      = m5::utility::millis();
    const lock_t lock{};
    if (kind == Ipv6Kind::Global) {
        if (!_data.has_global) {
            _data.global_at = now;
        }
        _data.global     = address;
        _data.has_global = true;
    } else if (kind == Ipv6Kind::UniqueLocal) {
        if (!_data.has_unique_local) {
            _data.unique_local_at = now;
        }
        _data.unique_local     = address;
        _data.has_unique_local = true;
    }
}

bool AddressState::any() const
{
    const lock_t lock{};
    return _data.ipv4 != 0 || _data.has_global || _data.has_unique_local;
}

bool AddressState::get(char* buf, const size_t len, const Family family, const bool prefer_ipv6) const
{
    if (!buf || len == 0) {
        return false;
    }
    buf[0] = '\0';
    uint32_t ipv4{};
    ipv6_t ipv6{};
    bool has_ipv6{};
    {
        const lock_t lock{};
        ipv4     = _data.ipv4;
        ipv6     = _data.has_global ? _data.global : _data.unique_local;
        has_ipv6 = _data.has_global || _data.has_unique_local;
    }
    const bool use_ipv4 = ipv4 != 0 && family != Family::IPv6;
    const bool use_ipv6 = has_ipv6 && family != Family::IPv4;
    if (use_ipv6 && (prefer_ipv6 || !use_ipv4)) {
        return format_ipv6(buf, len, ipv6);
    }
    return use_ipv4 && format_ip(buf, len, ipv4);
}

progress_t AddressState::progress(const bool dns, const bool ipv4_dns) const
{
    progress_t p{};
    p.dns      = dns;
    p.ipv4_dns = ipv4_dns;
    const lock_t lock{};
    const auto now = m5::utility::millis();  // Within the lock: an address must not be newer than this
    if (_data.ipv4 != 0) {
        p.ipv4          = true;
        p.since_ipv4_ms = static_cast<uint32_t>(m5::utility::elapsedSince(_data.ipv4_at, now));
    }
    if (_data.has_global) {
        p.ipv6          = Ipv6Kind::Global;
        p.since_ipv6_ms = static_cast<uint32_t>(m5::utility::elapsedSince(_data.global_at, now));
    } else if (_data.has_unique_local) {
        p.ipv6          = Ipv6Kind::UniqueLocal;
        p.since_ipv6_ms = static_cast<uint32_t>(m5::utility::elapsedSince(_data.unique_local_at, now));
    }
    return p;
}

bool wants_dhcp6(const progress_t& p, const bool prefer_ipv6, const bool can_ipv4)
{
    if (p.ipv4 || p.ipv4_dns || p.dns) {
        return false;
    }
    if (!can_ipv4) {
        return true;  // Early, so that the first router advertisement starts it
    }
    return p.ipv6 != Ipv6Kind::None && (prefer_ipv6 || p.since_ipv6_ms >= DHCP6_DELAY_MS);
}

bool wait_for_address(const AddressState& state, const bool prefer_ipv6, const uint32_t timeout_ms,
                      bool (*request_dns)())
{
    constexpr bool can_ipv4{M5UTILITY_NET_HAS_IPV4 != 0};
    constexpr bool can_ipv6{M5UTILITY_NET_HAS_IPV6 != 0};
    bool requested{}, remembered{};
    return wait_until(
               [&]() {
                   const dns_families_t dns = find_dns();
                   const progress_t p       = state.progress(dns.ipv6, dns.ipv4);
                   if (dns.ipv4 && !remembered) {
                       // A router advertisement can replace it before the address arrives
                       remembered = true;
                       remember_ipv4_dns();
                   }
                   if (request_dns && !requested && wants_dhcp6(p, prefer_ipv6, can_ipv4)) {
                       requested = request_dns();
                   }
                   return is_complete(p, prefer_ipv6, can_ipv4, can_ipv6);
               },
               timeout_ms) ||
           state.any();
}

#if M5UTILITY_NET_HAS_WIFI || M5UTILITY_NET_HAS_ETHERNET

void start_ipv6(esp_netif_t* netif)
{
#if M5UTILITY_NET_HAS_IPV6
    // The link-local address makes lwIP ask the router for the others
    succeeded(esp_netif_create_ip6_linklocal(netif), "esp_netif_create_ip6_linklocal");
#else
    (void)netif;
#endif
}

void receive_ipv4(AddressState& state, const uint32_t address)
{
    // begin() can return as soon as the address is there, so this comes first
    stop_dhcp6();
    remember_ipv4_dns();
    state.setIpv4(address);
}

void lose_ipv4(AddressState& state)
{
    forget_ipv4_dns();
    state.setIpv4(0);
}

void lose_addresses(AddressState& state)
{
    if (state.any()) {
        forget_dns();
    }
    state.clear();
}

void receive_ipv6(AddressState& state, const esp_netif_t* netif, const void* event_data)
{
    const auto* event = static_cast<const ip_event_got_ip6_t*>(event_data);
    if (event && event->esp_netif == netif) {
        ipv6_t address{};
        std::memcpy(address.bytes, event->ip6_info.ip.addr, sizeof(address.bytes));
        state.addIpv6(address);
    }
}

#endif

}  // namespace detail
/// @endcond
}  // namespace net
}  // namespace utility
}  // namespace m5
