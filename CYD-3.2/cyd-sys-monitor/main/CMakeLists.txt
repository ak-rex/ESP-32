set(srcs "main.c" "touch.c" "gt911.c" "calib.c" "link.c" "store.c" "ui.c" "gfx.c" "font.c" "about.c" "montserrat.c" "logo.c" "model.c")
set(needs esp_lcd esp_driver_gpio esp_driver_i2c esp_driver_uart esp_timer nvs_flash)

idf_build_get_property(target IDF_TARGET)
if(target STREQUAL "esp32p4")
    list(APPEND srcs "display_p4.c" "radio_ble.c")
    list(APPEND needs bt esp_driver_ledc)
else()
    list(APPEND srcs "display.c" "xpt2046.c" "radio.c")
    list(APPEND needs bt esp_driver_spi)
endif()

idf_component_register(SRCS ${srcs}
                       INCLUDE_DIRS "."
                       PRIV_REQUIRES ${needs})

idf_build_get_property(project_ver PROJECT_VER)
target_compile_definitions(${COMPONENT_LIB} PRIVATE VERSION="${project_ver}")
if(target STREQUAL "esp32p4")
    target_link_options(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_hosted_init")
endif()
