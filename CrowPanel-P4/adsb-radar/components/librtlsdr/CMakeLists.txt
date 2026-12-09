idf_component_register(SRCS "src/librtlsdr.c"
                            "src/libusb_esp.c"
                            "src/tuner_e4k.c"
                            "src/tuner_fc0012.c"
                            "src/tuner_fc0013.c"
                            "src/tuner_fc2580.c"
                            "src/tuner_r82xx.c"
                       INCLUDE_DIRS "include"
                       REQUIRES usb freertos log esp_hw_support)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-error -Wno-unused-variable -Wno-unused-but-set-variable -Wno-unused-function -Wno-format)
