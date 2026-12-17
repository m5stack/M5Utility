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
#include <lwip/sockets.h>
#include <lwip/tcpip.h>
#include <sys/time.h>
#endif

namespace {

// Offsets in the packet (RFC 5905)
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

}  // namespace detail
}  // namespace net
}  // namespace utility
}  // namespace m5

#if M5UTILITY_NET_HAS_NTP
namespace {

using m5::utility::net::wait_callback_t;
using m5::utility::net::detail::build_ntp_request;
using m5::utility::net::detail::NTP_PACKET_SIZE;
using m5::utility::net::detail::parse_ntp_reply;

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

// getaddrinfo() can block for much longer than the timeout, so the DNS client is used directly. Its functions have to
// be called in the task of the TCP/IP stack. A late answer has the number of an older query and is dropped
std::atomic<uint32_t> current_query{0};
std::atomic<uint32_t> resolved_address{0};  // Network byte order

enum class Resolve : uint8_t { Waiting, Done, Failed };
std::atomic<Resolve> resolve_state{Resolve::Waiting};

struct resolve_request_t {
    const char* name{};
    uint32_t query{};
    std::atomic<bool> accepted{false};
};

void finish_resolve(const ip_addr_t* address)
{
    if (address) {
        resolved_address = ip_2_ip4(address)->addr;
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
    auto& request = *static_cast<resolve_request_t*>(arg);
    ip_addr_t address{};
    current_query = request.query;
    resolve_state = Resolve::Waiting;

    const err_t err = dns_gethostbyname_addrtype(request.name, &address, on_resolved,
                                                 reinterpret_cast<void*>(static_cast<uintptr_t>(request.query)),
                                                 LWIP_DNS_ADDRTYPE_IPV4);
    if (err != ERR_INPROGRESS) {
        finish_resolve(err == ERR_OK ? &address : nullptr);
    }
    request.accepted = true;  // The request is gone after this
}

bool resolve(uint32_t& address, const char* name, Wait& wait)
{
    m5::utility::net::detail::keep_dns_order(m5::utility::net::detail::prefers_ipv6());
    resolve_request_t request{};
    request.name  = name;
    request.query = current_query + 1;
    if (tcpip_callback(start_resolve, &request) != ERR_OK) {
        return false;
    }
    while (!request.accepted) {
        m5::utility::delay(1);
    }
    const auto start_at = m5::utility::millis();
    while (resolve_state == Resolve::Waiting && !wait.expired() &&
           !m5::utility::hasElapsed(start_at, RESOLVE_TIMEOUT_MS)) {
        m5::utility::delay(POLL_INTERVAL_MS);
        wait.tick();
    }
    if (resolve_state != Resolve::Done) {
        return false;
    }
    address = resolved_address;
    return true;
}

bool wait_for_reply(int64_t& unix_us, int64_t& received_at, const int sock, const uint64_t cookie,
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
            return false;
        }
        if (ready > 0) {
            received_at   = esp_timer_get_time();
            const int len = recv(sock, packet, sizeof(packet), 0);
            if (len < 0) {
                return false;
            }
            if (parse_ntp_reply(unix_us, packet, len, cookie, static_cast<uint32_t>(received_at - sent_at))) {
                return true;
            }
        }
        wait.tick();
    }
    return false;
}

// unix_us is the time at received_at (esp_timer_get_time())
bool ask(int64_t& unix_us, int64_t& received_at, const uint32_t address, Wait& wait)
{
    const int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) {
        M5_LIB_LOGE("No socket is left");
        return false;
    }
    sockaddr_in to{};
    to.sin_family      = AF_INET;
    to.sin_port        = htons(NTP_PORT);
    to.sin_addr.s_addr = address;

    const uint64_t cookie = (static_cast<uint64_t>(esp_random()) << 32) | esp_random();
    uint8_t packet[NTP_PACKET_SIZE]{};
    build_ntp_request(packet, cookie);

    // Connected, so that only packets of this server come in
    bool result           = connect(sock, reinterpret_cast<const sockaddr*>(&to), sizeof(to)) == 0;
    const int64_t sent_at = esp_timer_get_time();
    result                = result && send(sock, packet, sizeof(packet), 0) == static_cast<int>(sizeof(packet)) &&
             wait_for_reply(unix_us, received_at, sock, cookie, sent_at, wait);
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
    // One server after the other, and again from the first. A request or its reply can get lost, because NTP uses UDP
    while (!wait.expired()) {
        const auto round_at = m5::utility::millis();
        for (size_t i = 0; i < count && !wait.expired(); ++i) {
            if (!servers[i] || !servers[i][0]) {
                continue;
            }
            uint32_t address{};
            int64_t unix_us{}, received_at{};
            if (!resolve(address, servers[i], wait)) {
                M5_LIB_LOGW("Cannot resolve %s", servers[i]);
            } else if (!ask(unix_us, received_at, address, wait)) {
                M5_LIB_LOGW("No valid reply of %s", servers[i]);
            } else if (!set_clock(unix_us, received_at)) {
                M5_LIB_LOGW("Cannot set the clock to the time of %s", servers[i]);
            } else {
                return true;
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
