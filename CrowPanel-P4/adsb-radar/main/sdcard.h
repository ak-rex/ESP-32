#pragma once

#include <stdbool.h>

#define SDCARD_MOUNT "/sdcard"

bool sdcard_mount(void);
bool sdcard_mounted(void);
