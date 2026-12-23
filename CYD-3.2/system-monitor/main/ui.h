#pragma once

#include <stdbool.h>
#include "model.h"

#define UI_LONG 320
#define UI_SHORT 240
#define UI_MAX_PLOTS 4

typedef struct {
	int x;
	int y;
	int w;
	int h;
} rect_t;

void ui_init(void);
void ui_update(const model_t *m);
void ui_draw(const model_t *m, float phase, bool linked);
int ui_plots(rect_t *out);
bool ui_tap(int x, int y);
int ui_tab(void);
void ui_setup(int step, bool again);
void ui_light_mode(bool on);
void ui_portrait(bool on);
rect_t ui_screen(void);
