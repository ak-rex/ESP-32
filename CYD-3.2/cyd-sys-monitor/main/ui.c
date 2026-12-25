#include <math.h>
#include <stdio.h>
#include <string.h>
#include "about.h"
#include "calib.h"
#include "gfx.h"
#include "ui.h"

#define SECONDS 60
#define SIZES 3
#define GRIDS 5
#define CURVE_STEPS 8
#define MIN_FLOW 10240.0
#define CPUS_IN_DETAIL 12

#define BACK s_look->back
#define TEXT s_look->text
#define FAINT s_look->faint
#define GRID s_look->grid
#define SELECTED s_look->selected
#define RED RGB(0xE0, 0x1B, 0x24)
#define GREEN RGB(0x33, 0xD1, 0x7A)
#define BLUE RGB(0x35, 0x84, 0xE4)
#define ORANGE RGB(0xE6, 0x61, 0x00)
#define WHITE RGB(0xFF, 0xFF, 0xFF)

enum {
	TAB_RESOURCES,
	TAB_PROCESSES,
	TAB_FILES,
	TABS,
};

enum {
	SEC_CPU,
	SEC_MEM,
	SEC_NET,
	SEC_DISK,
	SECTIONS,
};

typedef enum {
	BARE,
	NAMED,
	LARGE,
} style_t;

typedef struct {
	int most;
	int cols;
	int rows;
	int wide;
	int line;
	style_t style;
} grid_t;

typedef struct {
	int y;
	bool big;
	rect_t plot;
	int legend;
} place_t;

typedef struct {
	mask_t ring;
	mask_t dot;
	mask_t mem;
	mask_t swap;
	mask_t up;
	mask_t up_in;
	mask_t down;
	mask_t down_in;
} art_t;

typedef struct {
	int w;
	int h;
	int tabs;
	int tabs_touch;
	int top[SECTIONS + 1];
	int plot_w;
	int plot_h[SECTIONS];
	int big_w;
	int big_h[SECTIONS];
	grid_t cpu[2][GRIDS];
	bool cpu_fits[2];
	bool side;
	int mem_2;
	int flow_2;
	int flow_end[2];
	int name_w;
	int cpu_end;
	int id_end;
	int mem_end;
	int procs;
	int proc_h;
	int disk_h;
} layout_t;

typedef struct {
	const font_t *tiny;
	const font_t *text;
	const font_t *bold;
	const font_t *large;
	const font_t *title;
	const font_t *number;
} fonts_t;

typedef struct {
	uint16_t back;
	uint16_t text;
	uint16_t faint;
	uint16_t grid;
	uint16_t selected;
	uint16_t cpu8;
} look_t;

static const look_t s_dark = {
	.back = RGB(0x21, 0x21, 0x21),
	.text = RGB(0xEF, 0xEF, 0xEF),
	.faint = RGB(0xA5, 0xA5, 0xA5),
	.grid = RGB(0x4A, 0x4A, 0x4A),
	.selected = RGB(0x3A, 0x3A, 0x3A),
	.cpu8 = RGB(0xC0, 0x61, 0xCB),
};
static const look_t s_light = {
	.back = RGB(0xFF, 0xFF, 0xFF),
	.text = RGB(0x33, 0x33, 0x38),
	.faint = RGB(0x70, 0x70, 0x73),
	.grid = RGB(0xD6, 0xD7, 0xD6),
	.selected = RGB(0xE6, 0xE6, 0xE6),
	.cpu8 = RGB(0x61, 0x35, 0x83),
};
static const look_t *s_look = &s_dark;

