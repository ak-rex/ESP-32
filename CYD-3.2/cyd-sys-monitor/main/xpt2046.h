#pragma once

#include <stdbool.h>

bool xpt2046_init(void);
bool xpt2046_read(int *x, int *y);
