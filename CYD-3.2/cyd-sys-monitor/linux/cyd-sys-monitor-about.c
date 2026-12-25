#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <SDL2/SDL.h>
#include "../main/about.h"

#define NAME "cyd-sys-monitor"
#define SITE "https://ak-rex.com"
#define WIDTH 640
#define HEIGHT 440

static uint16_t s_px[WIDTH * HEIGHT];
static rect_t s_site;

static void visit(void)
{
	if (fork())
		return;
	setsid();
	execlp("xdg-open", "xdg-open", SITE, NULL);
	fprintf(stderr, "cyd-sys-monitor-about: can't open %s: %s\n", SITE, strerror(errno));
	_exit(1);
}

static bool on_site(int x, int y)
{
	return x >= s_site.x && x < s_site.x + s_site.w && y >= s_site.y && y < s_site.y + s_site.h;
}

static void run(SDL_Window *win, SDL_Surface *pic)
{
	SDL_Cursor *arrow = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_ARROW);
	SDL_Cursor *hand = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_HAND);
	bool down = false;
	SDL_Event e;

	while (SDL_WaitEvent(&e)) {
		if (e.type == SDL_QUIT || (e.type == SDL_KEYDOWN && !(e.key.keysym.sym & SDLK_SCANCODE_MASK)))
			return;
		if (e.type == SDL_WINDOWEVENT) {
			SDL_BlitSurface(pic, NULL, SDL_GetWindowSurface(win), NULL);
			SDL_UpdateWindowSurface(win);
		} else if (e.type == SDL_MOUSEMOTION) {
			SDL_SetCursor(on_site(e.motion.x, e.motion.y) ? hand : arrow);
		} else if (e.type == SDL_MOUSEBUTTONDOWN) {
			down = true;
		} else if (e.type == SDL_MOUSEBUTTONUP && down) {
			down = false;
			if (!on_site(e.button.x, e.button.y))
				return;
			visit();
		}
	}
}

int main(int argc, char **argv)
{
	SDL_Window *win = NULL;
	SDL_Surface *pic = NULL;

	setenv("SDL_VIDEO_X11_WMCLASS", NAME, 1);
	setenv("SDL_VIDEO_WAYLAND_WMCLASS", NAME, 1);
	SDL_SetHint(SDL_HINT_VIDEO_ALLOW_SCREENSAVER, "1");
	SDL_SetHint(SDL_HINT_VIDEO_X11_NET_WM_BYPASS_COMPOSITOR, "0");
	if (!SDL_Init(SDL_INIT_VIDEO))
		win = SDL_CreateWindow("About CYD Sys Monitor", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, WIDTH, HEIGHT, 0);
	if (win)
		pic = SDL_CreateRGBSurfaceWithFormatFrom(s_px, WIDTH, HEIGHT, 16, WIDTH * 2, SDL_PIXELFORMAT_RGB565);
	if (!pic) {
		fprintf(stderr, "cyd-sys-monitor-about: %s\n", SDL_GetError());
		return 1;
	}
	gfx_target(s_px, 0, 0, WIDTH, HEIGHT);
	s_site = about_draw(WIDTH, HEIGHT, argc > 1 ? argv[1] : NAME, "tap anywhere or press a key to go back");
	run(win, pic);
	SDL_Quit();
	return 0;
}