static const layout_t s_layouts[SIZES][2] = {
	{
		{
			.w = 320,
			.h = 240,
			.tabs = 18,
			.tabs_touch = 27,
			.top = {18, 72, 128, 184, 240},
			.plot_w = 262,
			.plot_h = {19, 19, 19, 19},
			.big_w = 258,
			.big_h = {112, 100, 112, 112},
			.cpu = {
				{{8, 0, 2, 78, 11, NAMED}, {16, 0, 2, 39, 11, BARE}},
				{{8, 2, 0, 150, 17, LARGE}, {12, 0, 4, 102, 17, LARGE}, {16, 0, 4, 78, 16, NAMED}, {32, 0, 4, 39, 16, BARE}},
			},
			.mem_2 = 155,
			.flow_2 = 153,
			.flow_end = {162, 316},
			.name_w = 146,
			.cpu_end = 196,
			.id_end = 248,
			.mem_end = 310,
			.procs = 10,
			.proc_h = 20,
			.disk_h = 43,
		},
		{
			.w = 240,
			.h = 320,
			.tabs = 31,
			.tabs_touch = 36,
			.top = {31, 103, 175, 247, 320},
			.plot_w = 182,
			.plot_h = {25, 25, 25, 25},
			.big_w = 180,
			.big_h = {246, 170, 184, 184},
			.cpu = {
				{{9, 0, 3, 77, 11, NAMED}, {18, 0, 3, 38, 11, BARE}},
				{{4, 1, 0, 112, 17, LARGE}, {12, 2, 0, 112, 17, LARGE}, {18, 0, 6, 77, 16, NAMED}, {36, 0, 6, 38, 16, BARE}},
			},
			.cpu_fits = {false, true},
			.mem_2 = 116,
			.flow_2 = 116,
			.name_w = 131,
			.cpu_end = 174,
			.mem_end = 234,
			.procs = 10,
			.proc_h = 27,
			.disk_h = 57,
		},
	},
	{
		{
			.w = 480,
			.h = 320,
			.tabs = 24,
			.tabs_touch = 36,
			.top = {24, 97, 171, 245, 320},
			.plot_w = 402,
			.plot_h = {26, 26, 26, 26},
			.big_w = 396,
			.big_h = {149, 133, 149, 149},
			.cpu = {
				{{8, 0, 2, 117, 15, NAMED}, {16, 0, 2, 58, 15, BARE}},
				{{8, 2, 0, 225, 23, LARGE}, {12, 0, 4, 153, 23, LARGE}, {16, 0, 4, 117, 21, NAMED}, {32, 0, 4, 58, 21, BARE}},
			},
			.mem_2 = 233,
			.flow_2 = 230,
			.flow_end = {243, 474},
			.name_w = 225,
			.cpu_end = 294,
			.id_end = 372,
			.mem_end = 467,
			.procs = 10,
			.proc_h = 27,
			.disk_h = 57,
		},
		{
			.w = 320,
			.h = 480,
			.tabs = 41,
			.tabs_touch = 48,
			.top = {41, 151, 261, 370, 480},
			.plot_w = 242,
			.plot_h = {46, 46, 46, 46},
			.big_w = 240,
			.big_h = {383, 282, 302, 302},
			.cpu = {
				{{9, 0, 3, 103, 15, NAMED}, {18, 0, 3, 51, 15, BARE}},
				{{4, 1, 0, 149, 23, LARGE}, {12, 2, 0, 149, 23, LARGE}, {18, 0, 6, 103, 21, NAMED}, {36, 0, 6, 51, 21, BARE}},
			},
			.cpu_fits = {false, true},
			.mem_2 = 155,
			.flow_2 = 155,
			.name_w = 175,
			.cpu_end = 232,
			.mem_end = 312,
			.procs = 10,
			.proc_h = 41,
			.disk_h = 86,
		},
	},
	{
		{
			.w = 1024,
			.h = 600,
			.tabs = 40,
			.tabs_touch = 56,
			.top = {40, 202, 335, 467, 600},
			.plot_w = 900,
			.plot_h = {130, 57, 57, 57},
			.big_w = 896,
			.big_h = {476, 412, 412, 412},
			.cpu = {
				{{8, 0, 2, 246, 22, NAMED}, {18, 0, 3, 164, 22, NAMED}, {36, 0, 3, 82, 22, BARE}},
				{{16, 4, 0, 230, 34, LARGE}, {36, 6, 0, 150, 26, NAMED}},
			},
			.cpu_fits = {true, true},
			.side = true,
			.mem_2 = 500,
			.flow_2 = 500,
			.flow_end = {440, 940},
			.name_w = 480,
			.cpu_end = 640,
			.id_end = 810,
			.mem_end = 1004,
			.procs = 12,
			.proc_h = 43,
			.disk_h = 110,
		},
		{
			.w = 600,
			.h = 1024,
			.tabs = 62,
			.tabs_touch = 72,
			.top = {62, 302, 542, 782, 1024},
			.plot_w = 482,
			.plot_h = {208, 142, 142, 142},
			.big_w = 476,
			.big_h = {880, 700, 740, 740},
			.cpu = {
				{{9, 0, 3, 186, 22, NAMED}, {16, 0, 4, 143, 22, NAMED}, {32, 0, 4, 71, 22, BARE}},
				{{4, 1, 0, 280, 34, LARGE}, {16, 2, 0, 280, 34, LARGE}, {36, 3, 0, 186, 26, NAMED}},
			},
			.cpu_fits = {true, true},
			.mem_2 = 290,
			.flow_2 = 290,
			.name_w = 274,
			.cpu_end = 364,
			.id_end = 474,
			.mem_end = 586,
			.procs = 20,
			.proc_h = 46,
			.disk_h = 140,
		},
	},
};
static const layout_t *s_lay = &s_layouts[0][0];
static const int s_scales[SIZES] = {3, 4, 6};
static const float s_pens[SIZES] = {1.3f, 1.3f, 2};
static const fonts_t s_fonts[SIZES] = {
	{&font_9, &font_10, &font_10b, &font_12, &font_13b, &font_30b},
	{&font_12, &font_13, &font_13b, &font_16, &font_17b, &font_40b},
	{&font_18, &font_20, &font_20b, &font_24, &font_26b, &font_60b},
};
static const fonts_t *s_font = &s_fonts[0];
static int s_size;
static bool s_tall;

static uint16_t s_cpu_color[16] = {
	RGB(0xE0, 0x1B, 0x24), RGB(0xFF, 0x78, 0x00), RGB(0xF6, 0xD3, 0x2D), RGB(0x33, 0xD1, 0x7A),
	RGB(0x26, 0xA2, 0x69), RGB(0x62, 0xA0, 0xEA), RGB(0x1C, 0x71, 0xD8), RGB(0xC0, 0x61, 0xCB),
	RGB(0xF6, 0x61, 0x51), RGB(0xB5, 0x83, 0x5A), RGB(0x86, 0x5E, 0x3C), RGB(0x8F, 0xF0, 0xA4),
	RGB(0x1A, 0x5F, 0xB4), RGB(0xDC, 0x8A, 0xDD), RGB(0x98, 0x6A, 0x44), RGB(0x5E, 0x5C, 0x64),
};
static const uint16_t s_mem_color[2] = {RED, GREEN};
static const uint16_t s_flow_color[2] = {BLUE, ORANGE};
static const char *const s_tab_name[TABS] = {"Resources", "Processes", "File Systems"};

static int s_tab;
static int s_zoom = -1;
static int s_step = -1;
static bool s_again;
static const char *s_about;
static float s_ease_x[CURVE_STEPS + 1];
static float s_ease_y[CURVE_STEPS + 1];
static double s_net_max = MIN_FLOW;
static double s_disk_max = MIN_FLOW;
static mask_t s_tab_icon[TABS];
static mask_t s_fold;
static art_t s_art[2];
static int s_tab_x[TABS + 1];
static int s_cpus;
static const radio_t *s_radio;

static int dp(int v)
{
	return (v * s_scales[s_size] + 1) / 3;
}

