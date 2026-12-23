#pragma once

#include <stdbool.h>
#include "calib.h"

void touch_init(void);
bool touch_read(int *x, int *y);
void touch_map(int turn, int *x, int *y);
bool touch_needs_setup(void);
void touch_forget(void);
bool touch_setup(int turn, const int raw[CALIB_POINTS][2]);
