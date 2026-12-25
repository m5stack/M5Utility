# Network helpers

[日本語](#ネットワーク補助)

Helpers for connecting to the network and setting the clock, used by the examples of M5Unit-*. You can use them in your
own sketches and applications as well. The code is the same on Arduino and ESP-IDF.

| Header | |
|---|---|
| `m5_utility/net/net.hpp` | Connects with wired Ethernet or Wi-Fi, or opens a Wi-Fi access point |
| `m5_utility/net/ntp.hpp` | Sets the clock from NTP servers |

If you need finer control (power saving, roaming, enterprise authentication etc.), use esp_wifi / esp_eth directly. What
each function does is described in the headers.

## How to use

```cpp
#include <M5Unified.h>
#include <M5Utility.h>
#include <m5_utility/net/net.hpp>
#include <m5_utility/net/ntp.hpp>
namespace net = m5::utility::net;
```

- `M5Utility.h` does not include these headers.
- With M5Unified, include `<M5Unified.h>` **before** `net.hpp` on any board, as above: the same code then builds on
  ESP32-P4 (Tab5, CoreP4X) as well, where `begin(cfg)` looks up the board with it (M5GFX 0.2.28 or later). Without
  M5Unified, pass the settings of the board to `begin()` on ESP32-P4 instead. See [Without M5Unified](#without-m5unified).
- Do not connect with `<WiFi.h>` or `<ETH.h>` as well. Servers and clients on top of the connection (WebServer,
  esp_http_server, sockets etc.) are fine.

### Connect to Wi-Fi

```cpp
net::config_t cfg{};
cfg.useStation("ssid", "password");
if (net::begin(cfg)) {
    char ip[net::IP_LENGTH]{};
    net::ip(ip, sizeof(ip));  // The address given by the network, such as "192.168.1.10" or "2001:db8::1234"
    M5_LOGI("%s", ip);
    net::syncTime(net::NTP_SERVERS_JP, net::NTP_SERVER_COUNT);
}
```

A board with wired Ethernet (CoreP4X) tries that first. There `net::begin(net::config_t{})` is enough to use the cable.

### Open an access point

```cpp
net::config_t cfg{};
cfg.ethernet = false;  // No wired Ethernet (CoreP4X needs this line, the other boards do not)
cfg.useAccessPoint("M5-demo", "12345678");
if (net::begin(cfg)) {
    // Connect a phone to "M5-demo" and open http://192.168.4.1/ (with a web server of your own)
}
```

192.168.4.1 is the default address of the access point in ESP-IDF. For another one, call
`cfg.setAccessPointAddress("10.10.0.1")` before `begin()`. The netmask is 255.255.255.0, and the phones get their
addresses from the same range. `net::ip()` returns the address in use, also if the application has changed it with the
API of ESP-IDF.

CoreP4X tries wired Ethernet first. Without `cfg.ethernet = false` it uses the cable if one is connected, and does not open
the access point. Its Wi-Fi needs an add-on board and one more setting. See [CoreP4X](#corep4x).

### Open an access point if it cannot connect

```cpp
net::config_t cfg{};
cfg.useStation("ssid", "password");
cfg.useAccessPoint("M5-demo", "12345678");
net::begin(cfg);
if (net::mode() == net::Mode::AccessPoint) {
    // Could not connect
}
```

### Keep the network for the next start

`begin()` does not store the SSID and the password. To connect to the same network after a restart, save them in the
storage of the application, and pass them to `useStation()` at startup. NVS keeps them as plain text, unless its
encryption is enabled.

Arduino (`Preferences`):

```cpp
#include <Preferences.h>

// Save, such as after the user has entered them
void save_network(const char* ssid, const char* password)
{
    Preferences pref;
    pref.begin("myapp", false);
    pref.putString("ssid", ssid);
    pref.putString("pass", password);
    pref.end();
}

// Use
Preferences pref;
pref.begin("myapp", true);
const String ssid = pref.getString("ssid", "");
const String pass = pref.getString("pass", "");
pref.end();

net::config_t cfg{};
if (ssid.length()) {
    cfg.useStation(ssid.c_str(), pass.c_str());
}
cfg.useAccessPoint("M5-demo", "12345678");  // Nothing saved yet, or it cannot connect
net::begin(cfg);
```

ESP-IDF:

```cpp
#include <nvs.h>
#include <nvs_flash.h>

// Save
void save_network(const char* ssid, const char* password)
{
    nvs_handle_t h{};
    if (nvs_open("myapp", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_str(h, "ssid", ssid);
        nvs_set_str(h, "pass", password);
        nvs_commit(h);
        nvs_close(h);
    }
}

// Use
nvs_flash_init();  // begin() does it too, but later
char ssid[33]{};
char pass[65]{};
size_t ssid_size{sizeof(ssid)};
size_t pass_size{sizeof(pass)};
net::config_t cfg{};
nvs_handle_t h{};
if (nvs_open("myapp", NVS_READONLY, &h) == ESP_OK) {
    if (nvs_get_str(h, "ssid", ssid, &ssid_size) == ESP_OK && nvs_get_str(h, "pass", pass, &pass_size) == ESP_OK) {
        cfg.useStation(ssid, pass);
    }
    nvs_close(h);
}
cfg.useAccessPoint("M5-demo", "12345678");  // Nothing saved yet, or it cannot connect
net::begin(cfg);
```

### Without M5Unified

The boards other than ESP32-P4 need no change: leave `<M5Unified.h>` out. On ESP32-P4, `begin(cfg)` does not exist then.
Pass the settings of the board:

```cpp
// CoreP4X
net::begin(cfg, net::boardConfigCoreP4X());

// Tab5
net::begin(cfg, net::boardConfigTab5());

// The other boards (CoreS3, NanoC6, ToughC5 etc.): the same as with M5Unified
net::begin(cfg);
```

On CoreP4X the power of the PHY has to be on first. See [CoreP4X](#corep4x).

On Tab5, `boardConfigTab5()` gives the SDIO pins of the ESP32-C6 that does Wi-Fi. On Arduino `M5.begin()` sets them
otherwise: without them Wi-Fi does not start. On ESP-IDF the pins come from sdkconfig instead. See
[ESP32-P4 on ESP-IDF](#esp32-p4-on-esp-idf-tab5-corep4x).

## What `begin()` tries

```
Wired Ethernet ──no link, or no address──> Wi-Fi station ──not connected in time──> Wi-Fi access point ──> false
(boards that have it)                      (useStation())                           (useAccessPoint())
```

The first one that works is used. Set `cfg.ethernet = false` to leave wired Ethernet out. It is `true` by default, but
only CoreP4X, which has wired Ethernet, tries it: the other boards start with Wi-Fi whatever `cfg.ethernet` is. On CoreP4X
without a cable, `begin()` waits for the link for `ethernet_link_timeout_ms` (5 s) before it goes on to Wi-Fi.

| Setting | Default | |
|---|---|---|
| `ethernet` | `true` | Try wired Ethernet (CoreP4X only) |
| `ethernet_link_timeout_ms` | 5 s | Is a cable connected? |
| `ethernet_ip_timeout_ms` | 10 s | For an address after the link is up |
| `station_timeout_ms` | 20 s (ESP32-C5: 40 s) | To connect and get an address |

`begin()` initializes NVS, where the Wi-Fi driver keeps its data. If the NVS partition has no free pages, or holds data of
a newer version of NVS, `begin()` erases the whole partition first, as the Arduino core does at startup: what the
application has stored there is lost. On any other error of NVS, `begin()` leaves it alone and returns false.

`begin()` does not store the network in the Wi-Fi driver, so what another application has saved there (such as with
`WiFi.begin()` of Arduino) stays. See [Keep the network for the next start](#keep-the-network-for-the-next-start).

## Boards

| | Wi-Fi | Wired Ethernet | IPv6 | Needs |
|---|---|---|---|---|
| Boards with Wi-Fi on the chip | Yes (ESP32-C5: 2.4 and 5 GHz) | No | Yes | - |
| Tab5 | Yes | No | Yes | Arduino-ESP32 3.3.1 or later, or esp_wifi_remote and esp_hosted on ESP-IDF |
| CoreP4X | With the add-on board | Yes | Yes | ESP-IDF 5.4 or later (5.5.7 or later, or 6.1, recommended), Arduino-ESP32 3.2 or later |
| Boards with ESP32-H2 | No | No | - | - |
| PC (Windows, macOS, Linux) | No | No | - | It builds, but `begin()` and `syncTime()` always return false |

### ESP32-P4 on ESP-IDF (Tab5, CoreP4X)

Use ESP-IDF 5.5.7 or later, or 6.1, for ESP32-P4. Older releases have bugs that can stop it from starting, whether or not
the network is used: up to 5.5.5, and every 5.4 release, it can restart over and over when little internal RAM is left at
startup ([esp-idf#19020](https://github.com/espressif/esp-idf/issues/19020)); up to 5.4.4 it can also fail to start from
stale flash data in the cache.

ESP32-P4 has no Wi-Fi of its own. Wi-Fi is done by an ESP32-C6 connected over SDIO (ESP-Hosted). Tab5 has one on the
board. CoreP4X has none: **Wi-Fi on CoreP4X needs the add-on board with an ESP32-C6.** The project needs two components
in `idf_component.yml`:

```yaml
dependencies:
  espressif/esp_wifi_remote:
    version: ">=0.8"
    rules:
      - if: "target == esp32p4"
      - if: "idf_version >=5.3"
  espressif/esp_hosted:
    version: ">=2.12.13,<3.0"
    rules:
      - if: "target == esp32p4"
      - if: "idf_version >=5.3"
```

The settings are in two parts. Those of ESP32-P4 go in `sdkconfig.defaults.esp32p4`:

```ini
CONFIG_SLAVE_IDF_TARGET_ESP32C6=y
CONFIG_ESP_HOSTED_SDIO_RESET_ACTIVE_HIGH=y
# ESP-IDF 6.1: or the memory is not enough to start
CONFIG_SPIRAM=y
CONFIG_ESP_HOSTED_DFLT_TASK_FROM_SPIRAM=y
CONFIG_ESP_HOSTED_MEMPOOL_PREFER_SPIRAM=y
```

Those of the board go in a file of its own, read after them. Tab5 has an ESP32-P4 before rev 3.00 and CoreP4X one of
rev 3.00 or later, so that an image for one does not start on the other:

```ini
# sdkconfig.tab5
CONFIG_ESP32P4_SELECTS_REV_LESS_V3=y
CONFIG_ESP32P4_REV_MIN_0=y
CONFIG_ESP32P4_TAB5_C6_BOARD=y
```

```ini
# sdkconfig.corep4x
CONFIG_ESP32P4_SELECTS_REV_LESS_V3=n
CONFIG_ESP_HOSTED_SDIO_SLOT_1=y
CONFIG_ESP_HOSTED_PRIV_SDIO_PIN_CLK_SLOT_1=43
CONFIG_ESP_HOSTED_PRIV_SDIO_PIN_CMD_SLOT_1=44
CONFIG_ESP_HOSTED_PRIV_SDIO_PIN_D0_SLOT_1=45
CONFIG_ESP_HOSTED_PRIV_SDIO_PIN_D1_4BIT_BUS_SLOT_1=46
CONFIG_ESP_HOSTED_PRIV_SDIO_PIN_D2_4BIT_BUS_SLOT_1=47
CONFIG_ESP_HOSTED_PRIV_SDIO_PIN_D3_4BIT_BUS_SLOT_1=48
CONFIG_ESP_HOSTED_SDIO_GPIO_RESET_SLAVE=42
```

Build each board in a build directory of its own (ESP-IDF reads `sdkconfig.defaults.esp32p4` right after
`sdkconfig.defaults`, then the board):

```sh
idf.py -B build_tab5 -DSDKCONFIG=build_tab5/sdkconfig -DIDF_TARGET=esp32p4 "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.tab5" build
idf.py -B build_corep4x -DSDKCONFIG=build_corep4x/sdkconfig -DIDF_TARGET=esp32p4 "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.corep4x" build
```

The ESP-IDF examples of the M5Unit-* libraries do the same with `-DM5_BOARD=tab5` / `-DM5_BOARD=corep4x`.
ESP-IDF 5.5 needs a Component Manager of 2.5 or later for esp_hosted.

### CoreP4X

- The PHY of wired Ethernet is on the shared 3.3 V rail, which is off after power on. `M5.begin()` turns it on. Without
  M5Unified the application has to do that itself, or `begin()` fails. See `boardConfigCoreP4X()` in `net.hpp`.
- Wi-Fi requires the add-on board with an ESP32-C6. It is not tried unless the sketch says that the board is there:

  ```cpp
  auto board     = net::boardConfig();  // Or boardConfigCoreP4X() without M5Unified
  board.has_wifi = true;                // Only if the add-on board (ESP32-C6) is there
  net::begin(cfg, board);
  ```

  Do not set `has_wifi` without the add-on board. Each attempt takes 3.5 seconds then, and about 9 KB of memory that is
  not given back (ESP-IDF 5.5 and 6.1).
- On ESP-IDF, Wi-Fi also needs the settings of [ESP32-P4 on ESP-IDF](#esp32-p4-on-esp-idf-tab5-corep4x).
- When wired Ethernet stops (no link in time, `end()`), ESP-IDF 5.5 (and Arduino-ESP32 3.3, which is built on it) logs
  four errors such as `failed to remove MAC filter` and `Failed to remove multicast filter for IPv4`. They are harmless:
  an issue of ESP-IDF 5.5, fixed in 6.0.1 and later. Wi-Fi after that and the next `begin()` work as usual.

### ESP32-C5 (2.4 GHz and 5 GHz)

- It looks for the access point in both bands. Mostly it connects within a few seconds. If the first scan misses the
  access point, it waits until all the channels have been scanned (about 12 seconds in Japan with the default settings of
  ESP-IDF), so that it can take 15 seconds. That is why `station_timeout_ms` is 40 seconds there.
- It takes the first access point that it finds, not the one with the strongest signal.
- An access point of its own is on 2.4 GHz only.
- `cfg.wifi_band` chooses the band of a station:

  | `net::Band` | | Connecting takes |
  |---|---|---|
  | `Any` (default) | The access point that is found first, in either band | Mostly a few seconds, sometimes 15 |
  | `Prefer5GHz` | 5 GHz if the access point is there, unless it is more than 20 dB weaker than 2.4 GHz. It scans all the channels first | 13 seconds or more, 25 if the first scan misses it |
  | `Only2_4GHz` | 2.4 GHz only. Does not wait for the scan of 5 GHz | A few seconds |
  | `Only5GHz` | 5 GHz only | A few seconds |

  The other chips have 2.4 GHz only: `Prefer5GHz` connects on 2.4 GHz then, and `Only5GHz` makes `begin()` fail.

  With the stored config (`useStation()` without an SSID), a band other than `Any` changes the scan settings of that
  config for the connection. The stored config itself stays as it is.

  ```cpp
  net::config_t cfg{};
  cfg.useStation("ssid", "password");
  cfg.wifi_band = net::Band::Prefer5GHz;
  ```

Checked on ToughC5 with Arduino. ESP32-C5 needs ESP-IDF 5.5 or later.

### Hidden SSIDs

A hidden SSID may not be found on the channels where the chip only listens. These are 12 to 14, and the channels of the
5 GHz band that are shared with radar (52 to 144 in most countries).

## IPv4 and IPv6

A station and wired Ethernet use IPv4 and IPv6, whichever the network has. An access point is IPv4 only.

| SDK | Network with both | Network with IPv6 only |
|---|---|---|
| Arduino-ESP32 3.x | Yes | Yes |
| Arduino-ESP32 2.x | Yes | It connects, but names cannot be resolved: the SDK does not get the DNS servers over IPv6 |
| ESP-IDF | With the settings below. IPv4 only without them | With the settings below |

```ini
CONFIG_LWIP_IPV6_AUTOCONFIG=y
CONFIG_LWIP_IPV6_RDNSS_MAX_DNS_SERVERS=2
CONFIG_LWIP_IPV6_DHCP6=y
```

Keep `CONFIG_LWIP_DNS_MAX_SERVERS` at 2 or more (3 by default): ESP-IDF keeps the last place for a fallback server, and
with 1 place the DNS server from DHCP is never used.

On ESP-IDF 5.1 or later, IPv4 can be left out (`CONFIG_LWIP_IPV4=n`). ESP-Hosted does not build without it, so that Wi-Fi
on ESP32-P4 always needs IPv4.

### Which one is used

| The network has | Default | `cfg.prefer_ipv6 = true` |
|---|---|---|
| IPv4 only | IPv4, at once | IPv4, after waiting 10 seconds for IPv6 |
| Both | IPv4, at once | IPv6, as soon as it is there as well |
| IPv6 only | IPv6, after waiting 10 seconds for IPv4 | IPv6, as soon as there is a DNS server |
| IPv6 only, unique local addresses (`fd00::/8`) | IPv6, after the whole timeout | IPv6, as soon as there is a DNS server |

The timeouts of `begin()` limit all of that. When one of them ends, an address of either family will do.

- `ip()` gives the address of the preferred family, or else the other. `ip(buf, len, net::Family::IPv6)` asks for one of
  them. An address can arrive after `begin()`, and `ip()` can change then.
- `syncTime()` asks each server over the preferred family first, and then over the other.
- An IPv6 address does not mean that the Internet can be reached with it. That is why IPv4 is the default.

### Your own connections

The preference is for `begin()`, `ip()` and `syncTime()` only.

- `getaddrinfo()` with `AF_UNSPEC` asks for an IPv4 address first.
- The DNS servers of both families share one table in the SDK. Each router advertisement (every few minutes, depending on the router) writes its
  IPv6 servers in front. `syncTime()` puts them in order again, but your own connections can be slow or fail in a network
  where the IPv6 servers do not answer.
- The SDK does not tell when an IPv6 address expires, so `isConnected()` does not notice it.

## Time from NTP

```cpp
net::syncTime(net::NTP_SERVERS_JP, net::NTP_SERVER_COUNT);

const char* const servers[] = {"ntp.example.org", "192.168.1.10"};  // Names, IPv4 or IPv6 addresses
net::syncTime(servers, 2);
```

There are lists for Japan (`NTP_SERVERS_JP`), the United States (`NTP_SERVERS_US`), Europe (`NTP_SERVERS_EU`) and China
(`NTP_SERVERS_CN`). The servers are in `ntp.hpp`.

The servers are asked one after the other, starting with a random one, so that a sketch that restarts over and over does
not always ask the same one. A server that refuses (Kiss-o'-Death) is not asked again within the same call. These are
public services, so synchronize only now and then. 
The clock is UTC. For `localtime()`, set the time zone of your place:

```cpp
setenv("TZ", "JST-9", 1);  // Japan
tzset();
```

| Place | `TZ` |
|---|---|
| Japan | `JST-9` |
| China | `CST-8` |
| Central Europe (Germany, France, Italy etc.) | `CET-1CEST,M3.5.0,M10.5.0/3` |
| United Kingdom | `GMT0BST,M3.5.0/1,M10.5.0` |
| United States, Eastern | `EST5EDT,M3.2.0,M11.1.0` |
| United States, Pacific | `PST8PDT,M3.2.0,M11.1.0` |

The sign is the other way round: 9 hours **ahead** of UTC is `-9`. The part after the comma is when daylight saving time
starts and ends.

## If it does not work

The reason is in the log. Build with `M5_LOG_LEVEL=2` or more to see it. On Arduino IDE, set "Core Debug Level" instead.
`NDEBUG` turns the log off.

| Log | What to check |
|---|---|
| `Station: no connection within ... ms` | SSID and password. 5 GHz works on ESP32-C5 only. See also [hidden SSIDs](#hidden-ssids) |
| `The application uses Wi-Fi already` | `<WiFi.h>` is used as well |
| `Ethernet: no link within ... ms` | The cable |
| `Ethernet: is the PHY powered?` | `M5.begin()` has to come first. See [CoreP4X](#corep4x) |
| `failed to remove MAC filter` and three more when wired Ethernet stops | Harmless on ESP-IDF 5.5. See [CoreP4X](#corep4x) |
| `No DNS server: names cannot be resolved` | The network has only IPv6, or `CONFIG_LWIP_DNS_MAX_SERVERS` is 1. See the settings in [IPv4 and IPv6](#ipv4-and-ipv6) |
| `prefer_ipv6 is ignored` | The same settings |
| `No valid reply of ...` | The server does not answer, or a firewall blocks UDP port 123 |

---

# ネットワーク補助

M5Unit-* の examples で使っている、ネットワーク接続と時刻合わせの補助です。ご自分のスケッチやアプリケーションでも使えます。
Arduino と ESP-IDF で同じコードが使えます。

| ヘッダー | |
|---|---|
| `m5_utility/net/net.hpp` | 有線 LAN か Wi-Fi でつなぐ、または Wi-Fi のアクセスポイントになる |
| `m5_utility/net/ntp.hpp` | NTP サーバーで時計を合わせる |

細かい制御 (省電力、ローミング、企業向けの認証など) が必要な場合は、esp_wifi / esp_eth を直接使ってください。
関数ごとの仕様はヘッダーにあります。

## 使い方

```cpp
#include <M5Unified.h>
#include <M5Utility.h>
#include <m5_utility/net/net.hpp>
#include <m5_utility/net/ntp.hpp>
namespace net = m5::utility::net;
```

- `M5Utility.h` からは include されません。
- M5Unified を使うときは、上の例のように、ボードに関係なく `net.hpp` **より前に** `<M5Unified.h>` を include してください。
  そうすれば同じコードが ESP32-P4 (Tab5、CoreP4X) でもビルドできます。P4 では `begin(cfg)` がボードの判別に M5Unified を
  使います (M5GFX 0.2.28 以上)。M5Unified を使わないときは、P4 では代わりにボードの設定を `begin()` に渡します。
  書き方は「[M5Unified を使わない場合](#m5unified-を使わない場合)」を参照してください。
- `<WiFi.h>` や `<ETH.h>` での接続と併用しないでください。接続の上で動くサーバーやクライアント (WebServer、esp_http_server、
  ソケットなど) は使えます。

### Wi-Fi につなぐ

```cpp
net::config_t cfg{};
cfg.useStation("ssid", "password");
if (net::begin(cfg)) {
    char ip[net::IP_LENGTH]{};
    net::ip(ip, sizeof(ip));  // ネットワークから受け取ったアドレス (例: "192.168.1.10"、"2001:db8::1234")
    M5_LOGI("%s", ip);
    net::syncTime(net::NTP_SERVERS_JP, net::NTP_SERVER_COUNT);
}
```

有線 LAN のあるボード (CoreP4X) では、有線を先に試します。有線だけを使うなら `net::begin(net::config_t{})` で足ります。

### アクセスポイントになる

```cpp
net::config_t cfg{};
cfg.ethernet = false;  // 有線 LAN を使わない (CoreP4X では必須。ほかのボードでは無くてもよい)
cfg.useAccessPoint("M5-demo", "12345678");
if (net::begin(cfg)) {
    // スマートフォンなどを "M5-demo" につなぎ、http://192.168.4.1/ を開く (Web サーバーは別に用意する)
}
```

192.168.4.1 は ESP-IDF が AP に付ける既定のアドレスです。ほかのアドレスにするには、`begin()` の前に
`cfg.setAccessPointAddress("10.10.0.1")` を呼びます。ネットマスクは 255.255.255.0 で、スマートフォンなどには同じ範囲の
アドレスが配られます。`net::ip()` は使っているアドレスを返します。アプリケーションが ESP-IDF の API で変えた場合も同じです。

CoreP4X は有線 LAN を先に試します。`cfg.ethernet = false` が無いと、ケーブルがつながっているときは有線で接続し、
アクセスポイントになりません。また、CoreP4X の Wi-Fi には増設ボードと設定が必要です。[CoreP4X](#corep4x-1) を参照してください。

### つながらなければアクセスポイントになる

```cpp
net::config_t cfg{};
cfg.useStation("ssid", "password");
cfg.useAccessPoint("M5-demo", "12345678");
net::begin(cfg);
if (net::mode() == net::Mode::AccessPoint) {
    // つながらなかった
}
```

### 次の起動でも同じネットワークにつなぐ

`begin()` は SSID とパスワードを保存しません。再起動の後も同じネットワークにつなぐには、アプリの保存領域に保存しておき、
起動時に読んで `useStation()` に渡します。NVS の暗号化を有効にしない限り、NVS には平文で残ります。

Arduino (`Preferences`):

```cpp
#include <Preferences.h>

// 保存する (利用者が入力した後など)
void save_network(const char* ssid, const char* password)
{
    Preferences pref;
    pref.begin("myapp", false);
    pref.putString("ssid", ssid);
    pref.putString("pass", password);
    pref.end();
}

// 使う
Preferences pref;
pref.begin("myapp", true);
const String ssid = pref.getString("ssid", "");
const String pass = pref.getString("pass", "");
pref.end();

net::config_t cfg{};
if (ssid.length()) {
    cfg.useStation(ssid.c_str(), pass.c_str());
}
cfg.useAccessPoint("M5-demo", "12345678");  // まだ保存していない、またはつながらない
net::begin(cfg);
```

ESP-IDF:

```cpp
#include <nvs.h>
#include <nvs_flash.h>

// 保存する
void save_network(const char* ssid, const char* password)
{
    nvs_handle_t h{};
    if (nvs_open("myapp", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_str(h, "ssid", ssid);
        nvs_set_str(h, "pass", password);
        nvs_commit(h);
        nvs_close(h);
    }
}

// 使う
nvs_flash_init();  // begin() もするが、それより前に要る
char ssid[33]{};
char pass[65]{};
size_t ssid_size{sizeof(ssid)};
size_t pass_size{sizeof(pass)};
net::config_t cfg{};
nvs_handle_t h{};
if (nvs_open("myapp", NVS_READONLY, &h) == ESP_OK) {
    if (nvs_get_str(h, "ssid", ssid, &ssid_size) == ESP_OK && nvs_get_str(h, "pass", pass, &pass_size) == ESP_OK) {
        cfg.useStation(ssid, pass);
    }
    nvs_close(h);
}
cfg.useAccessPoint("M5-demo", "12345678");  // まだ保存していない、またはつながらない
net::begin(cfg);
```

### M5Unified を使わない場合

ESP32-P4 以外のボードでは、`<M5Unified.h>` を外すだけで、ほかは同じです。ESP32-P4 では `begin(cfg)` が使えなくなるので、
ボードの設定を渡します。

```cpp
// CoreP4X
net::begin(cfg, net::boardConfigCoreP4X());

// Tab5
net::begin(cfg, net::boardConfigTab5());

// ほかのボード (CoreS3、NanoC6、ToughC5 など): M5Unified を使う場合と同じ
net::begin(cfg);
```

CoreP4X では、先に PHY の電源を入れておく必要があります。[CoreP4X](#corep4x-1) を参照してください。

Tab5 の `boardConfigTab5()` は、Wi-Fi を担う ESP32-C6 の SDIO のピンを渡します。Arduino では、ふだんは `M5.begin()` が
このピンを設定するので、M5Unified を使わないときは渡さないと Wi-Fi が動きません。ESP-IDF では、ピンは sdkconfig で決まります。
[ESP-IDF で ESP32-P4 を使う場合](#esp-idf-で-esp32-p4-を使う場合-tab5--corep4x) を参照してください。

## `begin()` が試す順番

```
有線 LAN ──リンクかアドレスが無い──> Wi-Fi の STA ──時間内につながらない──> Wi-Fi の AP ──> false
(対応ボードのみ)                     (useStation())                        (useAccessPoint())
```

最初につながったものを使います。有線 LAN を試さない場合は `cfg.ethernet = false` にします。既定は `true` ですが、
有線 LAN を試すのは有線 LAN のある CoreP4X だけです。ほかのボードは、`cfg.ethernet` の値に関係なく有線 LAN を試さず、
Wi-Fi から始めます。CoreP4X でケーブルが無いと、`begin()` は `ethernet_link_timeout_ms` (5 秒) のあいだリンクを待ってから
Wi-Fi に移ります。

| 設定 | 既定 | |
|---|---|---|
| `ethernet` | `true` | 有線 LAN を試す (CoreP4X のみ) |
| `ethernet_link_timeout_ms` | 5 秒 | ケーブルがつながっているか |
| `ethernet_ip_timeout_ms` | 10 秒 | リンクした後、アドレスが届くまで |
| `station_timeout_ms` | 20 秒 (ESP32-C5 は 40 秒) | 接続してアドレスが届くまで |

`begin()` は、Wi-Fi のドライバーがデータを置く NVS を初期化します。NVS のパーティションに空きページが無いときと、新しい版の
NVS のデータが入っているときは、Arduino の core が起動時にするのと同じく、先にパーティション全体を消去します。アプリが NVS に
保存したものも消えます。NVS のほかのエラーでは消去せず、`begin()` は false を返します。

`begin()` は接続先を Wi-Fi のドライバーに保存しません。ほかのアプリが保存したもの (Arduino の `WiFi.begin()` など) は
そのまま残ります。[次の起動でも同じネットワークにつなぐ](#次の起動でも同じネットワークにつなぐ) を参照してください。

## ボード

| | Wi-Fi | 有線 LAN | IPv6 | 必要なもの |
|---|---|---|---|---|
| Wi-Fi 内蔵チップのボード | 対応 (ESP32-C5 は 2.4 GHz と 5 GHz) | 非対応 | 対応 | - |
| Tab5 | 対応 | 非対応 | 対応 | Arduino-ESP32 3.3.1 以上、または ESP-IDF で esp_wifi_remote と esp_hosted |
| CoreP4X | 増設ボードで対応 | 対応 | 対応 | ESP-IDF 5.4 以上 (5.5.7 以上か 6.1 を推奨)、Arduino-ESP32 3.2 以上 |
| ESP32-H2 のボード | 非対応 | 非対応 | - | - |
| PC (Windows / macOS / Linux) | 非対応 | 非対応 | - | ビルドは通りますが、`begin()` と `syncTime()` は常に false を返します |

### ESP-IDF で ESP32-P4 を使う場合 (Tab5 / CoreP4X)

ESP32-P4 には ESP-IDF 5.5.7 以上か 6.1 を使ってください。それより前の版には、ネットワークを使うかどうかに関係なく、起動できなくなる
不具合があります。5.5.5 まで (5.4 系はすべて) は、起動のときに内部 RAM の残りが少ないと再起動を繰り返します
([esp-idf#19020](https://github.com/espressif/esp-idf/issues/19020))。5.4.4 までは、キャッシュに残った古い flash のデータで起動に失敗することもあります。

ESP32-P4 自体には Wi-Fi が無く、SDIO でつないだ ESP32-C6 が Wi-Fi を受け持ちます (ESP-Hosted)。Tab5 は ESP32-C6 を本体に
載せています。CoreP4X の本体には載っていないので、**CoreP4X で Wi-Fi を使うには、ESP32-C6 を載せた増設ボードが必須です。**
`idf_component.yml` に 2 つのコンポーネントが必要です。

```yaml
dependencies:
  espressif/esp_wifi_remote:
    version: ">=0.8"
    rules:
      - if: "target == esp32p4"
      - if: "idf_version >=5.3"
  espressif/esp_hosted:
    version: ">=2.12.13,<3.0"
    rules:
      - if: "target == esp32p4"
      - if: "idf_version >=5.3"
```

設定は 2 つに分けます。ESP32-P4 の設定は `sdkconfig.defaults.esp32p4` に書きます。

```ini
CONFIG_SLAVE_IDF_TARGET_ESP32C6=y
CONFIG_ESP_HOSTED_SDIO_RESET_ACTIVE_HIGH=y
# ESP-IDF 6.1: 無いとメモリが足りずに起動しない
CONFIG_SPIRAM=y
CONFIG_ESP_HOSTED_DFLT_TASK_FROM_SPIRAM=y
CONFIG_ESP_HOSTED_MEMPOOL_PREFER_SPIRAM=y
```

ボードの設定は別のファイルに書き、その後に読ませます。Tab5 の ESP32-P4 は rev 3.00 より前、CoreP4X は rev 3.00 以降なので、
片方向けのイメージはもう片方では起動しません。

```ini
# sdkconfig.tab5
CONFIG_ESP32P4_SELECTS_REV_LESS_V3=y
CONFIG_ESP32P4_REV_MIN_0=y
CONFIG_ESP32P4_TAB5_C6_BOARD=y
```

```ini
# sdkconfig.corep4x
CONFIG_ESP32P4_SELECTS_REV_LESS_V3=n
CONFIG_ESP_HOSTED_SDIO_SLOT_1=y
CONFIG_ESP_HOSTED_PRIV_SDIO_PIN_CLK_SLOT_1=43
CONFIG_ESP_HOSTED_PRIV_SDIO_PIN_CMD_SLOT_1=44
CONFIG_ESP_HOSTED_PRIV_SDIO_PIN_D0_SLOT_1=45
CONFIG_ESP_HOSTED_PRIV_SDIO_PIN_D1_4BIT_BUS_SLOT_1=46
CONFIG_ESP_HOSTED_PRIV_SDIO_PIN_D2_4BIT_BUS_SLOT_1=47
CONFIG_ESP_HOSTED_PRIV_SDIO_PIN_D3_4BIT_BUS_SLOT_1=48
CONFIG_ESP_HOSTED_SDIO_GPIO_RESET_SLAVE=42
```

ボードごとにビルドディレクトリを分けてビルドします (ESP-IDF は `sdkconfig.defaults` の直後に `sdkconfig.defaults.esp32p4` を読み、
その後にボードの設定を読みます)。

```sh
idf.py -B build_tab5 -DSDKCONFIG=build_tab5/sdkconfig -DIDF_TARGET=esp32p4 "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.tab5" build
idf.py -B build_corep4x -DSDKCONFIG=build_corep4x/sdkconfig -DIDF_TARGET=esp32p4 "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.corep4x" build
```

M5Unit-* ライブラリの ESP-IDF の example は、同じことを `-DM5_BOARD=tab5` / `-DM5_BOARD=corep4x` で行います。
ESP-IDF 5.5 で esp_hosted を使うには、Component Manager 2.5 以上が必要です。

### CoreP4X

- 有線 LAN の PHY は、電源を入れた直後はオフの共用 3.3 V 電源につながっています。`M5.begin()` がオンにします。M5Unified を
  使わない場合は、アプリケーション側でオンにしないと `begin()` が失敗します。`net.hpp` の `boardConfigCoreP4X()` を参照してください。
- Wi-Fi には、ESP32-C6 を載せた増設ボードが必須です。増設ボードがあることをスケッチで指定しない限り、Wi-Fi は試しません。

  ```cpp
  auto board     = net::boardConfig();  // M5Unified を使わない場合は boardConfigCoreP4X()
  board.has_wifi = true;                // 増設ボード (ESP32-C6) が付いている場合だけ true にする
  net::begin(cfg, board);
  ```

  増設ボードが無いときは `has_wifi` を設定しないでください。試すたびに 3.5 秒かかり、約 9 KB のメモリが戻りません (ESP-IDF 5.5 / 6.1)。
- ESP-IDF の Wi-Fi には、[ESP-IDF で ESP32-P4 を使う場合](#esp-idf-で-esp32-p4-を使う場合-tab5--corep4x) の設定も必要です。
- 有線 LAN を止めるとき (時間内にリンクが無い、`end()`)、ESP-IDF 5.5 (とそれを使う Arduino-ESP32 3.3) は
  `failed to remove MAC filter` や `Failed to remove multicast filter for IPv4` などのエラーを 4 行出します。害はありません。
  ESP-IDF 5.5 の不具合で、6.0.1 以降では直っています。その後の Wi-Fi も、次の `begin()` も通常どおり動きます。

### ESP32-C5 (2.4 GHz と 5 GHz)

- 両方のバンドで接続先を探します。普段は数秒でつながりますが、最初の探索で見つからないと、全チャンネルを一巡するまで
  (日本で約 12 秒、ESP-IDF の既定の設定) 待つので、15 秒ほどかかることがあります。そのため `station_timeout_ms` の既定は 40 秒です。
- 電波の強さではなく、最初に見つかったアクセスポイントにつなぎます。
- AP になるときは 2.4 GHz だけです。
- STA のバンドは `cfg.wifi_band` で選べます。

  | `net::Band` | | 接続にかかる時間 |
  |---|---|---|
  | `Any` (既定) | 両方のバンドで、最初に見つかったアクセスポイント | 普段は数秒、ときどき 15 秒 |
  | `Prefer5GHz` | 5 GHz にあれば 5 GHz。ただし 2.4 GHz より 20 dB を超えて弱いときは 2.4 GHz。全チャンネルを探してから選ぶ | 13 秒以上。最初の探索で見つからないと 25 秒ほど |
  | `Only2_4GHz` | 2.4 GHz だけ。5 GHz の探索を待たない | 数秒 |
  | `Only5GHz` | 5 GHz だけ | 数秒 |

  ほかのチップは 2.4 GHz だけなので、`Prefer5GHz` は 2.4 GHz でつなぎ、`Only5GHz` では `begin()` が失敗します。

  保存済みの設定 (SSID を渡さない `useStation()`) で `Any` 以外を指定すると、その接続でだけ探索方法を変えます。
  保存済みの設定そのものは変わりません。

  ```cpp
  net::config_t cfg{};
  cfg.useStation("ssid", "password");
  cfg.wifi_band = net::Band::Prefer5GHz;
  ```

確認は ToughC5 の Arduino で行いました。ESP32-C5 には ESP-IDF 5.5 以上が必要です。

### ステルスの SSID

チップが聞くだけのチャンネルでは、ステルスの SSID が見つからないことがあります。12〜14 と、5 GHz のうちレーダーと共用する
チャンネル (多くの国で 52〜144) です。

## IPv4 と IPv6

STA と有線 LAN は、IPv4 と IPv6 のうちネットワークにあるほうを使います。AP は IPv4 だけです。

| SDK | 両方あるネットワーク | IPv6 だけのネットワーク |
|---|---|---|
| Arduino-ESP32 3.x | 対応 | 対応 |
| Arduino-ESP32 2.x | 対応 | つながるが名前解決ができない (SDK が IPv6 で DNS サーバーを受け取れない) |
| ESP-IDF | 下の設定で対応。無ければ IPv4 だけ | 下の設定で対応 |

```ini
CONFIG_LWIP_IPV6_AUTOCONFIG=y
CONFIG_LWIP_IPV6_RDNSS_MAX_DNS_SERVERS=2
CONFIG_LWIP_IPV6_DHCP6=y
```

`CONFIG_LWIP_DNS_MAX_SERVERS` は 2 以上 (既定は 3) にしてください。ESP-IDF は最後の 1 つを予備のサーバーのために空けておくので、
1 だと DHCP で受け取った DNS サーバーが使われません。

ESP-IDF 5.1 以上では、IPv4 を外すこともできます (`CONFIG_LWIP_IPV4=n`)。ただし ESP-Hosted は IPv4 が無いとビルドできないので、
ESP32-P4 の Wi-Fi には IPv4 が必要です。

### どちらを使うか

| ネットワークにあるもの | 既定 | `cfg.prefer_ipv6 = true` |
|---|---|---|
| IPv4 だけ | IPv4。すぐ完了 | IPv4。IPv6 を 10 秒待って完了 |
| 両方 | IPv4。すぐ完了 | IPv6。届きしだい完了 |
| IPv6 だけ | IPv6。IPv4 を 10 秒待って完了 | IPv6。DNS サーバーが分かりしだい完了 |
| IPv6 だけ (ユニークローカル `fd00::/8`) | IPv6。時間切れまで待って完了 | IPv6。DNS サーバーが分かりしだい完了 |

どの場合も、`begin()` の時間切れを超えては待ちません。時間切れになった時点で、どちらかのアドレスがあれば成功です。

- `ip()` は優先するほうのアドレスを、無ければもう一方を返します。`ip(buf, len, net::Family::IPv6)` のように指定もできます。
  `begin()` の後にアドレスが届き、`ip()` の結果が変わることがあります。
- `syncTime()` は、サーバーごとに優先するほうで問い合わせ、だめならもう一方で問い合わせます。
- IPv6 のアドレスがあっても、インターネットに出られるとは限りません。既定が IPv4 なのはこのためです。

### 自分の通信で使う場合

優先の設定が効くのは、`begin()`、`ip()`、`syncTime()` だけです。

- `getaddrinfo()` は、`AF_UNSPEC` なら IPv4 のアドレスを先に問い合わせます。
- SDK の DNS サーバーの表は、IPv4 と IPv6 で共用です。ルーターの通知が届くたび (間隔はルーターによるが、数分ごと)、IPv6 のサーバーが先頭に書かれます。
  `syncTime()` は並べ直しますが、IPv6 のサーバーが応答しないネットワークでは、自分の通信が遅くなったり失敗したりすることがあります。
- IPv6 のアドレスの期限切れは SDK が知らせないので、`isConnected()` は気付きません。

## NTP で時刻を合わせる

```cpp
net::syncTime(net::NTP_SERVERS_JP, net::NTP_SERVER_COUNT);

const char* const servers[] = {"ntp.example.org", "192.168.1.10"};  // 名前、IPv4 / IPv6 のアドレス
net::syncTime(servers, 2);
```

日本 (`NTP_SERVERS_JP`)、米国 (`NTP_SERVERS_US`)、欧州 (`NTP_SERVERS_EU`)、中国 (`NTP_SERVERS_CN`) のリストがあります。
サーバーの名前は `ntp.hpp` にあります。

サーバーは 1 台ずつ順に問い合わせます。最初の 1 台は毎回ランダムに選ぶので、再起動を繰り返すスケッチでも、同じサーバーに
集中しません。問い合わせを断ってきたサーバー (Kiss-o'-Death) には、その呼び出しの中では二度と問い合わせません。
公開のサービスなので、たまに合わせるだけにしてください。
時計は UTC です。`localtime()` を使う場合は、使う場所のタイムゾーンを設定します。

```cpp
setenv("TZ", "JST-9", 1);  // 日本の場合
tzset();
```

| 場所 | `TZ` |
|---|---|
| 日本 | `JST-9` |
| 中国 | `CST-8` |
| 中央ヨーロッパ (ドイツ、フランス、イタリアなど) | `CET-1CEST,M3.5.0,M10.5.0/3` |
| 英国 | `GMT0BST,M3.5.0/1,M10.5.0` |
| 米国東部 | `EST5EDT,M3.2.0,M11.1.0` |
| 米国太平洋 | `PST8PDT,M3.2.0,M11.1.0` |

符号は逆です。UTC より 9 時間**進んでいる**場合に `-9` と書きます。コンマの後は、夏時間の始まりと終わりです。

## うまく動かないとき

理由はログに出ます。`M5_LOG_LEVEL=2` 以上でビルドしてください。Arduino IDE では「Core Debug Level」を設定します。
`NDEBUG` を定義するとログは出ません。

| ログ | 確かめること |
|---|---|
| `Station: no connection within ... ms` | SSID とパスワード。5 GHz を使えるのは ESP32-C5 だけです。[ステルスの SSID](#ステルスの-ssid) も参照 |
| `The application uses Wi-Fi already` | `<WiFi.h>` を併用している |
| `Ethernet: no link within ... ms` | ケーブル |
| `Ethernet: is the PHY powered?` | 先に `M5.begin()` を呼ぶ。[CoreP4X](#corep4x-1) を参照 |
| 有線 LAN を止めるときの `failed to remove MAC filter` ほか 3 行 | ESP-IDF 5.5 では害なし。[CoreP4X](#corep4x-1) を参照 |
| `No DNS server: names cannot be resolved` | IPv6 だけのネットワーク、または `CONFIG_LWIP_DNS_MAX_SERVERS` が 1。[IPv4 と IPv6](#ipv4-と-ipv6) の設定を参照 |
| `prefer_ipv6 is ignored` | 同じ設定を参照 |
| `No valid reply of ...` | サーバーが応答しない、またはファイアウォールが UDP の 123 番を止めている |