static bool in_circle(float x, float y, const float *p)
{
	return hypotf(x - p[0], y - p[1]) <= p[2];
}

static bool in_ring(float x, float y, const float *p)
{
	float d = hypotf(x - p[0], y - p[1]);

	return d <= p[2] && d >= p[2] - p[3];
}

static bool in_pie(float x, float y, const float *p)
{
	float dx = x - p[0];
	float dy = p[0] - y;
	bool right = dx >= 0;
	bool before = dx * p[2] < dy * p[1];

	return dx * dx + dy * dy <= p[0] * p[0] && (p[3] > 0.5f ? right || before : right && before);
}

static bool in_up(float x, float y, const float *p)
{
	float w = p[0];
	float h = p[1];
	float side = fabsf(x - w / 2);

	if (y < 0 || y > h)
		return false;
	return y < h * 0.55f ? side <= y / (h * 0.55f) * w / 2 : side <= w * 0.26f;
}

static bool in_down(float x, float y, const float *p)
{
	return in_up(x, p[1] - y, p);
}

static bool deep(float x, float y, const float *p, inside_fn shape)
{
	for (int i = 0; i < 8; i++) {
		float a = i * (float)M_PI / 4;
		if (!shape(x + cosf(a) * p[2], y + sinf(a) * p[2], p))
			return false;
	}
	return true;
}

static bool in_up_core(float x, float y, const float *p)
{
	return deep(x, y, p, in_up);
}

static bool in_down_core(float x, float y, const float *p)
{
	return deep(x, y, p, in_down);
}

static bool in_fold(float x, float y, const float *p)
{
	return fabsf(x - p[0] / 2) <= p[0] / 2 * (1 - y / p[1]);
}

static bool in_play(float x, float y, const float *p)
{
	return fabsf(y - p[1] / 2) <= p[1] / 2 * (1 - x / p[0]);
}

static bool in_gauge(float x, float y, const float *p)
{
	float k = p[0] / 5.5f;
	float dx = x - p[0];
	float dy = y - p[0];
	float along = -(dx + dy) * 0.7071f;
	float across = fabsf(dx - dy) * 0.7071f;

	if (along > -0.6f * k && along < p[0] * 0.62f && across < 0.75f * k)
		return true;
	if (dy > p[0] * 0.45f && fabsf(dx) < dy)
		return false;
	return in_ring(x, y, (const float[]){p[0], p[0], p[0], 1.3f * k});
}

static bool in_drive(float x, float y, const float *p)
{
	float k = p[0] / 10;
	float w = p[0] / 2;
	float h = p[1] / 2;
	float qx = fabsf(x - w) - (w - 2 * k);
	float qy = fabsf(y - h) - (h - 2 * k);
	float d = hypotf(fmaxf(qx, 0), fmaxf(qy, 0)) + fminf(fmaxf(qx, qy), 0) - 2 * k;

	if (d <= 0 && d >= -1.2f * k)
		return true;
	return in_ring(x, y, (const float[]){w, h - 0.4f * k, 2.6f * k, 1.1f * k});
}

static void pie_set(mask_t *m, float part)
{
	float a = part * 2 * (float)M_PI;

	mask_set(m, in_pie, (const float[]){m->w / 2.0f, sinf(a), cosf(a), part});
}

static void art_make(art_t *a, int pie, int arrow, float line, float edge)
{
	float c = pie / 2.0f;

	mask_new(&a->ring, pie, pie, in_ring, (const float[]){c, c, c, line});
	mask_new(&a->dot, pie, pie, in_circle, (const float[]){c, c, c * 0.28f});
	mask_new(&a->mem, pie, pie, in_pie, (const float[]){c, 0, 1, 0});
	mask_new(&a->swap, pie, pie, in_pie, (const float[]){c, 0, 1, 0});
	const float p[] = {arrow, arrow, edge};
	mask_new(&a->up, arrow, arrow, in_up, p);
	mask_new(&a->up_in, arrow, arrow, in_up_core, p);
	mask_new(&a->down, arrow, arrow, in_down, p);
	mask_new(&a->down_in, arrow, arrow, in_down_core, p);
}

static int tab_width(int i)
{
	return s_tall ? s_lay->w / TABS : s_tab_icon[i].w + dp(4) + gfx_width(s_font->bold, s_tab_name[i]) + dp(18);
}

static void place_tabs(void)
{
	int gap = s_lay->w;

	for (int i = 0; i < TABS; i++)
		gap -= tab_width(i);
	gap /= TABS + 1;
	s_tab_x[0] = gap;
	for (int i = 0; i < TABS; i++)
		s_tab_x[i + 1] = s_tab_x[i] + tab_width(i) + gap;
}

void ui_init(const radio_t *radio, int wide)
{
	s_radio = radio;
	s_size = 0;
	while (s_size < SIZES - 1 && s_layouts[s_size][0].w < wide)
		s_size++;
	s_font = &s_fonts[s_size];
	s_lay = &s_layouts[s_size][s_tall];
	gfx_pen(s_pens[s_size]);
	float line = s_scales[s_size] / 3.0f;
	for (int i = 0; i <= CURVE_STEPS; i++) {
		float t = (float)i / CURVE_STEPS;
		s_ease_x[i] = 1.5f * t - 1.5f * t * t + t * t * t;
		s_ease_y[i] = 3 * t * t - 2 * t * t * t;
	}

	mask_new(&s_tab_icon[TAB_RESOURCES], dp(11), dp(11), in_gauge, (const float[]){dp(11) / 2.0f});
	mask_new(&s_tab_icon[TAB_PROCESSES], dp(8), dp(9), in_play, (const float[]){dp(8), dp(9)});
	mask_new(&s_tab_icon[TAB_FILES], dp(10), dp(11), in_drive, (const float[]){dp(10), dp(11)});
	mask_new(&s_fold, dp(8), dp(5), in_fold, (const float[]){dp(8), dp(5)});
	art_make(&s_art[0], dp(19), dp(16), line, line);
	art_make(&s_art[1], dp(30), dp(26), line, 1.4f * line);
	place_tabs();
}

