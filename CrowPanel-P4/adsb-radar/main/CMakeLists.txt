idf_component_register(SRCS "main.c" "display.c" "ui.c" "sdcard.c" "shot.c" "wifi.c" "wifi_ui.c" "beast.c" "details.c" "tiles.c" "settings_ui.c" "logo.c" "lv_mem_psram.c"
                       REQUIRES librtlsdr adsb esp_timer esp_hw_support esp_lcd esp_driver_gpio esp_driver_ledc esp_driver_sdmmc esp_driver_uart sdmmc fatfs vfs freertos log esp_wifi esp_netif esp_event nvs_flash lwip esp_http_client mbedtls esp_rom pthread stb)
target_link_libraries(${COMPONENT_LIB} INTERFACE "-u lv_malloc_core")
idf_build_get_property(project_ver PROJECT_VER)
target_compile_definitions(${COMPONENT_LIB} PRIVATE VERSION="${project_ver}")
