#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "sdkconfig.h"

#if CONFIG_IDF_TARGET_ESP32P4
#define DISPLAY_LONG 1024
#define STRIP_PIXELS (1024 * 40)
#else
#define DISPLAY_LONG 480
#define STRIP_PIXELS (320 * 40)
#define DISPLAY_HOST SPI2_HOST
#endif

int display_init(int turn);
void display_turn(int turn);
void display_light(bool on);
uint16_t *display_buffer(void);
void display_send(int x, int y, int w, int h);