static double nice_max(const model_t *m, int series)
{
	double v = 0;
	double unit = 1;

	for (int i = 0; i < m->samples && i <= SECONDS + 1; i++)
		for (int k = 0; k < 2; k++)
			v = fmax(v, model_at(m, series + k, i));
	v = fmax(v * 1.05, MIN_FLOW);
	while (v >= unit * 1024)
		unit *= 1024;
	double c = ceil(v / unit);
	double p = pow(10, floor(log10(c)));
	c = ceil(c / p) * p;
	return c >= 1000 ? unit * 1024 : c * unit;
}

void ui_update(const model_t *m)
{
	float mem = m->mem_total ? fminf((float)m->mem_used / m->mem_total, 1) : 0;
	float swap = m->swap_total ? fminf((float)m->swap_used / m->swap_total, 1) : 0;

	s_cpus = m->cpus;
	s_net_max = nice_max(m, SERIES_RX);
	s_disk_max = nice_max(m, SERIES_READ);
	for (int i = 0; i < 2; i++) {
		pie_set(&s_art[i].mem, mem);
		pie_set(&s_art[i].swap, swap);
	}
}

static void size_text(char *out, size_t n, double v, bool binary, const char *tail)
{
	static const char *const unit[2][5] = {
		{"kB", "MB", "GB", "TB", "PB"},
		{"KiB", "MiB", "GiB", "TiB", "PiB"},
	};
	double base = binary ? 1024 : 1000;
	int i = -1;

	if (v < base) {
		snprintf(out, n, "%.0f bytes%s", v, tail);
		return;
	}
	while (v >= base && i < 4) {
		v /= base;
		i++;
	}
	snprintf(out, n, "%.*f %s%s", v < 99.95, v, unit[binary][i], tail);
}

static const grid_t *cpu_grid(bool big, int cpus)
{
	const grid_t *g = s_lay->cpu[big];

	while (g->most && g->most < cpus)
		g++;
	return g;
}

static int cpu_rows(const grid_t *g, int cpus)
{
	return g->rows ? g->rows : g->cols ? (cpus + g->cols - 1) / g->cols : 0;
}

static place_t place(int sec)
{
	place_t p;

	p.big = s_zoom >= 0;
	if (p.big) {
		p.y = s_lay->tabs + dp(3);
		p.plot = (rect_t){dp(10), p.y + dp(18), s_lay->big_w, s_lay->big_h[sec]};
	} else {
		p.y = s_lay->top[sec];
		p.plot = (rect_t){dp(8), p.y + dp(11), s_lay->plot_w, s_lay->plot_h[sec]};
	}
	if (sec == SEC_CPU && s_lay->cpu_fits[p.big]) {
		const grid_t *g = cpu_grid(p.big, s_cpus);
		p.plot.h -= cpu_rows(g, s_cpus) * g->line;
	}
	p.legend = p.plot.y + p.plot.h + dp(p.big ? 17 : 2);
	return p;
}

static void draw_tabs(void)
{
	for (int i = 0; i < TABS; i++) {
		const mask_t *icon = &s_tab_icon[i];
		int x = s_tab_x[i];
		int w = tab_width(i);
		if (i == s_tab)
			gfx_round(x + 2 * s_tall, 1, w - 4 * s_tall, s_lay->tabs - 3, dp(5), SELECTED);
		if (s_tall) {
			gfx_mask(x + (w - icon->w) / 2, dp(3) + (dp(11) - icon->h) / 2, icon, TEXT);
			gfx_text_center(x + w / 2, dp(16), s_font->bold, TEXT, s_tab_name[i]);
		} else {
			gfx_mask(x + dp(9), 1 + (s_lay->tabs - 3 - icon->h) / 2, icon, TEXT);
			gfx_text(x + dp(9) + icon->w + dp(4), dp(5), s_font->bold, TEXT, s_tab_name[i]);
		}
	}
}

static void draw_grid(const place_t *p)
{
	const rect_t *r = &p->plot;

	for (int i = 0; i <= 6; i++)
		gfx_fill(r->x + (r->w - 1) * i / 6, r->y, 1, r->h, GRID);
	for (int i = 0; i <= 2; i++)
		gfx_fill(r->x, r->y + (r->h - 1) * i / 2, r->w + dp(3), 1, GRID);
	if (!p->big)
		return;
	for (int i = 0; i < 6; i += 1 + s_tall) {
		char s[16];
		if (i == 0)
			snprintf(s, sizeof(s), "1 min");
		else
			snprintf(s, sizeof(s), "%d secs", 60 - i * 10);
		gfx_text(r->x + (r->w - 1) * i / 6, r->y + r->h + dp(3), s_font->tiny, TEXT, s);
	}
}

static void draw_axis(const place_t *p, const char *top, const char *mid, const char *low)
{
	int x = p->plot.x + p->plot.w + dp(5);
	int y = p->plot.y;
	int h = p->plot.h;

	gfx_text(x, y, s_font->tiny, TEXT, top);
	if (p->big)
		gfx_text(x, y + h / 2 - dp(3), s_font->tiny, TEXT, mid);
	gfx_text(x, y + h + 2 - s_font->tiny->height, s_font->tiny, TEXT, low);
}

