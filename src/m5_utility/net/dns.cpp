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

#include <cstring>

#if M5UTILITY_NET_HAS_WIFI || M5UTILITY_NET_HAS_ETHERNET || M5UTILITY_NET_HAS_NTP
#include <atomic>

#include <lwip/tcpip.h>
#endif
#if M5UTILITY_NET_HAS_WIFI || M5UTILITY_NET_HAS_ETHERNET
#include <esp_netif_net_stack.h>
#include <lwip/dhcp6.h>
#include <lwip/dns.h>
#include <lwip/nd6.h>
#endif

namespace {

using m5::utility::net::Family;
using m5::utility::net::detail::dns_server_t;

constexpr size_t SERVERS_MAX{8};  // More than lwIP can have

bool is_same(const dns_server_t& a, const dns_server_t& b)
{
    return a.family == b.family && a.zone == b.zone && std::memcmp(a.words, b.words, sizeof(a.words)) == 0;
}

bool contains(const dns_server_t* servers, const size_t count, const dns_server_t& server)
{
    for (size_t i = 0; i < count; ++i) {
        if (is_same(servers[i], server)) {
            return true;
        }
    }
    return false;
}

#if M5UTILITY_NET_HAS_WIFI || M5UTILITY_NET_HAS_ETHERNET || M5UTILITY_NET_HAS_NTP
struct call_t {
    void (*const function)(void*);
    void* const arg;
    std::atomic<bool> done;
};

void run_call(void* arg)
{
    auto& call = *static_cast<call_t*>(arg);
    call.function(call.arg);
    call.done = true;  // The call is gone after this
}
#endif

}  // namespace

namespace m5 {
namespace utility {
namespace net {
/// @cond
namespace detail {

bool arrange_dns(dns_server_t* table, const size_t count, const dns_server_t* learned, const size_t learned_count,
                 const bool prefer_ipv6)
{
    if (count == 0 || count > SERVERS_MAX || learned_count == 0) {
        return false;
    }
    dns_server_t ipv6[SERVERS_MAX]{};
    size_t ipv6_count{};
    for (size_t i = 0; i < count; ++i) {
        if (table[i].family == Family::IPv4 && !contains(learned, learned_count, table[i])) {
            return false;
        }
        // The same server can be there twice, when it has been written over an arranged table
        if (table[i].family == Family::IPv6 && !contains(ipv6, ipv6_count, table[i])) {
            ipv6[ipv6_count++] = table[i];
        }
    }
    if (ipv6_count == 0) {
        return false;
    }

    const dns_server_t* const first  = prefer_ipv6 ? ipv6 : learned;
    const dns_server_t* const second = prefer_ipv6 ? learned : ipv6;
    const size_t first_count         = prefer_ipv6 ? ipv6_count : learned_count;
    const size_t second_count        = prefer_ipv6 ? learned_count : ipv6_count;
    const size_t first_max           = count > 1 ? count - 1 : count;  // The last place is for the others

    dns_server_t arranged[SERVERS_MAX]{};
    size_t used{};
    for (size_t i = 0; i < first_count && used < first_max; ++i) {
        arranged[used++] = first[i];
    }
    for (size_t i = 0; i < second_count && used < count; ++i) {
        arranged[used++] = second[i];
    }
    bool changed{};
    for (size_t i = 0; i < count; ++i) {
        changed  = changed || !is_same(table[i], arranged[i]);
        table[i] = arranged[i];
    }
    return changed;
}

#if M5UTILITY_NET_HAS_WIFI || M5UTILITY_NET_HAS_ETHERNET || M5UTILITY_NET_HAS_NTP
bool run_in_tcpip(void (*function)(void*), void* arg)
{
    call_t call{function, arg, {false}};
    if (tcpip_callback(run_call, &call) != ERR_OK) {
        M5_LIB_LOGE("tcpip_callback failed");
        return false;
    }
    while (!call.done) {
        m5::utility::delay(1);
    }
    return true;
}
#endif

}  // namespace detail
/// @endcond
}  // namespace net
}  // namespace utility
}  // namespace m5

