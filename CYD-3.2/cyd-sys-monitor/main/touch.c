#include <string.h>
#include "esp_log.h"
#include "gt911.h"
#include "store.h"
#include "touch.h"
#include "ui.h"
#include "xpt2046.h"

#define KEY "touch"

typedef enum {
	NONE,
	GT911,
	XPT2046,
} chip_t;

static const char *TAG = "touch";
static const char *const s_name[] = {"no touch chip found", "GT911", "XPT2046"};
static chip_t s_chip;
static calib_t s_calib;
static bool s_ready = true;

void touch_init(void)
{
	s_chip = xpt2046_init() ? XPT2046 : gt911_init() ? GT911 : NONE;
	if (s_chip == XPT2046)
		s_ready = store_get(KEY, &s_calib, sizeof(s_calib)) && calib_ok(&s_calib);
	ESP_LOGI(TAG, "%s%s", s_name[s_chip], s_ready ? "" : ", not set up yet");
}

bool touch_read(int *x, int *y)
{
	return s_chip == XPT2046 ? xpt2046_read(x, y) : s_chip == GT911 && gt911_read(x, y);
}

void touch_map(int turn, int *x, int *y)
{
	if (s_chip == XPT2046)
		calib_map(&s_calib, ui_long(), ui_short(), *x, *y, x, y);
	for (int i = 0; i < turn; i++) {
		int across = *x;
		*x = *y;
		*y = (i & 1 ? ui_short() : ui_long()) - 1 - across;
	}
}

bool touch_needs_setup(void)
{
	return !s_ready;
}

void touch_forget(void)
{
	s_ready = s_chip != XPT2046;
}

bool touch_setup(int turn, const int raw[CALIB_POINTS][2])
{
	int corner[CALIB_POINTS][2];
	calib_t c;

	for (int i = 0; i < CALIB_POINTS; i++)
		memcpy(corner[(i + turn) % CALIB_POINTS], raw[i], sizeof(raw[i]));
	if (!calib_solve(&c, corner))
		return false;
	s_calib = c;
	s_ready = true;
	store_set(KEY, &s_calib, sizeof(s_calib));
	return true;
}
