#include <math.h>
#include <stdio.h>
#include <string.h>
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "display.h"
#include "gfx.h"
#include "link.h"
#include "model.h"
#include "radio.h"
#include "store.h"
#include "touch.h"
#include "ui.h"

#define POLL_MS 10
#define FRAME_US 50000
#define PRESS_READS 8
#define SETUP_US 30000000
#define SAMPLE_US 1000000.0f
#define QUIET_US 10000000
#define DARK_US 60000000
#define HOLD_US 800000
#define SETTLE_US 500000
#define ABOUT_US 60000000

static model_t s_model;
static uint8_t s_turn;
static uint8_t s_light_mode;
static int s_step = -1;
static bool s_linked;
static bool s_dark;
static bool s_dirty = true;
static int64_t s_heard;
static int64_t s_active;
static int64_t s_touched;
static int64_t s_settled;
static int64_t s_about;
static int s_frames;
static int64_t s_busy;
static int s_presses;

static float phase(void)
{
	return fminf((esp_timer_get_time() - s_heard) / SAMPLE_US, 1);
}

static uint16_t *paint(int x, int y, int w, int h, float at)
{
	uint16_t *px = display_buffer();

	gfx_target(px, x, y, w, h);
	ui_draw(&s_model, at, s_linked);
	return px;
}

static void draw(rect_t r, float at)
{
	int most = STRIP_PIXELS / r.w;

	for (int y = 0; y < r.h; y += most) {
		int h = r.h - y < most ? r.h - y : most;
		paint(r.x, r.y + y, r.w, h, at);
		display_send(r.x, r.y + y, r.w, h);
	}
}

static void draw_all(float at)
{
	draw(ui_screen(), at);
}

static void hello(void)
{
	char s[32];

	snprintf(s, sizeof(s), "V,%s,%d,%d,%d", VERSION, ui_tab(), s_light_mode, s_turn * 90);
	link_send(s);
	snprintf(s, sizeof(s), "W,%d", ui_procs());
	link_send(s);
}

static void send_screen(void)
{
	static char s[DISPLAY_LONG * 6 + 16];
	rect_t all = ui_screen();
	int most = STRIP_PIXELS / all.w;
	float at = phase();

	snprintf(s, sizeof(s), "S,%d,%d", all.w, all.h);
	link_send(s);
	for (int y = 0; y < all.h; y += most) {
		int h = all.h - y < most ? all.h - y : most;
		const uint16_t *px = paint(0, y, all.w, h, at);
		for (int j = 0; j < h; j++, px += all.w) {
			int n = snprintf(s, sizeof(s), "R,%d,", y + j);
			for (int x = 0; x < all.w;) {
				int run = 1;
				while (x + run < all.w && run < 255 && px[x + run] == px[x])
					run++;
				n += snprintf(s + n, sizeof(s) - n, "%02X%04X", run, px[x]);
				x += run;
			}
			link_send(s);
		}
		display_send(0, y, all.w, h);
	}
	link_send("E");
}

static void send_stats(void)
{
	char s[64];

	snprintf(s, sizeof(s), "I,%d,%d,%u,%u,%d", s_frames, s_frames ? (int)(s_busy / s_frames) : 0,
		(unsigned)esp_get_minimum_free_heap_size(), (unsigned)uxTaskGetStackHighWaterMark(NULL), s_presses);
	link_send(s);
	s_frames = 0;
	s_busy = 0;
}

static void wake(int64_t now)
{
	s_active = now;
	if (s_dark)
		s_dirty = true;
}

static void about(bool on)
{
	if (on || s_about)
		s_dirty = true;
	s_about = on ? esp_timer_get_time() : 0;
	ui_about(on ? "cyd-sys-monitor " VERSION : NULL);
}

static void tap(int x, int y)
{
	int tab = ui_tab();

	if (s_touched < s_settled)
		return;
	if (s_about && !radio_pairing()) {
		about(false);
		return;
	}
	switch (ui_button(x, y, s_linked)) {
	case BUTTON_PAIR:
		radio_pair();
		return;
	case BUTTON_CANCEL:
		radio_cancel();
		return;
	case BUTTON_NO:
		radio_answer(false);
		return;
	case BUTTON_YES:
		radio_answer(true);
		return;
	case BUTTON_NONE:
		break;
	}
	if (!s_linked || radio_pairing() || !ui_tap(x, y))
		return;
	s_dirty = true;
	if (tab != ui_tab())
		hello();
}

static void go(int tab)
{
	about(false);
	if (ui_go(tab))
		s_dirty = true;
	hello();
}

static void setup(int step, bool again)
{
	s_step = step;
	ui_setup(step, again);
	s_dirty = true;
}

static void turn(int way)
{
	if (way != s_turn) {
		s_turn = way;
		ui_portrait(way % 2);
		display_turn(way);
		store_set("turn", &s_turn, sizeof(s_turn));
		s_dirty = true;
		if (s_step >= 0)
			setup(0, false);
	}
	hello();
}

static void light_mode(bool on)
{
	if (on != s_light_mode) {
		s_light_mode = on;
		ui_light_mode(on);
		store_set("light", &s_light_mode, sizeof(s_light_mode));
		s_dirty = true;
	}
	hello();
}

