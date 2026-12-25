#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include "gfx.h"

#define FULL 32
#define FIRST_CHAR 32
#define LAST_CHAR 126
#define FADE_STEPS 64

static uint16_t *s_px;
static int s_x0;
static int s_y0;
static int s_x1;
static int s_y1;
static uint8_t *s_ink;
static int s_ink_x0 = INT_MAX;
static int s_ink_y0 = INT_MAX;
static int s_ink_x1 = INT_MIN;
static int s_ink_y1 = INT_MIN;
static uint8_t s_fade[FADE_STEPS];
static float s_reach;

void gfx_init(size_t pixels)
{
	s_ink = calloc(pixels, 1);
	if (!s_ink)
		abort();
}

void gfx_pen(float width)
{
	s_reach = width / 2 + 0.5f;
	for (int i = 0; i < FADE_STEPS; i++) {
		float a = s_reach - sqrtf((i + 0.5f) / FADE_STEPS) * s_reach;
		s_fade[i] = a >= 1 ? FULL : (uint8_t)(a * FULL + 0.5f);
	}
}

void gfx_target(uint16_t *px, int x, int y, int w, int h)
{
	s_px = px;
	s_x0 = x;
	s_y0 = y;
	s_x1 = x + w;
	s_y1 = y + h;
}

bool gfx_visible(int x, int y, int w, int h)
{
	return x < s_x1 && y < s_y1 && x + w > s_x0 && y + h > s_y0;
}

static inline uint16_t *at(int x, int y)
{
	return s_px + (y - s_y0) * (s_x1 - s_x0) + (x - s_x0);
}

static inline uint16_t mix(uint16_t back, uint16_t c, uint32_t a)
{
	uint32_t b = (back | (uint32_t)back << 16) & 0x07E0F81F;
	uint32_t f = (c | (uint32_t)c << 16) & 0x07E0F81F;

	b = (b + (((f - b) * a) >> 5)) & 0x07E0F81F;
	return b | b >> 16;
}

static void blend(int x, int y, uint16_t c, int a)
{
	if (a <= 0 || x < s_x0 || x >= s_x1 || y < s_y0 || y >= s_y1)
		return;
	uint16_t *p = at(x, y);
	*p = a >= FULL ? c : mix(*p, c, a);
}

uint16_t gfx_darker(uint16_t c)
{
	return mix(0, c, 15);
}

void gfx_fill(int x, int y, int w, int h, uint16_t c)
{
	int x1 = x + w < s_x1 ? x + w : s_x1;
	int y1 = y + h < s_y1 ? y + h : s_y1;

	if (x < s_x0)
		x = s_x0;
	if (y < s_y0)
		y = s_y0;
	if (x >= x1)
		return;
	for (; y < y1; y++) {
		uint16_t *p = at(x, y);
		for (int i = x; i < x1; i++)
			*p++ = c;
	}
}

void gfx_round(int x, int y, int w, int h, int r, uint16_t c)
{
	if (!gfx_visible(x, y, w, h))
		return;
	gfx_fill(x + r, y, w - 2 * r, h, c);
	gfx_fill(x, y + r, r, h - 2 * r, c);
	gfx_fill(x + w - r, y + r, r, h - 2 * r, c);
	for (int j = 0; j < r; j++) {
		for (int i = 0; i < r; i++) {
			float d = hypotf(r - i - 0.5f, r - j - 0.5f) - r;
			int a = (int)((0.5f - d) * FULL);
			blend(x + i, y + j, c, a);
			blend(x + w - 1 - i, y + j, c, a);
			blend(x + i, y + h - 1 - j, c, a);
			blend(x + w - 1 - i, y + h - 1 - j, c, a);
		}
	}
}

void gfx_line(float x0, float y0, float x1, float y1)
{
	float reach = s_reach;
	float steps = FADE_STEPS / (reach * reach);
	int left = (int)floorf(fminf(x0, x1) - reach);
	int right = (int)ceilf(fmaxf(x0, x1) + reach);
	int top = (int)floorf(fminf(y0, y1) - reach);
	int bottom = (int)ceilf(fmaxf(y0, y1) + reach);
	float dx = x1 - x0;
	float dy = y1 - y0;
	float len = dx * dx + dy * dy;
	float inv = len > 0 ? 1 / len : 0;

	if (left < s_x0)
		left = s_x0;
	if (right > s_x1)
		right = s_x1;
	if (top < s_y0)
		top = s_y0;
	if (bottom > s_y1)
		bottom = s_y1;
	if (left >= right || top >= bottom)
		return;
	if (left < s_ink_x0)
		s_ink_x0 = left;
	if (right > s_ink_x1)
		s_ink_x1 = right;
	if (top < s_ink_y0)
		s_ink_y0 = top;
	if (bottom > s_ink_y1)
		s_ink_y1 = bottom;

	for (int y = top; y < bottom; y++) {
		uint8_t *p = s_ink + (y - s_y0) * (s_x1 - s_x0) + (left - s_x0);
		float py = y + 0.5f - y0;
		for (int x = left; x < right; x++, p++) {
			float px = x + 0.5f - x0;
			float t = (px * dx + py * dy) * inv;
			t = t < 0 ? 0 : t > 1 ? 1 : t;
			float ex = px - t * dx;
			float ey = py - t * dy;
			float d = (ex * ex + ey * ey) * steps;
			if (d < FADE_STEPS && s_fade[(int)d] > *p)
				*p = s_fade[(int)d];
		}
	}
}

