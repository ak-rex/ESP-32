idf_component_register(SRCS "main.c" "display.c" "touch.c" "gt911.c" "xpt2046.c" "calib.c" "link.c" "radio.c" "store.c"
                            "ui.c" "gfx.c" "font.c" "model.c"
                       INCLUDE_DIRS "."
                       PRIV_REQUIRES bt esp_lcd esp_driver_gpio esp_driver_i2c esp_driver_spi esp_driver_uart esp_timer nvs_flash)

idf_build_get_property(project_ver PROJECT_VER)
target_compile_definitions(${COMPONENT_LIB} PRIVATE VERSION="${project_ver}")