static void draw_curve(const model_t *m, const rect_t *r, int series, uint16_t c, float max, float phase)
{
	float step = (r->w - 1) / (float)SECONDS;
	float low = r->y + r->h - 0.5f;
	float scale = (r->h - 1) / max;
	float x = r->x + r->w - 0.5f + (1 - phase) * step;
	float y = low - fminf(model_at(m, series, 0), max) * scale;

	for (int i = 1; i < m->samples && x > r->x; i++) {
		float to = low - fminf(model_at(m, series, i), max) * scale;
		float rise = fabsf(to - y);
		int skip = rise < 1 ? CURVE_STEPS : rise < 6 ? CURVE_STEPS / 4 : 1;
		float px = x;
		float py = y;
		if (gfx_visible((int)(x - step) - 2, (int)fminf(y, to) - 2, (int)step + 5, (int)rise + 5)) {
			for (int k = skip; k <= CURVE_STEPS; k += skip) {
				float qx = x - step * s_ease_x[k];
				float qy = y + (to - y) * s_ease_y[k];
				gfx_line(px, py, qx, qy);
				px = qx;
				py = qy;
			}
		}
		x -= step;
		y = to;
	}
	gfx_ink(r->x, r->y, r->w, r->h, c);
}

static void swatch(int x, int y, int w, int h, uint16_t c)
{
	gfx_fill(x, y, w, h, gfx_darker(c));
	gfx_fill(x + 1, y + 1, w - 2, h - 2, c);
}

static void percent_text(char *out, size_t n, float v)
{
	snprintf(out, n, "%.*f%%", v < 99.95f, v);
}

static void draw_cpu_summary(const model_t *m, const place_t *p)
{
	const font_t *f = p->big ? s_font->large : s_font->text;
	float sum = 0;
	float peak = 0;
	int top = 0;
	char a[12];
	char s[48];

	for (int i = 0; i < m->cpus; i++) {
		sum += m->cpu[i];
		if (m->cpu[i] > peak) {
			peak = m->cpu[i];
			top = i;
		}
	}
	percent_text(a, sizeof(a), sum / m->cpus);
	snprintf(s, sizeof(s), "%d CPUs, average %s", m->cpus, a);
	gfx_text(p->plot.x, p->legend, f, TEXT, s);
	percent_text(a, sizeof(a), peak);
	snprintf(s, sizeof(s), "Busiest is CPU%d at %s", top + 1, a);
	gfx_text(p->plot.x, p->legend + dp(p->big ? 17 : 11), f, TEXT, s);
}

static void draw_cpu_legend(const model_t *m, const place_t *p)
{
	int n = m->cpus;
	const grid_t *g = cpu_grid(p->big, n);
	const font_t *f = g->style == LARGE ? s_font->large : s_font->text;
	bool detail = g->style == LARGE || (g->style == NAMED && n <= CPUS_IN_DETAIL);
	int rows = cpu_rows(g, n);

	if (!n)
		return;
	if (!g->most) {
		draw_cpu_summary(m, p);
		return;
	}
	for (int i = 0; i < n; i++) {
		int x = p->plot.x + i / rows * g->wide;
		int y = p->legend + i % rows * g->line;
		int h = f->height - 2;
		int w = detail ? h + dp(3) : h - 1;
		char s[16];
		swatch(x, y, w, h, s_cpu_color[i % 16]);
		x += w + dp(g->style == BARE ? 2 : 4);
		if (g->style != BARE) {
			snprintf(s, sizeof(s), "CPU%d", i + 1);
			gfx_text(x, y, f, TEXT, s);
			x += gfx_width(f, n > 9 ? "CPU10" : "CPU8") + dp(g->style == LARGE ? 8 : 4);
		}
		if (detail)
			percent_text(s, sizeof(s), m->cpu[i]);
		else
			snprintf(s, sizeof(s), "%.0f%%", m->cpu[i]);
		gfx_text(x, y, f, TEXT, s);
	}
}

static void draw_pie(int x, int y, const art_t *a, const mask_t *slice, uint16_t c)
{
	gfx_mask(x, y, &a->ring, GRID);
	gfx_mask(x, y, slice, c);
	gfx_mask(x, y, &a->dot, c);
}

static void draw_used(int x, int y, int line, const font_t *f, uint64_t used, uint64_t total, bool split)
{
	char a[20];
	char b[24];
	char part[12];
	char s[64];

	size_text(a, sizeof(a), used, false, "");
	size_text(b, sizeof(b), total, false, "");
	percent_text(part, sizeof(part), total ? 100.0f * used / total : 0);
	int n = snprintf(s, sizeof(s), "%s (%s)", a, part);
	if (split) {
		gfx_text(x, y, f, TEXT, s);
		snprintf(s, sizeof(s), "of %s", b);
		gfx_text(x, y + line, f, TEXT, s);
		return;
	}
	snprintf(s + n, sizeof(s) - n, " of %s", b);
	gfx_text(x, y, f, TEXT, s);
}

static void cache_text(char *out, size_t n, const model_t *m)
{
	char size[20];

	size_text(size, sizeof(size), m->mem_cache, false, "");
	snprintf(out, n, "Cache %s", size);
}

static void draw_mem_legend(const model_t *m, const place_t *p)
{
	const art_t *a = &s_art[p->big];
	const font_t *f = p->big ? s_font->large : s_font->text;
	bool narrow = s_tall && !p->big;
	bool stacked = p->big && !s_lay->side;
	int line = dp(p->big ? 14 : 11);
	int drop = p->big ? -1 : dp(narrow ? 7 : 2);
	int x = p->plot.x + dp(4);
	int y = p->legend;
	int tx = x + a->ring.w + dp(6);
	char s[32];

	cache_text(s, sizeof(s), m);
	if (stacked)
		gfx_text(tx, y + 2 * line, f, TEXT, s);
	else if (!narrow)
		gfx_text(tx + dp(p->big ? 58 : 48), y, f, FAINT, s);
	draw_pie(x, y + (stacked ? dp(6) : drop), a, &a->mem, RED);
	gfx_text(tx, y, f, TEXT, "Memory");
	draw_used(tx, y + line, line, f, m->mem_used, m->mem_total, narrow);

	if (stacked) {
		y += 3 * line + dp(7);
	} else {
		x += s_lay->mem_2;
		tx += s_lay->mem_2;
	}
	draw_pie(x, y + drop, a, &a->swap, GREEN);
	gfx_text(tx, y, f, TEXT, "Swap");
	if (m->swap_total)
		draw_used(tx, y + line, line, f, m->swap_used, m->swap_total, narrow);
	else
		gfx_text(tx, y + line, f, TEXT, "not available");
}

