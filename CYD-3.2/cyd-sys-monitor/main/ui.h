#pragma once

#include <stdbool.h>
#include "model.h"
#include "radio.h"

#define UI_MAX_LONG 1024
#define UI_MAX_SHORT 600
#define UI_MAX_PLOTS 4

typedef struct {
	int x;
	int y;
	int w;
	int h;
} rect_t;

typedef enum {
	BUTTON_NONE,
	BUTTON_PAIR,
	BUTTON_CANCEL,
	BUTTON_NO,
	BUTTON_YES,
} button_t;

void ui_init(const radio_t *radio, int wide);
void ui_update(const model_t *m);
void ui_draw(const model_t *m, float phase, bool linked);
int ui_plots(rect_t *out);
bool ui_tap(int x, int y);
bool ui_go(int tab);
button_t ui_button(int x, int y, bool linked);
int ui_tab(void);
int ui_procs(void);
void ui_setup(int step, bool again);
void ui_light_mode(bool on);
void ui_portrait(bool on);
rect_t ui_screen(void);
int ui_long(void);
int ui_short(void);
