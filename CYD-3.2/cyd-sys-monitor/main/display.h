#pragma once

#include <stdbool.h>
#include <stdint.h>

#define STRIP_PIXELS (320 * 40)
#define DISPLAY_HOST SPI2_HOST

bool display_init(int turn);
void display_turn(int turn);
void display_light(bool on);
uint16_t *display_buffer(void);
void display_send(int x, int y, int w, int h);