static void draw_flow(int x, int y, int right, const place_t *p, bool up, uint16_t c, const char *now, uint64_t rate, const char *all, uint64_t total)
{
	const art_t *a = &s_art[p->big];
	const font_t *f = p->big ? s_font->large : s_font->text;
	bool narrow = s_tall && !p->big;
	int line = dp(p->big ? 15 : 11);
	int drop = dp(narrow ? 8 : 2);
	int tx = x + a->up.w + dp(6);
	char s[24];

	gfx_mask(x, y + drop, up ? &a->up : &a->down, gfx_darker(c));
	gfx_mask(x, y + drop, up ? &a->up_in : &a->down_in, c);
	gfx_text(tx, y, f, TEXT, now);
	size_text(s, sizeof(s), rate, true, "/s");
	if (narrow) {
		gfx_text(tx, y + line, f, TEXT, s);
		size_text(s, sizeof(s), total, true, "");
		gfx_text(tx, y + 2 * line, f, TEXT, "Total ");
		gfx_text(tx + gfx_width(f, "Total "), y + 2 * line, f, TEXT, s);
		return;
	}
	gfx_text_right(right, y, f, TEXT, s);
	gfx_text(tx, y + line, f, TEXT, all);
	size_text(s, sizeof(s), total, true, "");
	gfx_text_right(right, y + line, f, TEXT, s);
}

static void draw_section(const model_t *m, int sec, float phase)
{
	static const char *const title[SECTIONS] = {"CPU", "Memory and Swap", "Network", "Disk"};
	place_t p = place(sec);
	const font_t *f = p.big ? s_font->title : s_font->bold;
	const uint16_t *color = s_flow_color;
	int first = SERIES_RX;
	int count = 2;
	float max = 100;
	char top[24] = "100 %";
	char mid[24] = "50 %";
	const char *low = "0 %";

	if (!gfx_visible(0, p.y, s_lay->w, (p.big ? s_lay->h : s_lay->top[sec + 1]) - p.y))
		return;
	if (sec == SEC_CPU) {
		first = SERIES_CPU;
		count = m->cpus;
	} else if (sec == SEC_MEM) {
		first = SERIES_MEM;
		color = s_mem_color;
	} else {
		max = sec == SEC_NET ? s_net_max : s_disk_max;
		first = sec == SEC_NET ? SERIES_RX : SERIES_READ;
		size_text(top, sizeof(top), max, true, "/s");
		size_text(mid, sizeof(mid), max / 2, true, "/s");
		low = "0 bytes/s";
	}

	gfx_mask(dp(p.big ? 10 : 5), p.y + dp(p.big ? 5 : 2), &s_fold, FAINT);
	gfx_text(dp(p.big ? 23 : 17), p.y + p.big, f, TEXT, title[sec]);
	if (sec == SEC_MEM && s_tall && !p.big && gfx_visible(0, p.y, s_lay->w, f->height)) {
		char s[32];
		cache_text(s, sizeof(s), m);
		gfx_text_right(s_lay->w - dp(4), p.y, s_font->text, FAINT, s);
	}
	draw_grid(&p);
	draw_axis(&p, top, mid, low);
	if (gfx_visible(p.plot.x, p.plot.y, p.plot.w, p.plot.h))
		for (int i = 0; i < count; i++)
			draw_curve(m, &p.plot, first + i, sec == SEC_CPU ? s_cpu_color[i % 16] : color[i], max, phase);
	if (!gfx_visible(0, p.legend, s_lay->w, s_lay->h))
		return;

	if (sec == SEC_CPU) {
		draw_cpu_legend(m, &p);
		return;
	}
	if (sec == SEC_MEM) {
		draw_mem_legend(m, &p);
		return;
	}
	bool net = sec == SEC_NET;
	const flow_t *flow = net ? &m->net : &m->disk;
	bool side = !p.big || s_lay->side;
	int x = p.plot.x + dp(6);
	int x2 = side ? x + s_lay->flow_2 : x;
	int y2 = side ? p.legend : p.legend + dp(33);
	int right = side ? s_lay->flow_end[0] : x + dp(200);
	int right2 = side ? s_lay->flow_end[1] : right;
	draw_flow(x, p.legend, right, &p, !net, BLUE, net ? "Receiving" : "Reading", flow->in,
		net ? "Total Received" : "Total Read", flow->in_total);
	draw_flow(x2, y2, right2, &p, net, ORANGE, net ? "Sending" : "Writing", flow->out,
		net ? "Total Sent" : "Total Written", flow->out_total);
}

static void fit_text(int x, int y, int max, const font_t *f, const char *s, bool keep_end)
{
	char t[40];
	int n = snprintf(t, sizeof(t), "%s", s);
	int dots = gfx_width(f, "...");

	if (gfx_width(f, s) <= max) {
		gfx_text(x, y, f, TEXT, s);
		return;
	}
	if (keep_end) {
		while (*s && gfx_width(f, s) + dots > max)
			s++;
		gfx_text(x, y, f, TEXT, "...");
		gfx_text(x + dots, y, f, TEXT, s);
		return;
	}
	while (n > 1 && gfx_width(f, t) + dots > max)
		t[--n] = 0;
	gfx_text(x, y, f, TEXT, t);
	gfx_text(x + gfx_width(f, t), y, f, TEXT, "...");
}

