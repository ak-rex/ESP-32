#include <string.h>
#include "esp_log.h"
#include "sdkconfig.h"
#include "gt911.h"
#include "store.h"
#include "touch.h"
#include "ui.h"
#include "xpt2046.h"

#define KEY "touch"

typedef struct {
	const char *name;
	bool (*init)(void);
	bool (*read)(int *x, int *y);
	bool setup;
} chip_t;

static const char *TAG = "touch";
static const chip_t s_chips[] = {
#if CONFIG_IDF_TARGET_ESP32
	{"XPT2046", xpt2046_init, xpt2046_read, true},
#endif
	{"GT911", gt911_init, gt911_read, false},
};
static const chip_t *s_chip;
static calib_t s_calib;
static bool s_ready = true;

void touch_init(void)
{
	for (int i = 0; i < sizeof(s_chips) / sizeof(s_chips[0]) && !s_chip; i++)
		if (s_chips[i].init())
			s_chip = &s_chips[i];
	if (s_chip && s_chip->setup)
		s_ready = store_get(KEY, &s_calib, sizeof(s_calib)) && calib_ok(&s_calib);
	ESP_LOGI(TAG, "%s%s", s_chip ? s_chip->name : "no touch chip found", s_ready ? "" : ", not set up yet");
}

bool touch_read(int *x, int *y)
{
	return s_chip && s_chip->read(x, y);
}

void touch_map(int turn, int *x, int *y)
{
	if (s_chip && s_chip->setup)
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
	s_ready = !s_chip || !s_chip->setup;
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
