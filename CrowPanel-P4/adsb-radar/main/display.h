#pragma once

#include "lvgl.h"

#define DISPLAY_W 1024
#define DISPLAY_H 600

lv_display_t *display_start(void);
bool touch_start(lv_display_t *disp);
