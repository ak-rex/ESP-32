idf_component_register(SRCS "main.c" "display.c" "ui.c" "sdcard.c" "shot.c"
                       REQUIRES librtlsdr adsb esp_timer esp_hw_support esp_lcd esp_driver_gpio esp_driver_ledc esp_driver_sdmmc esp_driver_uart sdmmc fatfs vfs freertos log)