static void draw_processes(const model_t *m)
{
	bool two = !s_lay->id_end;
	int x = dp(10);
	int y = s_lay->tabs + dp(3);
	int drop = dp(two ? 7 : 4);
	int spare = (s_lay->proc_h - dp(two ? 27 : 20)) / 2;
	char s[24];

	gfx_text(x, y, s_font->bold, TEXT, "Process Name");
	gfx_text_right(s_lay->cpu_end, y, s_font->bold, TEXT, "% CPU");
	if (!two)
		gfx_text_right(s_lay->id_end, y, s_font->bold, TEXT, "ID");
	gfx_text_right(s_lay->mem_end, y, s_font->bold, TEXT, "Memory");
	y += dp(14);
	for (int i = 0; i < m->nprocs && i < s_lay->procs; i++) {
		const proc_t *p = &m->procs[i];
		int at = y + spare;
		gfx_fill(0, y, s_lay->w, 1, SELECTED);
		fit_text(x, at + dp(two ? 3 : 4), s_lay->name_w, s_font->large, p->name, false);
		snprintf(s, sizeof(s), "%.1f", p->cpu);
		gfx_text_right(s_lay->cpu_end, at + drop, s_font->large, TEXT, s);
		size_text(s, sizeof(s), p->mem, false, "");
		gfx_text_right(s_lay->mem_end, at + drop, s_font->large, TEXT, s);
		snprintf(s, sizeof(s), "%s%d", two ? "ID " : "", p->pid);
		if (two)
			gfx_text(x, at + dp(16), s_font->tiny, FAINT, s);
		else
			gfx_text_right(s_lay->id_end, at + dp(4), s_font->large, TEXT, s);
		y += s_lay->proc_h;
	}
}

static void draw_files(const model_t *m)
{
	int x = dp(10);
	int y = s_lay->tabs + dp(4);
	int wide = s_lay->w - 2 * x;
	int right = s_lay->w - x;
	char a[24];
	char b[24];
	char s[64];

	for (int i = 0; i < m->ndisks; i++) {
		const disk_t *d = &m->disks[i];
		float part = d->total ? (float)d->used / d->total : 0;
		int full = (int)fmaxf(wide * part + 0.5f, dp(7));
		size_text(a, sizeof(a), d->used, false, "");
		size_text(b, sizeof(b), d->total, false, "");
		snprintf(s, sizeof(s), "%s (%.0f%%) of %s", a, part * 100, b);
		int room = s_tall ? wide : wide - dp(10) - gfx_width(s_font->large, s);
		if (s_tall)
			gfx_text(x, y + dp(26), s_font->text, TEXT, s);
		else
			gfx_text_right(right, y, s_font->large, TEXT, s);
		fit_text(x, y - 1, room, s_font->title, d->mount, true);
		gfx_round(x, y + dp(16), wide, dp(7), dp(3), GRID);
		if (d->used)
			gfx_round(x, y + dp(16), full, dp(7), dp(3), part > 0.9f ? RED : BLUE);
		size_text(a, sizeof(a), d->avail, false, " free");
		gfx_text_right(right, y + dp(26), s_font->text, FAINT, a);
		snprintf(s, sizeof(s), "%s, %s", d->dev, d->type);
		gfx_text(x, y + dp(s_tall ? 37 : 26), s_font->text, FAINT, s);
		y += s_lay->disk_h;
	}
}

static int buttons(button_t *out, bool linked)
{
	if (s_radio->state == RADIO_NUMBER) {
		out[0] = BUTTON_NO;
		out[1] = BUTTON_YES;
		return 2;
	}
	out[0] = s_radio->state >= RADIO_PAIRING ? BUTTON_CANCEL : BUTTON_PAIR;
	return s_radio->state >= RADIO_PAIRING || (s_radio->state != RADIO_OFF && !linked);
}

static rect_t button_place(int i, int n)
{
	int w = dp(n > 1 ? 88 : 156);
	int gap = dp(16);

	return (rect_t){(s_lay->w - n * w - (n - 1) * gap) / 2 + i * (w + gap), s_lay->h / 2 + dp(30), w, dp(36)};
}

static void draw_buttons(void)
{
	button_t b[2];
	int n = buttons(b, false);

	for (int i = 0; i < n; i++) {
		rect_t r = button_place(i, n);
		bool yes = b[i] == BUTTON_YES;
		const char *name = yes ? "Yes" : b[i] == BUTTON_NO ? "No" : b[i] == BUTTON_CANCEL ? "Cancel" :
			s_radio->state <= RADIO_ALONE ? "Pair with Bluetooth" : "Pair another PC";
		gfx_round(r.x, r.y, r.w, r.h, dp(8), yes ? BLUE : SELECTED);
		gfx_text_center(r.x + r.w / 2, r.y + (r.h - s_font->title->height) / 2, s_font->title, yes ? WHITE : TEXT, name);
	}
}

static void draw_waiting(void)
{
	static const char *const why[RADIO_PAIRING] = {
		[RADIO_BROKEN] = "The Bluetooth chip isn't answering",
		[RADIO_ALONE] = "cyd-sys-monitor isn't sending yet",
		[RADIO_LOOKING] = "Connecting over Bluetooth",
		[RADIO_UNANSWERED] = "It isn't answering",
		[RADIO_REFUSED] = "cyd-sys-monitor isn't running there",
		[RADIO_OPEN] = "Connected over Bluetooth",
	};
	int x = s_lay->w / 2;
	int y = s_lay->h / 2;
	int off = s_radio->state == RADIO_OFF ? dp(32) : 0;
	char s[48];

	gfx_text_center(x, y - dp(44) + off, s_font->title, TEXT, "Waiting for the PC");
	if (s_radio->state > RADIO_ALONE) {
		snprintf(s, sizeof(s), "Paired with %s", s_radio->pc);
		int w = gfx_width(s_font->large, s);
		int max = s_lay->w - dp(16);
		fit_text(x - (w < max ? w : max) / 2, y - dp(23), max, s_font->large, s, false);
		y += dp(17);
	}
	gfx_text_center(x, y - dp(24) + off, s_font->large, FAINT, why[off ? RADIO_ALONE : s_radio->state]);
	draw_buttons();
}