static void read_link(void)
{
	char *body;

	while ((body = link_line())) {
		int x;
		int y;
		if (!strcmp(body, "Q")) {
			hello();
		} else if (!strcmp(body, "S")) {
			send_screen();
		} else if (!strcmp(body, "I")) {
			send_stats();
		} else if (!strcmp(body, "L,0") || !strcmp(body, "L,1")) {
			light_mode(body[2] == '1');
		} else if (sscanf(body, "O,%d", &x) == 1) {
			if (x >= 0 && x < 360 && x % 90 == 0)
				turn(x / 90);
		} else if (sscanf(body, "G,%d", &x) == 1) {
			go(x);
		} else if (!strcmp(body, "A,0") || !strcmp(body, "A,1")) {
			about(body[2] == '1');
		} else if (sscanf(body, "X,%d,%d", &x, &y) == 2) {
			s_touched = esp_timer_get_time();
			tap(x, y);
		} else {
			line_t got = model_line(&s_model, body);
			if (got == LINE_NOTHING)
				continue;
			if (!s_about)
				s_dirty = true;
			if (got == LINE_LIST)
				continue;
			s_heard = esp_timer_get_time();
			s_linked = true;
			wake(s_heard);
			ui_update(&s_model);
		}
	}
}

static void corner(int x, int y)
{
	static int raw[CALIB_POINTS][2];

	raw[s_step][0] = x;
	raw[s_step][1] = y;
	if (s_step + 1 < CALIB_POINTS)
		setup(s_step + 1, false);
	else if (touch_setup(s_turn, raw))
		setup(-1, false);
	else
		setup(0, true);
}

static void read_touch(void)
{
	static bool down;
	static bool used;
	static int64_t since;
	static int sum_x;
	static int sum_y;
	static int count;
	int64_t now = esp_timer_get_time();
	int x;
	int y;
	bool pressed = touch_read(&x, &y);

	if (pressed && !down) {
		used = s_dark;
		since = now;
		sum_x = x;
		sum_y = y;
		count = 1;
		s_touched = now;
		s_presses++;
		wake(now);
		link_wake();
		if (!used && s_step < 0 && touch_needs_setup()) {
			used = true;
			setup(0, false);
		}
	} else if (pressed && !used) {
		if (count < PRESS_READS) {
			sum_x += x;
			sum_y += y;
			count++;
		} else if (s_step >= 0) {
			used = true;
			corner(sum_x / count, sum_y / count);
		} else if (now - since > HOLD_US) {
			used = true;
			turn((s_turn + 2) % 4);
		}
	} else if (!pressed && down && !used && s_step < 0) {
		x = sum_x / count;
		y = sum_y / count;
		touch_map(s_turn, &x, &y);
		tap(x, y);
	}
	down = pressed;
}

static void check_radio(void)
{
	static bool pairing;
	int64_t now = esp_timer_get_time();

	if (radio_poll(link_quiet(), !s_dark)) {
		if (pairing || radio_pairing())
			s_settled = now + SETTLE_US;
		if (!s_dark)
			s_dirty = true;
	}
	pairing = radio_pairing();
	if (pairing)
		wake(now);
}

static void check_link(void)
{
	int64_t now = esp_timer_get_time();

	if (s_linked && now - s_heard > QUIET_US) {
		s_linked = false;
		s_dirty = true;
		s_settled = now + SETTLE_US;
		about(false);
		model_reset(&s_model);
	}
	if (s_about && now - s_about > ABOUT_US)
		about(false);
	if (s_step >= 0 && now - s_touched > SETUP_US)
		setup(-1, false);
	if (!s_dark && now - s_active > DARK_US) {
		s_dark = true;
		s_dirty = false;
		display_light(false);
	}
}

static void show(void)
{
	static int64_t shown;
	int64_t start = esp_timer_get_time();

	if (start - shown < FRAME_US)
		return;
	shown = start;
	if (s_dirty) {
		s_dirty = false;
		draw_all(phase());
		if (s_dark) {
			s_dark = false;
			display_light(true);
		}
	} else if (s_linked && !s_dark) {
		rect_t plot[UI_MAX_PLOTS];
		int n = ui_plots(plot);
		float at = phase();
		for (int i = 0; i < n; i++)
			draw(plot[i], at);
	}
	s_frames++;
	s_busy += esp_timer_get_time() - start;
}

void app_main(void)
{
	int x;
	int y;

	store_init();
	store_get("turn", &s_turn, sizeof(s_turn));
	s_turn %= 4;
	store_get("light", &s_light_mode, sizeof(s_light_mode));
	link_init();
	gfx_init(STRIP_PIXELS);
	ui_init(radio_status(), display_init(s_turn));
	ui_light_mode(s_light_mode);
	ui_portrait(s_turn % 2);
	draw_all(0);
	display_light(true);
	touch_init();
	touch_read(&x, &y);
	if (touch_read(&x, &y))
		touch_forget();
	radio_init();
	s_active = esp_timer_get_time();
	hello();

	for (;;) {
		read_link();
		read_touch();
		check_radio();
		check_link();
		show();
		vTaskDelay(pdMS_TO_TICKS(POLL_MS));
	}
}
