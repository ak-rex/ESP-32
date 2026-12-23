#pragma once

#include <stdbool.h>

void link_init(void);
char *link_line(void);
void link_send(const char *body);
bool link_quiet(void);
void link_wake(void);
