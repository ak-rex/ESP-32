#pragma once

#include <stdbool.h>
#include <stdint.h>

#define CALIB_POINTS 4

typedef struct {
	int16_t cx;
	int16_t cy;
	int16_t hx;
	int16_t hy;
	int16_t vx;
	int16_t vy;
} calib_t;

void calib_target(int step, int w, int h, int *x, int *y);
bool calib_solve(calib_t *c, const int raw[CALIB_POINTS][2]);
bool calib_ok(const calib_t *c);
void calib_map(const calib_t *c, int w, int h, int rx, int ry, int *x, int *y);
