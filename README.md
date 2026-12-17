# M5Utility

[日本語](#概要)

## Overview
This library is a collection of common functionality for other M5Libraries and products.

## Supported environments
Requires a C++11 (or later) toolchain that ships the C++ standard library (libstdc++ / libc++).

- ESP32 family (ESP-IDF and Arduino-ESP32, all chips)
- Non-ESP32 Arduino cores with the C++ standard library (e.g. SAMD, RP2040, Renesas RA (UNO R4))
- Hosted C++ environments (native unit tests etc.)

AVR cores (Arduino Uno / Mega etc.) are **not** supported because avr-gcc does not provide the C++ standard library.

### Network helpers
`m5_utility/net/net.hpp` (wired Ethernet, Wi-Fi station, access point) and `m5_utility/net/ntp.hpp` (time from NTP) are helpers used by the examples of M5Unit-*. You can use them in your own sketches and applications as well. They are opt-in: `M5Utility.h` does not include them, and they add no dependency.

| | Wi-Fi | Wired Ethernet | IPv6 | Needs |
|---|---|---|---|---|
| Boards with Wi-Fi on the chip | Yes (ESP32-C5: 2.4 and 5 GHz) | No | Yes | - |
| Tab5 | Yes | No | Yes | Arduino-ESP32 3.3.1 or later, or esp_wifi_remote and esp_hosted on ESP-IDF |
| CoreP4X | With the add-on board | Yes | Yes | ESP-IDF 5.4 or later, Arduino-ESP32 3.2 or later |
| Boards with ESP32-H2 | No | No | - | - |
| PC (Windows, macOS, Linux) | No | No | - | It builds, but `begin()` and `syncTime()` always return false |

See [docs/network.md](docs/network.md) for how to use them, and the header files for each function.

## UnitTest (For internal maintainers)
UnitTest is included, which can run on PlatformIO.

## Doxygen document

[GitHub Pages](https://m5stack.github.io/M5Utility/)

If you want to generate documents on your local machine, execute the following command

```
bash docs/doxy.sh
```

It will output it under docs/html  
If you want to output Git commit hashes to html, do it for the git cloned folder.

### Required
- [Doxygen](https://www.doxygen.nl/)
- [Git](https://git-scm.com/) (Output commit hash to html)


---

## 概要
このライブラリは M5Stack 関連ライブラリのための共通ライブラリです。

## 対応環境
C++11 以降かつ C++ 標準ライブラリ (libstdc++ / libc++) を持つツールチェーンが必要です。

- ESP32 ファミリー (ESP-IDF および Arduino-ESP32、全チップ)
- C++ 標準ライブラリを持つ非 ESP32 Arduino コア (SAMD、RP2040、Renesas RA (UNO R4) など)
- ホスト C++ 環境 (ネイティブユニットテストなど)

AVR コア (Arduino Uno / Mega など) は avr-gcc が C++ 標準ライブラリを提供しないため **非対応** です。

### ネットワーク補助
`m5_utility/net/net.hpp` (有線 LAN、Wi-Fi の STA / AP) と `m5_utility/net/ntp.hpp` (NTP による時刻合わせ) は、M5Unit-* の examples で使っている補助です。ご自分のスケッチやアプリケーションでも使えます。`M5Utility.h` からは include されず、使わなければ依存も増えません。

| | Wi-Fi | 有線 LAN | IPv6 | 必要なもの |
|---|---|---|---|---|
| Wi-Fi 内蔵チップのボード | 対応 (ESP32-C5 は 2.4 GHz と 5 GHz) | 非対応 | 対応 | - |
| Tab5 | 対応 | 非対応 | 対応 | Arduino-ESP32 3.3.1 以上、または ESP-IDF で esp_wifi_remote と esp_hosted |
| CoreP4X | 増設ボードで対応 | 対応 | 対応 | ESP-IDF 5.4 以上、Arduino-ESP32 3.2 以上 |
| ESP32-H2 のボード | 非対応 | 非対応 | - | - |
| PC (Windows / macOS / Linux) | 非対応 | 非対応 | - | ビルドは通りますが、`begin()` と `syncTime()` は常に false を返します |

使い方は [docs/network.md](docs/network.md#ネットワーク補助)、関数ごとの仕様はヘッダファイルを参照してください。

## ユニットテスト(メンテナンス用)
googleTest によるユニットテストを内包しています。 PlatformIO で実行できます。


## Doxygen ドキュメント
[GitHub Pages](https://m5stack.github.io/M5Utility/)

あなたのローカルマシンでドキュメントを生成したい場合は、以下のコマンドを実行してください。
```
bash docs/doxy.sh
```
docs/html の下に出力されます。  
Git コミットのハッシュを html に出力したい場合は、 git クローンしたフォルダに対して実行してください。

### 必要な物
- [Doxygen](https://www.doxygen.nl/)
- [Git](https://git-scm.com/)




