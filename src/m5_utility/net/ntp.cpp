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
#include "../compatibility_feature.hpp"
#include "../log/library_log.hpp"

#include <cstring>

#if M5UTILITY_NET_HAS_NTP
#include <atomic>

#include <esp_netif.h>
#include <esp_system.h>
#include <esp_timer.h>
#if __has_include(<esp_random.h>)
#include <esp_random.h>
#endif
#include <lwip/dns.h>
#include <lwip/netif.h>
#include <lwip/sockets.h>
#include <sys/time.h>
#endif

namespace {

// Offsets in the packet (RFC 5905)
constexpr size_t REFERENCE_ID{12};
constexpr size_t RECEIVE_TIMESTAMP{32};
constexpr size_t ORIGINATE_TIMESTAMP{24};
constexpr size_t TRANSMIT_TIMESTAMP{40};

constexpr uint8_t CLIENT_VERSION_4{0x23};
constexpr uint8_t MODE_SERVER{4};
constexpr uint8_t LEAP_NOT_SYNCHRONIZED{3};
constexpr uint8_t MAX_STRATUM{15};

constexpr uint64_t SECONDS_1900_TO_1970{2208988800ULL};
constexpr int64_t EARLIEST_US{1577836800LL * 1000000};  // 2020-01-01. A server that says less has a wrong clock

uint64_t read_be64(const uint8_t* p)
{
    uint64_t v{};
    for (size_t i = 0; i < 8; ++i) {
        v = (v << 8) | p[i];
    }
    return v;
}

// The seconds of NTP have 32 bits and start again from 0 in 2036. Small ones are taken as 2036 and later
int64_t ntp_to_unix_us(const uint64_t timestamp)
{
    const uint64_t seconds  = timestamp >> 32;
    const uint64_t fraction = timestamp & 0xFFFFFFFFULL;
    const uint64_t era      = (seconds & 0x80000000ULL) ? 0 : (1ULL << 32);
    return static_cast<int64_t>((era + seconds - SECONDS_1900_TO_1970) * 1000000 + ((fraction * 1000000) >> 32));
}

}  // namespace

namespace m5 {
namespace utility {
namespace net {
/// @cond
namespace detail {

void build_ntp_request(uint8_t (&packet)[NTP_PACKET_SIZE], const uint64_t cookie)
{
    std::memset(packet, 0, sizeof(packet));
    packet[0] = CLIENT_VERSION_4;
    for (size_t i = 0; i < 8; ++i) {
        packet[TRANSMIT_TIMESTAMP + i] = static_cast<uint8_t>(cookie >> (56 - 8 * i));
    }
}

bool parse_ntp_reply(int64_t& unix_us, const uint8_t* packet, const size_t len, const uint64_t cookie,
                     const uint32_t round_trip_us)
{
    if (!packet || len < NTP_PACKET_SIZE) {
        return false;
    }
    const uint8_t leap    = packet[0] >> 6;
    const uint8_t mode    = packet[0] & 0x07;
    const uint8_t stratum = packet[1];
    // Stratum 0 is a refusal (kiss-o'-death)
    if (mode != MODE_SERVER || leap == LEAP_NOT_SYNCHRONIZED || stratum == 0 || stratum > MAX_STRATUM) {
        return false;
    }
    const uint64_t transmitted = read_be64(packet + TRANSMIT_TIMESTAMP);
    if (read_be64(packet + ORIGINATE_TIMESTAMP) != cookie || transmitted == 0) {
        return false;
    }
    // The time that the server held the request is not a part of the way
    const int64_t sent = ntp_to_unix_us(transmitted);
    if (sent < EARLIEST_US) {
        return false;
    }
    const int64_t held = sent - ntp_to_unix_us(read_be64(packet + RECEIVE_TIMESTAMP));
    const int64_t way  = static_cast<int64_t>(round_trip_us) - (held > 0 ? held : 0);
    unix_us            = sent + (way > 0 ? way / 2 : 0);
    return true;
}

bool is_kiss_of_death(char (&code)[5], const uint8_t* packet, const size_t len, const uint64_t cookie)
{
    if (!packet || len < NTP_PACKET_SIZE || (packet[0] & 0x07) != MODE_SERVER || packet[1] != 0 ||
        read_be64(packet + ORIGINATE_TIMESTAMP) != cookie) {
        return false;
    }
    // Only these say not to ask again. The other codes (INIT, STEP, X...) do not (RFC 5905 7.4)
    static const char* const refusals[]{"DENY", "RSTR", "RATE"};
    for (const char* refusal : refusals) {
        if (std::memcmp(packet + REFERENCE_ID, refusal, 4) == 0) {
            std::memcpy(code, refusal, 5);
            return true;
        }
    }
    return false;
}

}  // namespace detail
/// @endcond
}  // namespace net
}  // namespace utility
}  // namespace m5

