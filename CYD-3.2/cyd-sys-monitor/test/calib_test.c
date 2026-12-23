#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "calib.h"

static float noise(float n)
{
	return n * (2.0f * rand() / RAND_MAX - 1);
}

static void film(const float *f, float x, float y, float wobble, int *rx, int *ry)
{
	*rx = lroundf(f[0] + f[1] * x + f[2] * y + noise(wobble));
	*ry = lroundf(f[3] + f[4] * x + f[5] * y + noise(wobble));
}

int main(void)
{
	static const float films[][6] = {
		{250, 11.0f, 0, 3800, 0, -14.6f},
		{3850, -11.2f, 0, 230, 0, 14.8f},
		{300, 0, 14.5f, 3700, -11.1f, 0},
		{3750, 0, -14.2f, 280, 11.0f, 0},
		{200, 11.0f, 0.5f, 260, -0.4f, 14.7f},
	};
	static const int junk[][CALIB_POINTS][2] = {
		{{2000, 2000}, {2000, 2000}, {2000, 2000}, {2000, 2000}},
		{{500, 500}, {3500, 500}, {500, 500}, {3500, 500}},
		{{500, 500}, {3500, 520}, {3500, 3500}, {2600, 3500}},
		{{0, 4095}, {0, 4095}, {0, 4095}, {0, 4095}},
		{{500, 500}, {3500, 3500}, {3600, 3600}, {600, 600}},
	};
	static const int sizes[][2] = {{320, 240}, {480, 320}};
	float worst = 0;
	int bad = 0;

	srand(7);
	for (int i = 0; i < 10; i++) {
		int w = sizes[i / 5][0];
		int h = sizes[i / 5][1];
		float f[6];
		int raw[CALIB_POINTS][2];
		calib_t c;
		for (int k = 0; k < 6; k++)
			f[k] = films[i % 5][k] * (k % 3 == 1 ? 320.0f / w : k % 3 == 2 ? 240.0f / h : 1);
		for (int k = 0; k < CALIB_POINTS; k++) {
			int x;
			int y;
			calib_target(k, w, h, &x, &y);
			film(f, x + noise(3), y + noise(3), 15, &raw[k][0], &raw[k][1]);
		}
		if (!calib_solve(&c, raw)) {
			printf("film %d rejected\n", i);
			bad++;
			continue;
		}
		for (int k = 0; k < 2000; k++) {
			float x = rand() % w;
			float y = rand() % h;
			int rx;
			int ry;
			int sx;
			int sy;
			film(f, x, y, 15, &rx, &ry);
			calib_map(&c, w, h, rx, ry, &sx, &sy);
			worst = fmaxf(worst, hypotf(sx - x, sy - y));
		}
	}
	for (int i = 0; i < 5; i++) {
		calib_t c;
		if (calib_solve(&c, junk[i])) {
			printf("junk %d accepted\n", i);
			bad++;
		}
	}
	printf("worst miss %.1f px, %d wrong\n", worst, bad);
	return bad || worst > 8;
}
