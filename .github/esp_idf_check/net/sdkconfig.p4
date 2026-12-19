# ESP32-P4 base: Wi-Fi by the ESP32-C6 over SDIO (docs/network.md). Followed by the board: sdkconfig.tab5 / sdkconfig.corep4x
CONFIG_SLAVE_IDF_TARGET_ESP32C6=y
CONFIG_ESP_HOSTED_SDIO_RESET_ACTIVE_HIGH=y
# ESP-IDF 6.1: or the memory is not enough to start
CONFIG_SPIRAM=y
CONFIG_ESP_HOSTED_DFLT_TASK_FROM_SPIRAM=y
CONFIG_ESP_HOSTED_MEMPOOL_PREFER_SPIRAM=y