#if M5UTILITY_NET_HAS_NTP
namespace {

using m5::utility::net::Family;
using m5::utility::net::wait_callback_t;
using m5::utility::net::detail::build_ntp_request;
using m5::utility::net::detail::NTP_PACKET_SIZE;
using m5::utility::net::detail::parse_ntp_reply;
using m5::utility::net::detail::run_in_tcpip;

constexpr uint16_t NTP_PORT{123};
constexpr uint32_t POLL_INTERVAL_MS{20};
constexpr uint32_t CALLBACK_INTERVAL_MS{1000};
constexpr uint32_t RESOLVE_TIMEOUT_MS{2500};  // Enough for the DNS client to ask a second time
constexpr uint32_t REPLY_TIMEOUT_MS{1500};
constexpr uint32_t ROUND_INTERVAL_MS{4500};  // Do not ask the same server more often than this

// How long syncTime() has been running, and the calls of on_wait
class Wait {
public:
    Wait(const uint32_t timeout_ms, const wait_callback_t on_wait) : _timeout_ms{timeout_ms}, _on_wait{on_wait}
    {
    }
    bool expired() const
    {
        return m5::utility::hasElapsed(_start_at, _timeout_ms);
    }
    // To be called at short intervals
    void tick()
    {
        if (_on_wait && m5::utility::hasElapsed(_called_at, CALLBACK_INTERVAL_MS)) {
            _on_wait(static_cast<uint32_t>(m5::utility::elapsedSince(_start_at)));
            _called_at = m5::utility::millis();  // The calls do not pile up when one takes long
        }
    }

private:
    const m5::utility::elapsed_time_t _start_at{m5::utility::millis()};
    m5::utility::elapsed_time_t _called_at{_start_at};
    const uint32_t _timeout_ms{};
    const wait_callback_t _on_wait{};
};

// getaddrinfo() can block for much longer than the timeout, so the DNS client is used directly. A late answer has the
// number of an older query and is dropped
enum class Resolve : uint8_t { Waiting, Done, Failed };
std::atomic<Resolve> resolve_state{Resolve::Waiting};
ip_addr_t resolved_address{};  // Valid with Resolve::Done
uint32_t current_query{};      // Used in the task of lwIP only

struct resolve_request_t {
    const char* name;
    Family family;
};

void finish_resolve(const ip_addr_t* address)
{
    if (address) {
        resolved_address = *address;
    }
    resolve_state = address ? Resolve::Done : Resolve::Failed;
}

void on_resolved(const char*, const ip_addr_t* address, void* arg)
{
    if (static_cast<uint32_t>(reinterpret_cast<uintptr_t>(arg)) == current_query) {
        finish_resolve(address);
    }
}

void start_resolve(void* arg)
{
    const auto& request = *static_cast<const resolve_request_t*>(arg);
    const bool ipv6     = request.family == Family::IPv6;
    ip_addr_t address{};
    ++current_query;
    resolve_state = Resolve::Waiting;

    // An address of the other family would be looked up as if it were a name
    if (ipaddr_aton(request.name, &address)) {
        finish_resolve((IP_IS_V6_VAL(address) != 0) == ipv6 ? &address : nullptr);
        return;
    }
    const err_t err = dns_gethostbyname_addrtype(request.name, &address, on_resolved,
                                                 reinterpret_cast<void*>(static_cast<uintptr_t>(current_query)),
                                                 ipv6 ? LWIP_DNS_ADDRTYPE_IPV6 : LWIP_DNS_ADDRTYPE_IPV4);
    if (err != ERR_INPROGRESS) {
        finish_resolve(err == ERR_OK ? &address : nullptr);
    }
}

// Waiting: no answer in time
Resolve resolve(ip_addr_t& address, const char* name, const Family family, Wait& wait)
{
    m5::utility::net::detail::keep_dns_order(m5::utility::net::detail::prefers_ipv6());
    resolve_request_t request{name, family};
    if (!run_in_tcpip(start_resolve, &request)) {
        return Resolve::Failed;
    }
    const auto start_at = m5::utility::millis();
    while (resolve_state == Resolve::Waiting && !wait.expired() &&
           !m5::utility::hasElapsed(start_at, RESOLVE_TIMEOUT_MS)) {
        m5::utility::delay(POLL_INTERVAL_MS);
        wait.tick();
    }
    const Resolve result = resolve_state;
    if (result == Resolve::Done) {
        address = resolved_address;
    }
    return result;
}

struct families_t {
    bool ipv4;
    bool ipv6;
};

// Of all interfaces, because the application can have connected without net::begin()
void find_families(void* arg)
{
    auto& found = *static_cast<families_t*>(arg);
    struct netif* netif{};
    NETIF_FOREACH(netif)
    {
        if (!netif_is_up(netif) || !netif_is_link_up(netif)) {
            continue;
        }
#if LWIP_IPV4
        const ip4_addr_t* ipv4 = netif_ip4_addr(netif);
        found.ipv4             = found.ipv4 || (!ip4_addr_isany(ipv4) && !ip4_addr_isloopback(ipv4));
#endif
#if LWIP_IPV6
        for (int i = 0; i < LWIP_IPV6_NUM_ADDRESSES; ++i) {
            m5::utility::net::detail::ipv6_t ipv6{};
            std::memcpy(ipv6.bytes, netif_ip6_addr(netif, i)->addr, sizeof(ipv6.bytes));
            found.ipv6 = found.ipv6 || (ip6_addr_isvalid(netif_ip6_addr_state(netif, i)) &&
                                        ipv6_kind(ipv6) != m5::utility::net::detail::Ipv6Kind::None);
        }
#endif
    }
}

enum class Reply : uint8_t { None, Valid, Refused };

// on_wait is not called here: a reply that arrives meanwhile would be seen late, and the time would be wrong
Reply wait_for_reply(int64_t& unix_us, int64_t& received_at, const int sock, const uint64_t cookie,
                     const int64_t sent_at, Wait& wait)
{
    uint8_t packet[NTP_PACKET_SIZE]{};
    const auto start_at = m5::utility::millis();
    while (!wait.expired() && !m5::utility::hasElapsed(start_at, REPLY_TIMEOUT_MS)) {
        fd_set readable;
        FD_ZERO(&readable);
        FD_SET(sock, &readable);
        timeval slice{};
        slice.tv_usec   = POLL_INTERVAL_MS * 1000;
        const int ready = select(sock + 1, &readable, nullptr, nullptr, &slice);
        if (ready < 0) {
            return Reply::None;
        }
        if (ready > 0) {
            received_at   = esp_timer_get_time();
            const int len = recv(sock, packet, sizeof(packet), 0);
            if (len < 0) {
                return Reply::None;
            }
            if (parse_ntp_reply(unix_us, packet, len, cookie, static_cast<uint32_t>(received_at - sent_at))) {
                return Reply::Valid;
            }
            char code[5]{};
            if (m5::utility::net::detail::is_kiss_of_death(code, packet, len, cookie)) {
                M5_LIB_LOGW("The server refuses with %s", code);
                return Reply::Refused;
            }
        }
    }
    return Reply::None;
}

// Returns the size, or 0 if this build does not have the family
socklen_t to_sockaddr(sockaddr_storage& to, const ip_addr_t& address)
{
#if LWIP_IPV6
    if (IP_IS_V6_VAL(address)) {
        auto& in6       = reinterpret_cast<sockaddr_in6&>(to);
        in6.sin6_family = AF_INET6;
        in6.sin6_port   = htons(NTP_PORT);
        std::memcpy(&in6.sin6_addr, ip_2_ip6(&address)->addr, sizeof(in6.sin6_addr));
        in6.sin6_scope_id = ip6_addr_zone(ip_2_ip6(&address));
        return sizeof(in6);
    }
#endif
#if LWIP_IPV4
    if (IP_IS_V4_VAL(address)) {
        auto& in           = reinterpret_cast<sockaddr_in&>(to);
        in.sin_family      = AF_INET;
        in.sin_port        = htons(NTP_PORT);
        in.sin_addr.s_addr = ip_2_ip4(&address)->addr;
        return sizeof(in);
    }
#endif
    return 0;
}

// unix_us is the time at received_at (esp_timer_get_time())
Reply ask(int64_t& unix_us, int64_t& received_at, const ip_addr_t& address, Wait& wait)
{
    sockaddr_storage to{};
    const socklen_t to_size = to_sockaddr(to, address);
    const int sock          = to_size ? socket(to.ss_family, SOCK_DGRAM, IPPROTO_UDP) : -1;
    if (sock < 0) {
        M5_LIB_LOGE("No socket is left");
        return Reply::None;
    }

    const uint64_t cookie = (static_cast<uint64_t>(esp_random()) << 32) | esp_random();
    uint8_t packet[NTP_PACKET_SIZE]{};
    build_ntp_request(packet, cookie);

    // Connected, so that only packets of this server come in
    Reply result{Reply::None};
    if (connect(sock, reinterpret_cast<const sockaddr*>(&to), to_size) == 0) {
        const int64_t sent_at = esp_timer_get_time();
        if (send(sock, packet, sizeof(packet), 0) == static_cast<int>(sizeof(packet))) {
            result = wait_for_reply(unix_us, received_at, sock, cookie, sent_at, wait);
        }
    }
    close(sock);
    return result;
}

bool set_clock(const int64_t unix_us, const int64_t received_at)
{
    const int64_t now = unix_us + (esp_timer_get_time() - received_at);
    timeval tv{};
    tv.tv_sec  = static_cast<time_t>(now / 1000000);
    tv.tv_usec = static_cast<suseconds_t>(now % 1000000);
    // time_t has 32 bits in Arduino-ESP32 2.x, which ends in 2038
    return static_cast<int64_t>(tv.tv_sec) == now / 1000000 && settimeofday(&tv, nullptr) == 0;
}

// The preferred family first, then the other one. Refused: do not ask this server again
Reply sync_with(const char* server, Wait& wait)
{
    families_t found{};
    Family families[2]{};
    if (!run_in_tcpip(find_families, &found)) {
        return Reply::None;
    }
    const size_t count = m5::utility::net::detail::family_order(families, m5::utility::net::detail::prefers_ipv6(),
                                                                found.ipv4, found.ipv6);
    if (count == 0) {
        M5_LIB_LOGW("Not connected");
    }
    for (size_t i = 0; i < count && !wait.expired(); ++i) {
        const char* const family = families[i] == Family::IPv6 ? "IPv6" : "IPv4";
        ip_addr_t address{};
        int64_t unix_us{}, received_at{};
        const Resolve resolved = resolve(address, server, families[i], wait);
        if (resolved == Resolve::Waiting && families[i] == Family::IPv4) {
            // The DNS server does not answer. Asking it for IPv6 as well would only use up the time of the next
            // servers. A router can drop questions for IPv6 only, so that it is the other way round
            M5_LIB_LOGW("No answer of the DNS server for %s", server);
            break;
        }
        if (resolved != Resolve::Done) {
            M5_LIB_LOGW("No %s address of %s", family, server);
            continue;
        }
        const Reply reply = ask(unix_us, received_at, address, wait);
        if (reply == Reply::Refused) {
            return reply;  // Over the other family it is the same server
        }
        if (reply == Reply::None) {
            M5_LIB_LOGW("No valid reply of %s over %s", server, family);
        } else if (!set_clock(unix_us, received_at)) {
            M5_LIB_LOGW("Cannot set the clock to the time of %s", server);
        } else {
            return reply;
        }
    }
    return Reply::None;
}

}  // namespace
#endif

