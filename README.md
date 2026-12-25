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

> **NOTE:** The ESP-IDF native build (`idf.py`) targets ESP-IDF **5.1 or later** (5.x and 6.x). ESP32-P4 requires 5.3 or later (5.5.7 or later, or 6.1, is recommended: earlier releases can fail to start on ESP32-P4, see [esp-idf#19020](https://github.com/espressif/esp-idf/issues/19020)), ESP32-C5 requires 5.5 or later, and ESP32-C61 requires 5.5.2 or later. With Arduino-ESP32, the ESP-IDF is the one of the Arduino-ESP32 release (2.x = ESP-IDF 4.4 is supported as well).

### CoreMatrix (ESP32-C61)
To use the library on CoreMatrix with pioarduino 55.03.x, add `-march=rv32imac_zicsr_zifencei -mabi=ilp32` to the compile,
assemble and link flags (see [pio_c61_project/c61_march.py](pio_c61_project/c61_march.py)). Without it, the firmware stops with
`Illegal instruction` right after boot. pioarduino 61.04.00 or later does not need it.


### Network helpers
`m5_utility/net/net.hpp` (wired Ethernet, Wi-Fi station, access point) and `m5_utility/net/ntp.hpp` (time from NTP) are helpers used by the examples of M5Unit-*. You can use them in your own sketches and applications as well. They are opt-in: `M5Utility.h` does not include them, and they add no dependency.

See [docs/network.md](docs/network.md) for the boards, how to use them, and IPv6.

## UnitTest (For internal maintainers)
UnitTest is included, which can run on PlatformIO.

The CoreMatrix test envs are in [pio_c61_project](pio_c61_project), not in the root `platformio.ini`.
pioarduino builds the ESP32-C61 Arduino libraries with ESP-IDF, which uses the `CMakeLists.txt` of the project directory
and deletes it afterwards, and the root has the `CMakeLists.txt` of this library (ESP-IDF component).

```sh
pio test -d pio_c61_project -e test_CoreMatrix
```

In VSCode, open `pio_c61_project` (or add it to the workspace).

> [!NOTE]
> This is a temporary setup for the current pioarduino (55.03.x) and may change in a future release.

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

> **NOTE:** ESP-IDF native のビルド (`idf.py`) は ESP-IDF **5.1 以降** (5.x と 6.x) が対象です。ESP32-P4 は 5.3 以降が必要です (5.5.7 以降か 6.1 を推奨。それより前の版は ESP32-P4 で起動に失敗することがあります。[esp-idf#19020](https://github.com/espressif/esp-idf/issues/19020))。ESP32-C5 は 5.5 以降、ESP32-C61 は 5.5.2 以降が必要です。Arduino-ESP32 で使う場合の ESP-IDF は、Arduino-ESP32 の版で決まります (2.x = ESP-IDF 4.4 にも対応しています)。

### CoreMatrix (ESP32-C61)
pioarduino 55.03.x で CoreMatrix に使うときは、`-march=rv32imac_zicsr_zifencei -mabi=ilp32` を compile / assemble / link のフラグに足してください
([pio_c61_project/c61_march.py](pio_c61_project/c61_march.py) を参照)。足さないと、起動直後に `Illegal instruction` で止まります。pioarduino 61.04.00 以上では不要です。


### ネットワーク補助
`m5_utility/net/net.hpp` (有線 LAN、Wi-Fi の STA / AP) と `m5_utility/net/ntp.hpp` (NTP による時刻合わせ) は、M5Unit-* の examples で使っている補助です。ご自分のスケッチやアプリケーションでも使えます。`M5Utility.h` からは include されず、使わなければ依存も増えません。

対応ボード、使い方、IPv6 については [docs/network.md](docs/network.md#ネットワーク補助) を参照してください。

## ユニットテスト(メンテナンス用)
googleTest によるユニットテストを内包しています。 PlatformIO で実行できます。

CoreMatrix の試験の env は、ルートの `platformio.ini` ではなく [pio_c61_project](pio_c61_project) にあります。
pioarduino は ESP32-C61 の Arduino のライブラリを ESP-IDF でビルドし、そのときにプロジェクトの `CMakeLists.txt` を使って、あとで消します。
ルートにはこのライブラリの `CMakeLists.txt` (ESP-IDF のコンポーネント) があるためです。

```sh
pio test -d pio_c61_project -e test_CoreMatrix
```

VSCode では `pio_c61_project` を開くか、workspace に足してください。

> [!NOTE]
> これは今の pioarduino (55.03.x) に合わせた一時的な形で、今後の版で変わることがあります。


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