static void draw_pairing(void)
{
	int x = s_lay->w / 2;
	int y = s_lay->h / 2;
	char s[48];

	if (s_radio->state == RADIO_PAIRING) {
		snprintf(s, sizeof(s), "search and pick %s", s_radio->name);
		gfx_text_center(x, y - dp(48), s_font->title, TEXT, s_radio->again ? "That didn't work, one more time" : "Pair with Bluetooth");
		gfx_text_center(x, y - dp(24), s_font->large, TEXT, "In the PC's Bluetooth settings,");
		gfx_text_center(x, y - dp(7), s_font->large, TEXT, s);
	} else {
		snprintf(s, sizeof(s), "%06u", (unsigned)(s_radio->number % 1000000));
		gfx_text_center(x, y - dp(54), s_font->title, TEXT, s_radio->state == RADIO_NUMBER ? "Does the PC show this number?" : "Now confirm it on the PC");
		gfx_text_center(x, y - dp(24), s_font->number, TEXT, s);
	}
	draw_buttons();
}

static void draw_setup(void)
{
	int mid = s_lay->w / 2;
	int top = s_lay->h / 2 - dp(28);
	int arm = dp(12);
	int dot = dp(3);
	char s[24];
	int x;
	int y;

	calib_target(s_step, s_lay->w, s_lay->h, &x, &y);
	gfx_fill(x - arm, y, 2 * arm + 1, 1, TEXT);
	gfx_fill(x, y - arm, 1, 2 * arm + 1, TEXT);
	gfx_round(x - dot, y - dot, 2 * dot + 1, 2 * dot + 1, dot, RED);
	gfx_text_center(mid, top, s_font->title, TEXT, s_again ? "That didn't line up, one more time" : "Touch setup");
	gfx_text_center(mid, top + dp(22), s_font->large, TEXT, "Press the middle of the cross");
	snprintf(s, sizeof(s), "%d of %d", s_step + 1, CALIB_POINTS);
	gfx_text_center(mid, top + dp(42), s_font->large, FAINT, s);
}

void ui_light_mode(bool on)
{
	s_look = on ? &s_light : &s_dark;
	s_cpu_color[7] = s_look->cpu8;
}

void ui_portrait(bool on)
{
	s_tall = on;
	s_lay = &s_layouts[s_size][on];
	place_tabs();
}

rect_t ui_screen(void)
{
	return (rect_t){0, 0, s_lay->w, s_lay->h};
}

int ui_long(void)
{
	return s_layouts[s_size][0].w;
}

int ui_short(void)
{
	return s_layouts[s_size][0].h;
}

void ui_setup(int step, bool again)
{
	s_step = step;
	s_again = again;
}

void ui_about(const char *app)
{
	s_about = app;
}

void ui_draw(const model_t *m, float phase, bool linked)
{
	gfx_fill(0, 0, s_lay->w, s_lay->h, BACK);
	if (s_step >= 0) {
		draw_setup();
		return;
	}
	if (s_radio->state >= RADIO_PAIRING) {
		draw_pairing();
		return;
	}
	if (s_about) {
		about_draw(s_lay->w, s_lay->h, s_about, "tap anywhere to go back");
		return;
	}
	if (gfx_visible(0, 0, s_lay->w, s_lay->tabs))
		draw_tabs();
	if (!linked)
		draw_waiting();
	else if (s_tab == TAB_PROCESSES)
		draw_processes(m);
	else if (s_tab == TAB_FILES)
		draw_files(m);
	else
		for (int i = 0; i < SECTIONS; i++)
			if (s_zoom < 0 || s_zoom == i)
				draw_section(m, i, phase);
}

int ui_plots(rect_t *out)
{
	int n = 0;

	if (s_tab != TAB_RESOURCES || s_step >= 0 || s_radio->state >= RADIO_PAIRING || s_about)
		return 0;
	for (int i = 0; i < SECTIONS; i++)
		if (s_zoom < 0 || s_zoom == i)
			out[n++] = place(i).plot;
	return n;
}

button_t ui_button(int x, int y, bool linked)
{
	button_t b[2];
	int n = buttons(b, linked);

	for (int i = 0; i < n; i++) {
		rect_t r = button_place(i, n);
		int edge = dp(6);
		if (x >= r.x - edge && x < r.x + r.w + edge && y >= r.y - edge && y < r.y + r.h + edge)
			return b[i];
	}
	return BUTTON_NONE;
}

bool ui_go(int tab)
{
	if (tab < 0 || tab >= TABS || (tab == s_tab && s_zoom < 0))
		return false;
	s_tab = tab;
	s_zoom = -1;
	return true;
}

bool ui_tap(int x, int y)
{
	if (y < s_lay->tabs_touch) {
		int t = 0;
		while (t < TABS - 1 && x >= s_tab_x[t + 1])
			t++;
		return ui_go(t);
	}
	if (s_tab != TAB_RESOURCES)
		return false;
	if (s_zoom >= 0) {
		s_zoom = -1;
		return true;
	}
	s_zoom = 0;
	while (s_zoom < SECTIONS - 1 && y >= s_lay->top[s_zoom + 1])
		s_zoom++;
	return true;
}

int ui_tab(void)
{
	return s_tab;
}

int ui_procs(void)
{
	return s_lay->procs;
}