namespace m5 {
namespace utility {
namespace net {

#if M5UTILITY_NET_HAS_NTP

bool syncTime(const char* const* servers, const size_t count, const uint32_t timeout_ms, const wait_callback_t on_wait)
{
    size_t usable{};
    for (size_t i = 0; servers && i < count; ++i) {
        usable += (servers[i] && servers[i][0]) ? 1 : 0;
    }
    if (usable == 0) {
        M5_LIB_LOGE("No NTP server is given");
        return false;
    }
    if (mode() == Mode::AccessPoint) {
        M5_LIB_LOGE("An access point has no way to the NTP servers");
        return false;
    }
    // The TCP/IP stack has to be there, or the calls below abort. Does nothing if it is
    const esp_err_t err = esp_netif_init();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        M5_LIB_LOGE("esp_netif_init: %s", esp_err_to_name(err));
        return false;
    }

    Wait wait{timeout_ms, on_wait};
    // Not always the same one first: a sketch that restarts over and over would ask that one again and again
    const size_t first = esp_random() % count;
    uint32_t refused{};  // A bit for each server that has sent a Kiss-o'-Death
    constexpr size_t REFUSED_MAX{32};
    // One server after the other, and again from the first. A request or its reply can get lost, because NTP uses UDP
    while (!wait.expired()) {
        const auto round_at = m5::utility::millis();
        for (size_t i = 0; i < count && !wait.expired(); ++i) {
            const size_t index       = (first + i) % count;
            const char* const server = servers[index];
            const bool is_refused    = index < REFUSED_MAX && (refused & (1UL << index));
            if (!server || !server[0] || is_refused) {
                continue;
            }
            const Reply reply = sync_with(server, wait);
            if (reply == Reply::Valid) {
                return true;
            }
            if (reply == Reply::Refused && index < REFUSED_MAX) {
                refused |= 1UL << index;
                if (--usable == 0) {
                    M5_LIB_LOGE("All the servers refuse");
                    return false;
                }
            }
        }
        while (!wait.expired() && !m5::utility::hasElapsed(round_at, ROUND_INTERVAL_MS)) {
            m5::utility::delay(POLL_INTERVAL_MS);
            wait.tick();
        }
    }
    return false;
}

#else

bool syncTime(const char* const*, const size_t, const uint32_t, const wait_callback_t)
{
    M5_LIB_LOGE("NTP is not supported on this target");
    return false;
}

#endif

}  // namespace net
}  // namespace utility
}  // namespace m5
