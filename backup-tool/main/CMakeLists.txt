# The screen comes from the firmware's own sources; the linker drops the fonts that aren't used.
set(fw "../../firmware/components")
idf_component_register(SRCS "backup_main.c" "${fw}/oled/oled.c" "${fw}/gfx/gfx.c" "${fw}/gfx/fonts.c"
                       INCLUDE_DIRS "." "${fw}/oled" "${fw}/gfx"
                       REQUIRES esp_wifi esp_event esp_netif spi_flash esp_hw_support driver nvs_flash
                                app_update esp_timer esp_http_server mqtt)
