#include "about.h"

#define SITE "ak-rex.com"
#define FULL_SIZE 256
#define BACK RGB(0x06, 0x08, 0x0B)
#define TEXT RGB(0xE6, 0xED, 0xF3)
#define RED RGB(0xD9, 0x48, 0x3F)
#define DIM RGB(0x7D, 0x8B, 0x99)

rect_t about_draw(int w, int h, const char *app, const char *hint)
{
	bool small = h < 300 || w < 500;
	const font_t *big = small ? &montserrat_14 : &montserrat_20;
	const font_t *note = small ? &montserrat_12 : &montserrat_14;
	int gap = small ? 3 : 10;
	int room_w = w - 40;
	int room_h = h - (small ? 86 : 200);
	int scale = FULL_SIZE;

	if (ak_rex_logo.w > room_w)
		scale = FULL_SIZE * room_w / ak_rex_logo.w;
	if (ak_rex_logo.h * scale / FULL_SIZE > room_h)
		scale = FULL_SIZE * room_h / ak_rex_logo.h;

	int logo_w = ak_rex_logo.w * scale / FULL_SIZE;
	int logo_h = ak_rex_logo.h * scale / FULL_SIZE;
	int y = (h - logo_h - 2 * big->height - 2 * note->height - 4 * gap) / 2;
	int site_w = gfx_width(big, SITE);
	int site_y = y + logo_h + big->height + 2 * gap;

	gfx_fill(0, 0, w, h, BACK);
	gfx_image((w - logo_w) / 2, y, logo_w, logo_h, &ak_rex_logo);
	gfx_text_center(w / 2, y + logo_h + gap, big, TEXT, "AK-Rex");
	gfx_text_center(w / 2, site_y, big, RED, SITE);
	gfx_text_center(w / 2, site_y + big->height + gap, note, DIM, app);
	gfx_text_center(w / 2, site_y + big->height + note->height + 2 * gap, note, DIM, hint);
	return (rect_t){(w - site_w) / 2, site_y, site_w, big->height};
}
