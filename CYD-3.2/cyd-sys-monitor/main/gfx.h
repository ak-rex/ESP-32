#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define RGB(r, g, b) ((uint16_t)(((((r) * 31 + 127) / 255) << 11) | ((((g) * 63 + 127) / 255) << 5) | (((b) * 31 + 127) / 255)))

typedef struct {
	int x;
	int y;
	int w;
	int h;
} rect_t;

typedef struct {
	uint16_t at;
	uint8_t w;
	uint8_t h;
	int8_t x;
	int8_t y;
	uint8_t adv;
} glyph_t;

typedef struct {
	const glyph_t *glyph;
	const uint8_t *bits;
	uint8_t height;
} font_t;

typedef struct {
	int w;
	int h;
	uint8_t *a;
} mask_t;

typedef struct {
	int w;
	int h;
	const uint16_t *color;
	const uint8_t *alpha;
	const uint8_t *px;
} image_t;

typedef bool (*inside_fn)(float x, float y, const float *p);

extern const font_t font_9;
extern const font_t font_10;
extern const font_t font_12;
extern const font_t font_13;
extern const font_t font_16;
extern const font_t font_18;
extern const font_t font_20;
extern const font_t font_24;
extern const font_t font_10b;
extern const font_t font_13b;
extern const font_t font_17b;
extern const font_t font_20b;
extern const font_t font_26b;
extern const font_t font_30b;
extern const font_t font_40b;
extern const font_t font_60b;
extern const font_t montserrat_12;
extern const font_t montserrat_14;
extern const font_t montserrat_20;
extern const image_t ak_rex_logo;

void gfx_init(size_t pixels);
void gfx_pen(float width);
void gfx_target(uint16_t *px, int x, int y, int w, int h);
bool gfx_visible(int x, int y, int w, int h);
uint16_t gfx_darker(uint16_t c);
void gfx_fill(int x, int y, int w, int h, uint16_t c);
void gfx_round(int x, int y, int w, int h, int r, uint16_t c);
void gfx_line(float x0, float y0, float x1, float y1);
void gfx_ink(int x, int y, int w, int h, uint16_t c);
void gfx_mask(int x, int y, const mask_t *m, uint16_t c);
void gfx_image(int x, int y, int w, int h, const image_t *m);
int gfx_width(const font_t *f, const char *s);
void gfx_text(int x, int y, const font_t *f, uint16_t c, const char *s);
void gfx_text_right(int x, int y, const font_t *f, uint16_t c, const char *s);
void gfx_text_center(int x, int y, const font_t *f, uint16_t c, const char *s);

void mask_new(mask_t *m, int w, int h, inside_fn inside, const float *p);
void mask_set(mask_t *m, inside_fn inside, const float *p);
