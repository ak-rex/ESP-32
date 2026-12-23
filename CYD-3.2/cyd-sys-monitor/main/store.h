#pragma once

#include <stdbool.h>
#include <stddef.h>

void store_init(void);
bool store_get(const char *key, void *out, size_t n);
void store_set(const char *key, const void *data, size_t n);
