idf_component_register(SRCS "backup_main.c"
                       INCLUDE_DIRS "."
                       REQUIRES esp_wifi esp_event esp_netif spi_flash esp_hw_support driver nvs_flash
                                app_update esp_timer esp_http_server mqtt)
