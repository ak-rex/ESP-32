#include <math.h>
#include "calib.h"
#include "ui.h"

#define INSET 24
#define SPAN_X (UI_LONG - 1 - 2 * INSET)
#define SPAN_Y (UI_SHORT - 1 - 2 * INSET)
#define SHORTEST 700.0f
#define SQUARENESS 0.8f
#define SLOPPINESS 0.15f

void calib_target(int step, int w, int h, int *x, int *y)
{
	*x = step == 1 || step == 2 ? w - 1 - INSET : INSET;
	*y = step >= 2 ? h - 1 - INSET : INSET;
}

bool calib_ok(const calib_t *c)
{
	float h = hypotf(c->hx, c->hy);
	float v = hypotf(c->vx, c->vy);
	float area = fabsf((float)c->hx * c->vy - (float)c->hy * c->vx);

	return h >= SHORTEST && v >= SHORTEST && area >= SQUARENESS * h * v;
}

bool calib_solve(calib_t *c, const int raw[CALIB_POINTS][2])
{
	int off_x = raw[0][0] - raw[1][0] + raw[2][0] - raw[3][0];
	int off_y = raw[0][1] - raw[1][1] + raw[2][1] - raw[3][1];

	c->cx = (raw[0][0] + raw[1][0] + raw[2][0] + raw[3][0]) / 4;
	c->cy = (raw[0][1] + raw[1][1] + raw[2][1] + raw[3][1]) / 4;
	c->hx = (raw[1][0] - raw[0][0] + raw[2][0] - raw[3][0]) / 2;
	c->hy = (raw[1][1] - raw[0][1] + raw[2][1] - raw[3][1]) / 2;
	c->vx = (raw[3][0] - raw[0][0] + raw[2][0] - raw[1][0]) / 2;
	c->vy = (raw[3][1] - raw[0][1] + raw[2][1] - raw[1][1]) / 2;
	return calib_ok(c) && hypotf(off_x, off_y) <= SLOPPINESS * (hypotf(c->hx, c->hy) + hypotf(c->vx, c->vy));
}

static int clamp(float v, int max)
{
	return v < 0 ? 0 : v > max ? max : (int)(v + 0.5f);
}

void calib_map(const calib_t *c, int rx, int ry, int *x, int *y)
{
	float area = (float)c->hx * c->vy - (float)c->hy * c->vx;
	float dx = rx - c->cx;
	float dy = ry - c->cy;
	float a = (dx * c->vy - dy * c->vx) / area;
	float b = (dy * c->hx - dx * c->hy) / area;

	*x = clamp((UI_LONG - 1) / 2.0f + a * SPAN_X, UI_LONG - 1);
	*y = clamp((UI_SHORT - 1) / 2.0f + b * SPAN_Y, UI_SHORT - 1);
}
