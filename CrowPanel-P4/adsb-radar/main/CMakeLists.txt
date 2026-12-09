idf_component_register(SRCS "main.c" "display.c" "ui.c" "sdcard.c"
                       REQUIRES librtlsdr adsb esp_timer esp_hw_support esp_lcd esp_driver_gpio esp_driver_ledc esp_driver_sdmmc sdmmc fatfs vfs freertos log)