void gfx_ink(int x, int y, int w, int h, uint16_t c)
{
	for (int j = s_ink_y0; j < s_ink_y1; j++) {
		uint8_t *a = s_ink + (j - s_y0) * (s_x1 - s_x0) + (s_ink_x0 - s_x0);
		uint8_t *end = a + s_ink_x1 - s_ink_x0;
		uint16_t *p = at(s_ink_x0, j);
		bool row = j >= y && j < y + h;
		while (a < end) {
			if (!((uintptr_t)a % 4) && end - a >= 4 && !*(uint32_t *)a) {
				a += 4;
				p += 4;
				continue;
			}
			int i = s_ink_x1 - (end - a);
			if (*a && row && i >= x && i < x + w)
				*p = *a >= FULL ? c : mix(*p, c, *a);
			*a++ = 0;
			p++;
		}
	}
	s_ink_x0 = s_ink_y0 = INT_MAX;
	s_ink_x1 = s_ink_y1 = INT_MIN;
}

void gfx_mask(int x, int y, const mask_t *m, uint16_t c)
{
	if (!gfx_visible(x, y, m->w, m->h))
		return;
	const uint8_t *a = m->a;
	for (int j = 0; j < m->h; j++)
		for (int i = 0; i < m->w; i++)
			blend(x + i, y + j, c, *a++);
}

void gfx_image(int x, int y, int w, int h, const image_t *m)
{
	int step = (m->w << 20) / (8 * w) + 1;

	if (!gfx_visible(x, y, w, h))
		return;
	for (int j = 0; j < h; j++) {
		const uint8_t *row[4];
		if (y + j < s_y0 || y + j >= s_y1)
			continue;
		for (int n = 0; n < 4; n++)
			row[n] = m->px + (8 * j + 2 * n + 1) * m->h / (8 * h) * m->w;
		for (int i = 0; i < w; i++) {
			int r = 0;
			int g = 0;
			int b = 0;
			int a = 0;
			for (int n = 0; n < 16; n++) {
				int k = row[n / 4][(8 * i + 2 * (n % 4) + 1) * step >> 20];
				r += (m->color[k] >> 11) * m->alpha[k];
				g += (m->color[k] >> 5 & 63) * m->alpha[k];
				b += (m->color[k] & 31) * m->alpha[k];
				a += m->alpha[k];
			}
			if (a)
				blend(x + i, y + j, (r + a / 2) / a << 11 | (g + a / 2) / a << 5 | (b + a / 2) / a, (a + 8) / 16);
		}
	}
}

static const glyph_t *glyph(const font_t *f, char ch)
{
	int i = (unsigned char)ch;

	if (i < FIRST_CHAR || i > LAST_CHAR)
		i = '?';
	return &f->glyph[i - FIRST_CHAR];
}

int gfx_width(const font_t *f, const char *s)
{
	int w = 0;

	while (*s)
		w += glyph(f, *s++)->adv;
	return w;
}

void gfx_text(int x, int y, const font_t *f, uint16_t c, const char *s)
{
	for (; *s && x < s_x1; s++) {
		const glyph_t *g = glyph(f, *s);
		const uint8_t *b = f->bits + g->at;
		int gx = x + g->x;
		int gy = y + g->y;

		x += g->adv;
		if (!gfx_visible(gx, gy, g->w, g->h))
			continue;
		for (int n = 0; n < g->w * g->h; n++) {
			int v = n & 1 ? b[n >> 1] & 15 : b[n >> 1] >> 4;
			blend(gx + n % g->w, gy + n / g->w, c, (v * FULL + 7) / 15);
		}
	}
}

void gfx_text_right(int x, int y, const font_t *f, uint16_t c, const char *s)
{
	gfx_text(x - gfx_width(f, s), y, f, c, s);
}

void gfx_text_center(int x, int y, const font_t *f, uint16_t c, const char *s)
{
	gfx_text(x - gfx_width(f, s) / 2, y, f, c, s);
}

void mask_new(mask_t *m, int w, int h, inside_fn inside, const float *p)
{
	m->w = w;
	m->h = h;
	m->a = calloc(w, h);
	if (!m->a)
		abort();
	mask_set(m, inside, p);
}

void mask_set(mask_t *m, inside_fn inside, const float *p)
{
	uint8_t *a = m->a;

	for (int y = 0; y < m->h; y++) {
		for (int x = 0; x < m->w; x++) {
			int n = 0;
			for (int j = 0; j < 4; j++)
				for (int i = 0; i < 4; i++)
					n += inside(x + 0.125f + i * 0.25f, y + 0.125f + j * 0.25f, p);
			*a++ = n * FULL / 16;
		}
	}
}