#if M5UTILITY_NET_HAS_WIFI || M5UTILITY_NET_HAS_ETHERNET
namespace {

using m5::utility::net::detail::run_in_tcpip;

// In the task of lwIP, which writes the table
void read_families(void* arg)
{
    auto* found = static_cast<m5::utility::net::detail::dns_families_t*>(arg);
    for (uint8_t i = 0; i < DNS_MAX_SERVERS; ++i) {
        const ip_addr_t* address = dns_getserver(i);
        if (ip_addr_isany(address)) {
            continue;
        }
        found->any = true;
        if (IP_IS_V6(address)) {
            found->ipv6 = true;
        } else if (i != DNS_FALLBACK_SERVER_INDEX) {
            // DHCP leaves the fallback of the application there, so it says nothing about an address coming
            found->ipv4 = true;
        }
    }
}

#if M5UTILITY_NET_HAS_IPV4 && M5UTILITY_NET_HAS_IPV6

// Used in the task of lwIP only
dns_server_t learned_servers[DNS_MAX_SERVERS]{};
size_t learned_count{};

dns_server_t read_server(const uint8_t index)
{
    dns_server_t server{};
    const ip_addr_t* address = dns_getserver(index);
    if (ip_addr_isany(address)) {
        return server;
    }
    if (IP_IS_V6(address)) {
        server.family = Family::IPv6;
        std::memcpy(server.words, ip_2_ip6(address)->addr, sizeof(server.words));
        server.zone = ip6_addr_zone(ip_2_ip6(address));
    } else {
        server.family   = Family::IPv4;
        server.words[0] = ip_2_ip4(address)->addr;
    }
    return server;
}

void write_server(const uint8_t index, const dns_server_t& server)
{
    ip_addr_t address{};
    if (server.family == Family::IPv6) {
        IP_SET_TYPE_VAL(address, IPADDR_TYPE_V6);
        std::memcpy(ip_2_ip6(&address)->addr, server.words, sizeof(server.words));
        ip6_addr_set_zone(ip_2_ip6(&address), server.zone);
    } else if (server.family == Family::IPv4) {
        IP_SET_TYPE_VAL(address, IPADDR_TYPE_V4);
        ip_2_ip4(&address)->addr = server.words[0];
    }
    dns_setserver(index, server.family == Family::Any ? nullptr : &address);
}

void remember(void*)
{
    dns_server_t found[DNS_MAX_SERVERS]{};
    size_t count{};
    for (uint8_t i = 0; i < DNS_MAX_SERVERS; ++i) {
        const dns_server_t server = read_server(i);
        // The DHCP client leaves the last place to a fallback of the application. Ours can be there, when it has been
        // arranged so
        const bool is_fallback = i + 1 == DNS_MAX_SERVERS && !contains(learned_servers, learned_count, server);
        if (server.family == Family::IPv4 && !is_fallback && !contains(found, count, server)) {
            found[count++] = server;
        }
    }
    if (count > 0) {
        std::memcpy(learned_servers, found, sizeof(found));
        learned_count = count;
    }
}

void arrange(void* arg)
{
    const bool prefer_ipv6 = *static_cast<const bool*>(arg);
    dns_server_t table[DNS_MAX_SERVERS]{};
    for (uint8_t i = 0; i < DNS_MAX_SERVERS; ++i) {
        table[i] = read_server(i);
    }
    if (m5::utility::net::detail::arrange_dns(table, DNS_MAX_SERVERS, learned_servers, learned_count, prefer_ipv6)) {
        for (uint8_t i = 0; i < DNS_MAX_SERVERS; ++i) {
            write_server(i, table[i]);
        }
    }
}

bool is_learned(const uint8_t index)
{
    return contains(learned_servers, learned_count, read_server(index));
}

#endif

#if M5UTILITY_NET_HAS_IPV6

// What came with the connection. The IPv4 ones of the application stay
void forget(void*)
{
    for (uint8_t i = 0; i < DNS_MAX_SERVERS; ++i) {
        const ip_addr_t* address = dns_getserver(i);
        if (ip_addr_isany(address)) {
            continue;
        }
#if M5UTILITY_NET_HAS_IPV4
        if (!IP_IS_V6(address) && !is_learned(i)) {
            continue;
        }
#endif
        dns_setserver(i, nullptr);
    }
#if M5UTILITY_NET_HAS_IPV4
    learned_count = 0;
#endif
}

#if LWIP_IPV6_DHCP6_STATELESS

netif* dhcp6_netif{};  // Used in the task of lwIP only

void start_stateless(void* arg)
{
    auto* netif = static_cast<struct netif*>(arg);
    if (netif && !dhcp6_netif && dhcp6_enable_stateless(netif) == ERR_OK) {
        dhcp6_netif = netif;
        // It starts with the next router advertisement that tells to, but the one with our address has been already.
        // Ask the router for another one
        nd6_restart_netif(netif);
    }
}

void stop_stateless(void*)
{
    if (dhcp6_netif) {
        dhcp6_disable(dhcp6_netif);
        dhcp6_cleanup(dhcp6_netif);
        dhcp6_netif = nullptr;
    }
}

#endif
#endif

}  // namespace
#endif

