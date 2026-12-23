#pragma once

#include <stdbool.h>
#include <stdint.h>

#define STRIP_H 40
#define DISPLAY_HOST SPI2_HOST

void display_init(int turn);
void display_turn(int turn);
void display_light(bool on);
uint16_t *display_buffer(void);
void display_send(int x, int y, int w, int h);
