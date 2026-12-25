# ESP-IDF component manifest for M5Utility.
# Upstream: https://github.com/m5stack/M5Utility (originally Arduino library;
# pure C++ utilities + freertos/esp_timer based compatibility shims, no
# Arduino headers required when ARDUINO is not defined).
#
# Dependencies are PRIV_REQUIRES (implementation-only, not exposed via public
# headers). esp_timer is used in src/m5_utility/compatibility_feature.cpp.
# Only esp_timer (esp_timer_get_time) needs to be listed; freertos
# (vTaskDelay/xPortInIsrContext) and esp_rom (esp_rom_delay_us) are common
# requirements auto-added to every component, so they are intentionally omitted.
file(GLOB_RECURSE SRCS "src/m5_utility/*.cpp")
idf_component_register(
    SRCS ${SRCS}
    INCLUDE_DIRS "src"
    PRIV_REQUIRES esp_timer
)

# The opt-in network helpers (src/m5_utility/net/) use these when the project has them in the build. Optional, so that
# M5Utility does not pull the network components into a project that does not use the helpers.
# They are linked by name after registration; the names with "__" are the ones the Component Manager gives.
idf_component_optional_requires(PRIVATE esp_wifi esp_eth esp_netif esp_event nvs_flash lwip
                                espressif__esp_wifi_remote espressif__esp_hosted)