namespace m5 {
namespace utility {
namespace net {
/// @cond
namespace detail {

dns_families_t find_dns()
{
    dns_families_t found{};
#if M5UTILITY_NET_HAS_WIFI || M5UTILITY_NET_HAS_ETHERNET
    // Before that, the task of lwIP may not run yet
    if (is_stack_initialized()) {
        run_in_tcpip(read_families, &found);
    }
#endif
    return found;
}

void remember_ipv4_dns()
{
#if (M5UTILITY_NET_HAS_WIFI || M5UTILITY_NET_HAS_ETHERNET) && M5UTILITY_NET_HAS_IPV4 && M5UTILITY_NET_HAS_IPV6
    run_in_tcpip(remember, nullptr);
#endif
}

void forget_ipv4_dns()
{
#if (M5UTILITY_NET_HAS_WIFI || M5UTILITY_NET_HAS_ETHERNET) && M5UTILITY_NET_HAS_IPV4 && M5UTILITY_NET_HAS_IPV6
    run_in_tcpip([](void*) { learned_count = 0; }, nullptr);
#endif
}

void keep_dns_order(const bool prefer_ipv6)
{
#if (M5UTILITY_NET_HAS_WIFI || M5UTILITY_NET_HAS_ETHERNET) && M5UTILITY_NET_HAS_IPV4 && M5UTILITY_NET_HAS_IPV6
    bool prefer{prefer_ipv6};
    run_in_tcpip(arrange, &prefer);
#else
    (void)prefer_ipv6;
#endif
}

void forget_dns()
{
#if (M5UTILITY_NET_HAS_WIFI || M5UTILITY_NET_HAS_ETHERNET) && M5UTILITY_NET_HAS_IPV6
    run_in_tcpip(forget, nullptr);
#endif
}

#if M5UTILITY_NET_HAS_WIFI || M5UTILITY_NET_HAS_ETHERNET

void start_dhcp6(esp_netif_t* netif)
{
#if M5UTILITY_NET_HAS_IPV6 && LWIP_IPV6_DHCP6_STATELESS
    run_in_tcpip(start_stateless, esp_netif_get_netif_impl(netif));
#else
    (void)netif;
#endif
}

void stop_dhcp6()
{
#if M5UTILITY_NET_HAS_IPV6 && LWIP_IPV6_DHCP6_STATELESS
    run_in_tcpip(stop_stateless, nullptr);
#endif
}

#endif

}  // namespace detail
/// @endcond
}  // namespace net
}  // namespace utility
}  // namespace m5
