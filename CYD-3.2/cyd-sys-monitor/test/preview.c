#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gfx.h"
#include "ui.h"

static model_t s_model;
static uint16_t s_whole[UI_MAX_LONG * UI_MAX_SHORT];
static uint16_t s_part[UI_MAX_LONG * UI_MAX_SHORT];
static rect_t s_all;
static const char *s_mode;
static radio_t s_radio = {.number = 48213, .pc = "workshop"};

static void render(uint16_t *px, rect_t r, float phase, bool linked)
{
	gfx_target(px, r.x, r.y, r.w, r.h);
	ui_draw(&s_model, phase, linked);
}

static int compare(rect_t r)
{
	int bad = 0;

	for (int y = 0; y < r.h; y++)
		for (int x = 0; x < r.w; x++)
			bad += s_part[y * r.w + x] != s_whole[(r.y + y) * s_all.w + r.x + x];
	return bad;
}

static void save(const char *path)
{
	FILE *f = fopen(path, "wb");

	if (!f) {
		perror(path);
		exit(1);
	}
	fprintf(f, "P6\n%d %d\n255\n", s_all.w, s_all.h);
	for (int i = 0; i < s_all.w * s_all.h; i++) {
		uint16_t v = s_whole[i];
		uint8_t rgb[3] = {((v >> 11) * 255 + 15) / 31, ((v >> 5 & 63) * 255 + 31) / 63, ((v & 31) * 255 + 15) / 31};
		fwrite(rgb, 1, 3, f);
	}
	fclose(f);
}

static void shot(const char *dir, const char *name, bool linked)
{
	rect_t plots[UI_MAX_PLOTS];
	char path[512];
	int bad = 0;

	render(s_whole, s_all, 1.0f, linked);
	for (int y = 0; y < s_all.h; y += 37) {
		rect_t r = {0, y, s_all.w, y + 37 < s_all.h ? 37 : s_all.h - y};
		render(s_part, r, 1.0f, linked);
		bad += compare(r);
	}
	int n = linked ? ui_plots(plots) : 0;
	for (int i = 0; i < n; i++) {
		render(s_part, plots[i], 1.0f, linked);
		bad += compare(plots[i]);
	}
	snprintf(path, sizeof(path), "%s/%s%s.ppm", dir, s_mode, name);
	save(path);
	printf("%s%s: %d plots, %d pixels differ when drawn in pieces\n", s_mode, name, n, bad);
	if (bad)
		exit(1);
}

static void bluetooth(const char *dir)
{
	static const struct {
		radio_state_t state;
		const char *name;
	} page[] = {{RADIO_ALONE, "waiting"}, {RADIO_UNANSWERED, "paired"}, {RADIO_PAIRING, "pairing"}, {RADIO_NUMBER, "number"}, {RADIO_AGREED, "confirm"}};

	for (int i = 0; i < 5; i++) {
		s_radio.state = page[i].state;
		shot(dir, page[i].name, false);
	}
	s_radio.state = RADIO_OPEN;
}

static void pages(const char *dir, bool big, bool portrait, bool light)
{
	static const char *const mode[2][2][2] = {
		{{"", "light-"}, {"portrait-", "portrait-light-"}},
		{{"big-", "big-light-"}, {"big-portrait-", "big-portrait-light-"}},
	};
	int top;
	int part;

	ui_portrait(portrait);
	ui_light_mode(light);
	s_all = ui_screen();
	s_mode = mode[big][portrait][light];
	top = portrait ? s_all.h / 10 : s_all.h * 3 / 40;
	part = (s_all.h - top) / 4;
	ui_tap(30, 5);
	bluetooth(dir);
	shot(dir, "overview", true);
	ui_tap(100, top + part / 2);
	shot(dir, "cpu", true);
	ui_tap(100, 100);
	ui_tap(100, top + part * 3 / 2);
	shot(dir, "memory", true);
	ui_tap(100, 100);
	ui_tap(100, top + part * 5 / 2);
	shot(dir, "network", true);
	ui_tap(100, 100);
	ui_tap(100, top + part * 7 / 2);
	shot(dir, "disk", true);
	ui_tap(s_all.w / 2, 5);
	shot(dir, "processes", true);
	ui_tap(s_all.w - 40, 5);
	shot(dir, "files", true);
	ui_setup(1, false);
	shot(dir, "setup", true);
	ui_setup(-1, false);
}

int main(int argc, char **argv)
{
	char line[600];
	int samples = 0;
	int bad = 0;

	if (argc != 2) {
		fprintf(stderr, "usage: cyd-sys-monitor - | %s <folder>\n", argv[0]);
		return 1;
	}
	gfx_init(UI_MAX_LONG * UI_MAX_SHORT);
	while (fgets(line, sizeof(line), stdin)) {
		line[strcspn(line, "\r\n")] = 0;
		char *body = model_unwrap(line);
		if (body)
			samples += model_line(&s_model, body) == LINE_SAMPLE;
		else
			bad++;
	}
	printf("%d samples, %d bad lines, %d CPUs, %d processes, %d file systems\n", samples, bad, s_model.cpus, s_model.nprocs, s_model.ndisks);
	for (int big = 0; big < 2; big++) {
		ui_init(&s_radio, big);
		ui_update(&s_model);
		for (int i = 0; i < 4; i++)
			pages(argv[1], big, i / 2, i % 2);
	}
	return 0;
}
