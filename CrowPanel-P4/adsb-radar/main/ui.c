#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "sdkconfig.h"
#include "lvgl.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "display.h"
#include "sdcard.h"
#include "ui.h"

#define SCOPE 600
#define SCOPE_R 280
#define MARKERS 64
#define TABLE_ROWS 14
#define TILE 256
#define MAX_TILES 25
#define MAX_UNDER 9
#define MAX_ZOOM 18
#define EARTH_MPP 156543.03392
#define M_PER_NM 1852.0

#define COL_BG 0x050b0d
#define COL_RING 0x1d6b55
#define COL_TEXT 0x3dff93
#define COL_DIM 0x2a8a5e
#define COL_PLANE 0xffc640
#define COL_STALE 0x8a6d2a
#define COL_DEMO 0xff5050
#define COL_SEL 0x40e0ff
#define ZOOM_MIN 3
#define ZOOM_MAX 12
#define PICK_PX 28

typedef struct {
	lv_obj_t *line;
	lv_obj_t *label;
	lv_point_precise_t pts[4];
} marker_t;

typedef struct {
	int idx;
	double dist;
} order_t;

static const char *TAG = "ui";
static ui_snapshot_fn s_snapshot;
static ui_gain_fn s_gain;
static lv_obj_t *s_gain_label;
static lv_obj_t *s_scope;
static lv_obj_t *s_map;
static lv_obj_t *s_tiles[MAX_TILES];
static lv_obj_t *s_under[MAX_UNDER];
static lv_obj_t *s_title;
static lv_obj_t *s_status;
static lv_obj_t *s_table;
static lv_obj_t *s_centre_label;
static lv_obj_t *s_credit;
static lv_obj_t *s_ring_label[3];
static marker_t s_markers[MARKERS];
static ui_plane_t s_planes[UI_MAX_PLANES];
static order_t s_order[UI_MAX_PLANES];
static ui_status_t s_st;
static double s_lat0;
static double s_lon0;
static bool s_centre_set;
static bool s_centre_fixed;
static char s_style[64];
static int8_t s_zoom_have[MAX_ZOOM + 1];
static int s_zoom;
static double s_cwx;
static double s_cwy;
static double s_nm_per_px;
static int s_laid_zoom = -1;
static double s_laid_lat;
static double s_laid_lon;
static char s_map_note[48];
static int s_zoom_adj = 1;
static bool s_sel;
static uint32_t s_sel_icao;
static uint32_t s_marker_icao[MARKERS];
static int32_t s_marker_x[MARKERS];
static int32_t s_marker_y[MARKERS];
static int s_markers_used;
static lv_obj_t *s_detail;

static void refresh(lv_timer_t *t);

static void plain(lv_obj_t *o)
{
	lv_obj_set_scrollable(o, false);
	lv_obj_set_clickable(o, false);
}

static lv_obj_t *text(lv_obj_t *parent, const lv_font_t *font, uint32_t colour)
{
	lv_obj_t *l = lv_label_create(parent);
	lv_obj_set_style_text_font(l, font, 0);
	lv_obj_set_style_text_color(l, lv_color_hex(colour), 0);
	return l;
}

static bool is_dir(const char *path)
{
	struct stat st;
	return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static bool is_file(const char *path)
{
	struct stat st;
	return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static void find_style(void)
{
	char path[128];

	s_style[0] = 0;
	if (!sdcard_mounted()) {
		snprintf(s_map_note, sizeof(s_map_note), "no SD card: no map");
		return;
	}
	snprintf(path, sizeof(path), "%s/maps/%s", SDCARD_MOUNT, CONFIG_ADSB_MAP_STYLE);
	if (is_dir(path)) {
		snprintf(s_style, sizeof(s_style), "%s", CONFIG_ADSB_MAP_STYLE);
	} else {
		snprintf(path, sizeof(path), "%s/maps", SDCARD_MOUNT);
		DIR *d = opendir(path);
		struct dirent *e;
		while (d && (e = readdir(d)) != NULL) {
			if (e->d_name[0] == '.')
				continue;
			if (strlen(e->d_name) >= sizeof(s_style))
				continue;
			char sub[sizeof(path) + 260];
			snprintf(sub, sizeof(sub), "%s/%s", path, e->d_name);
			if (is_dir(sub)) {
				snprintf(s_style, sizeof(s_style), "%.63s", e->d_name);
				break;
			}
		}
		if (d)
			closedir(d);
	}
	memset(s_zoom_have, -1, sizeof(s_zoom_have));
	if (!s_style[0]) {
		snprintf(s_map_note, sizeof(s_map_note), "no /maps on SD: no map");
		return;
	}
	int top = -1;
	for (int z = 0; z <= MAX_ZOOM; z++) {
		snprintf(path, sizeof(path), "%s/maps/%s/%d", SDCARD_MOUNT, s_style, z);
		s_zoom_have[z] = is_dir(path) ? 1 : 0;
		if (s_zoom_have[z])
			top = z;
	}
	snprintf(s_map_note, sizeof(s_map_note), "map %.24s z%d max", s_style, top);
	ESP_LOGI(TAG, "map style '%s', deepest zoom %d", s_style, top);
}

static const char *credit_for(const char *style)
{
	if (strstr(style, "atlas") || strstr(style, "outdoor"))
		return "Maps (c) Thunderforest, data (c) OpenStreetMap";
	if (strcmp(style, "dark-matter-brown") == 0 || strcmp(style, "positron") == 0)
		return "Maps (c) Geoapify, data (c) OpenStreetMap";
	if (strstr(style, "dark-matter") || strstr(style, "positron"))
		return "Style (c) CARTO, data (c) OpenStreetMap";
	return "Map data (c) OpenStreetMap contributors";
}

static void world_px(double lat, double lon, int z, double *x, double *y)
{
	double n = TILE * pow(2.0, z);
	double r = lat * M_PI / 180.0;
	if (r > 1.4844)
		r = 1.4844;
	if (r < -1.4844)
		r = -1.4844;
	*x = (lon + 180.0) / 360.0 * n;
	*y = (1.0 - asinh(tan(r)) / M_PI) / 2.0 * n;
}

static void zoom_cb(lv_event_t *e)
{
	s_zoom_adj += (int)(intptr_t)lv_event_get_user_data(e);
	refresh(NULL);
}

static void gain_cb(lv_event_t *e)
{
	if (s_gain)
		s_gain((int)(intptr_t)lv_event_get_user_data(e));
	refresh(NULL);
}

static void scope_click_cb(lv_event_t *e)
{
	lv_point_t p;
	lv_indev_get_point(lv_indev_active(), &p);
	int best = -1;
	int32_t best_d2 = PICK_PX * PICK_PX;
	for (int i = 0; i < s_markers_used; i++) {
		int32_t dx = s_marker_x[i] - p.x, dy = s_marker_y[i] - p.y;
		int32_t d2 = dx * dx + dy * dy;
		if (d2 <= best_d2) {
			best_d2 = d2;
			best = i;
		}
	}
	if (best >= 0) {
		s_sel = true;
		s_sel_icao = s_marker_icao[best];
	} else {
		s_sel = false;
	}
	refresh(NULL);
}

static void build_scope(lv_obj_t *scr)
{
	s_scope = lv_obj_create(scr);
	lv_obj_set_size(s_scope, SCOPE, SCOPE);
	lv_obj_set_pos(s_scope, 0, 0);
	lv_obj_set_style_bg_color(s_scope, lv_color_hex(COL_BG), 0);
	lv_obj_set_style_border_width(s_scope, 0, 0);
	lv_obj_set_style_radius(s_scope, 0, 0);
	lv_obj_set_style_pad_all(s_scope, 0, 0);
	plain(s_scope);

	s_map = lv_obj_create(s_scope);
	lv_obj_set_size(s_map, SCOPE, SCOPE);
	lv_obj_set_pos(s_map, 0, 0);
	lv_obj_set_style_bg_opa(s_map, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(s_map, 0, 0);
	lv_obj_set_style_radius(s_map, 0, 0);
	lv_obj_set_style_pad_all(s_map, 0, 0);
	plain(s_map);
	for (int i = 0; i < MAX_UNDER; i++) {
		s_under[i] = lv_image_create(s_map);
		lv_image_set_pivot(s_under[i], 0, 0);
		lv_obj_set_style_image_opa(s_under[i], 225, 0);
		lv_obj_set_hidden(s_under[i], true);
		plain(s_under[i]);
	}
	for (int i = 0; i < MAX_TILES; i++) {
		s_tiles[i] = lv_image_create(s_map);
		lv_image_set_pivot(s_tiles[i], 0, 0);
		lv_obj_set_style_image_opa(s_tiles[i], 225, 0);
		lv_obj_set_hidden(s_tiles[i], true);
		plain(s_tiles[i]);
	}

	for (int i = 0; i < 3; i++) {
		int r = SCOPE_R * (i + 1) / 3;
		lv_obj_t *ring = lv_obj_create(s_scope);
		lv_obj_set_size(ring, 2 * r, 2 * r);
		lv_obj_center(ring);
		lv_obj_set_style_bg_opa(ring, LV_OPA_TRANSP, 0);
		lv_obj_set_style_border_width(ring, 1, 0);
		lv_obj_set_style_border_color(ring, lv_color_hex(COL_RING), 0);
		lv_obj_set_style_radius(ring, LV_RADIUS_CIRCLE, 0);
		plain(ring);
		s_ring_label[i] = text(s_scope, &lv_font_montserrat_12, COL_DIM);
		lv_obj_set_pos(s_ring_label[i], SCOPE / 2 + (int)(r * 0.707) + 4, SCOPE / 2 - (int)(r * 0.707) - 14);
	}

	static lv_point_precise_t h[2] = {{SCOPE / 2 - SCOPE_R, SCOPE / 2}, {SCOPE / 2 + SCOPE_R, SCOPE / 2}};
	static lv_point_precise_t v[2] = {{SCOPE / 2, SCOPE / 2 - SCOPE_R}, {SCOPE / 2, SCOPE / 2 + SCOPE_R}};
	lv_point_precise_t *axes[2] = {h, v};
	for (int i = 0; i < 2; i++) {
		lv_obj_t *l = lv_line_create(s_scope);
		lv_line_set_points(l, axes[i], 2);
		lv_obj_set_style_line_color(l, lv_color_hex(COL_RING), 0);
		lv_obj_set_style_line_width(l, 1, 0);
		plain(l);
	}
	lv_obj_t *n = text(s_scope, &lv_font_montserrat_16, COL_TEXT);
	lv_label_set_text(n, "N");
	lv_obj_set_pos(n, SCOPE / 2 - 5, 0);

	s_centre_label = text(s_scope, &lv_font_montserrat_12, COL_DIM);
	lv_obj_set_pos(s_centre_label, 6, SCOPE - 18);
	s_credit = text(s_scope, &lv_font_montserrat_12, COL_DIM);
	lv_label_set_text(s_credit, "");
	lv_obj_align(s_credit, LV_ALIGN_BOTTOM_RIGHT, -6, -2);

	for (int i = 0; i < MARKERS; i++) {
		marker_t *m = &s_markers[i];
		m->line = lv_line_create(s_scope);
		lv_obj_set_style_line_width(m->line, 2, 0);
		lv_obj_set_style_line_color(m->line, lv_color_hex(COL_PLANE), 0);
		plain(m->line);
		lv_obj_set_hidden(m->line, true);
		m->label = text(s_scope, &lv_font_montserrat_12, COL_PLANE);
		lv_obj_set_hidden(m->label, true);
	}

	const char *signs[2] = {"+", "-"};
	const char *heads[2] = {"ZOOM", "GAIN"};
	lv_event_cb_t cbs[2] = {zoom_cb, gain_cb};
	for (int c = 0; c < 2; c++) {
		int x = 8 + c * 64;
		lv_obj_t *h = text(s_scope, &lv_font_montserrat_12, COL_TEXT);
		lv_label_set_text(h, heads[c]);
		lv_obj_set_width(h, 56);
		lv_obj_set_style_text_align(h, LV_TEXT_ALIGN_CENTER, 0);
		lv_obj_set_pos(h, x, 6);
		for (int i = 0; i < 2; i++) {
			lv_obj_t *b = lv_button_create(s_scope);
			lv_obj_set_size(b, 56, 56);
			lv_obj_set_pos(b, x, 24 + i * 64);
			lv_obj_set_style_bg_color(b, lv_color_hex(0x0a1416), 0);
			lv_obj_set_style_bg_opa(b, LV_OPA_80, 0);
			lv_obj_set_style_border_width(b, 1, 0);
			lv_obj_set_style_border_color(b, lv_color_hex(COL_RING), 0);
			lv_obj_set_style_shadow_width(b, 0, 0);
			lv_obj_set_style_radius(b, 8, 0);
			lv_obj_t *l = text(b, &lv_font_montserrat_20, COL_TEXT);
			lv_label_set_text(l, signs[i]);
			lv_obj_center(l);
			lv_obj_add_event_cb(b, cbs[c], LV_EVENT_CLICKED, (void *)(intptr_t)(i == 0 ? 1 : -1));
		}
	}
	s_gain_label = text(s_scope, &lv_font_montserrat_12, COL_TEXT);
	lv_label_set_text(s_gain_label, "--");
	lv_obj_set_width(s_gain_label, 56);
	lv_obj_set_style_text_align(s_gain_label, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_set_pos(s_gain_label, 72, 148);
	lv_obj_set_clickable(s_scope, true);
	lv_obj_add_event_cb(s_scope, scope_click_cb, LV_EVENT_CLICKED, NULL);
}

static void build_panel(lv_obj_t *scr)
{
	lv_obj_t *panel = lv_obj_create(scr);
	lv_obj_set_size(panel, DISPLAY_W - SCOPE, DISPLAY_H);
	lv_obj_set_pos(panel, SCOPE, 0);
	lv_obj_set_style_bg_color(panel, lv_color_hex(0x0a1416), 0);
	lv_obj_set_style_border_width(panel, 0, 0);
	lv_obj_set_style_radius(panel, 0, 0);
	lv_obj_set_style_pad_all(panel, 12, 0);
	plain(panel);

	s_title = text(panel, &lv_font_montserrat_20, COL_TEXT);
	lv_label_set_text(s_title, "ADS-B 1090 MHz");
	lv_obj_set_pos(s_title, 0, 0);

	s_status = text(panel, &lv_font_montserrat_14, COL_DIM);
	lv_obj_set_pos(s_status, 0, 32);
	lv_obj_set_width(s_status, DISPLAY_W - SCOPE - 24);
	lv_label_set_long_mode(s_status, LV_LABEL_LONG_WRAP);

	s_detail = text(panel, &lv_font_montserrat_14, COL_SEL);
	lv_obj_set_pos(s_detail, 0, 94);
	lv_obj_set_width(s_detail, DISPLAY_W - SCOPE - 24);
	lv_label_set_long_mode(s_detail, LV_LABEL_LONG_DOT);
	lv_label_set_text(s_detail, "tap a plane for details");

	s_table = lv_table_create(panel);
	lv_obj_set_pos(s_table, 0, 118);
	lv_obj_set_size(s_table, DISPLAY_W - SCOPE - 24, DISPLAY_H - 142);
	lv_table_set_column_count(s_table, 4);
	lv_table_set_row_count(s_table, TABLE_ROWS + 1);
	const int widths[4] = {130, 90, 80, 100};
	const char *heads[4] = {"FLIGHT", "ALT", "KT", "NM"};
	for (int c = 0; c < 4; c++) {
		lv_table_set_column_width(s_table, c, widths[c]);
		lv_table_set_cell_value(s_table, 0, c, heads[c]);
	}
	lv_obj_set_style_bg_color(s_table, lv_color_hex(0x0a1416), 0);
	lv_obj_set_style_border_width(s_table, 0, 0);
	lv_obj_set_style_text_font(s_table, &lv_font_montserrat_14, LV_PART_ITEMS);
	lv_obj_set_style_text_color(s_table, lv_color_hex(COL_TEXT), LV_PART_ITEMS);
	lv_obj_set_style_bg_color(s_table, lv_color_hex(0x0a1416), LV_PART_ITEMS);
	lv_obj_set_style_border_color(s_table, lv_color_hex(COL_RING), LV_PART_ITEMS);
	lv_obj_set_style_border_width(s_table, 1, LV_PART_ITEMS);
	lv_obj_set_style_pad_top(s_table, 4, LV_PART_ITEMS);
	lv_obj_set_style_pad_bottom(s_table, 4, LV_PART_ITEMS);
	lv_obj_set_clickable(s_table, false);
}

static void choose_zoom(void)
{
	double c = cos(s_lat0 * M_PI / 180.0);
	double zf = log2(EARTH_MPP * c * SCOPE_R / (CONFIG_ADSB_RANGE_NM * M_PER_NM));
	int base = (int)lround(zf);
	int z = base + s_zoom_adj;
	if (z < ZOOM_MIN)
		z = ZOOM_MIN;
	if (z > ZOOM_MAX)
		z = ZOOM_MAX;
	s_zoom_adj = z - base;
	s_zoom = z;
	s_nm_per_px = EARTH_MPP * c / pow(2.0, z) / M_PER_NM;
	world_px(s_lat0, s_lon0, z, &s_cwx, &s_cwy);
}

static int place_tiles(lv_obj_t **pool, int pool_n, int zt, int *missing)
{
	char path[160];
	int used = 0;
	double k = pow(2.0, s_zoom - zt);
	int n = 1 << zt;
	double half = SCOPE / 2.0 / k;
	int tx0 = (int)floor((s_cwx / k - half) / TILE);
	int tx1 = (int)floor((s_cwx / k + half) / TILE);
	int ty0 = (int)floor((s_cwy / k - half) / TILE);
	int ty1 = (int)floor((s_cwy / k + half) / TILE);

	*missing = 0;
	for (int ty = ty0; ty <= ty1; ty++) {
		if (ty < 0 || ty >= n)
			continue;
		for (int tx = tx0; tx <= tx1 && used < pool_n; tx++) {
			int wx = ((tx % n) + n) % n;
			snprintf(path, sizeof(path), "%s/maps/%s/%d/%d/%d.png", SDCARD_MOUNT, s_style, zt, wx, ty);
			if (!is_file(path)) {
				(*missing)++;
				continue;
			}
			lv_obj_t *img = pool[used++];
			snprintf(path, sizeof(path), "S:/maps/%s/%d/%d/%d.png", s_style, zt, wx, ty);
			lv_image_set_src(img, path);
			lv_image_set_scale(img, (uint32_t)(LV_SCALE_NONE * k));
			lv_obj_set_pos(img, (int32_t)lround(SCOPE / 2.0 + tx * TILE * k - s_cwx),
				(int32_t)lround(SCOPE / 2.0 + ty * TILE * k - s_cwy));
			lv_obj_set_hidden(img, false);
		}
	}
	for (int i = used; i < pool_n; i++)
		lv_obj_set_hidden(pool[i], true);
	return used;
}

static void layout_map(void)
{
	bool drawn = false;

	if (s_style[0] && s_centre_set) {
		int zt = s_zoom;
		while (zt > 0 && s_zoom_have[zt] != 1)
			zt--;
		if (s_zoom_have[zt] == 1) {
			int missing = 0;
			int got = place_tiles(s_tiles, MAX_TILES, zt, &missing);
			int zu = zt - 1;
			while (zu >= 0 && s_zoom_have[zu] != 1)
				zu--;
			int under_missing = 0;
			if (missing && zu >= 0 && zt - zu <= 2)
				place_tiles(s_under, MAX_UNDER, zu, &under_missing);
			else
				for (int i = 0; i < MAX_UNDER; i++)
					lv_obj_set_hidden(s_under[i], true);
			lv_label_set_text(s_credit, credit_for(s_style));
			if (zt != s_zoom)
				snprintf(s_map_note, sizeof(s_map_note), "map z%d stretched x%d (z%d missing)", zt, 1 << (s_zoom - zt), s_zoom);
			else
				snprintf(s_map_note, sizeof(s_map_note), "map %.20s z%d %d/%d", s_style, zt, got, got + missing);
			drawn = true;
		}
	}
	if (!drawn) {
		for (int i = 0; i < MAX_TILES; i++)
			lv_obj_set_hidden(s_tiles[i], true);
		for (int i = 0; i < MAX_UNDER; i++)
			lv_obj_set_hidden(s_under[i], true);
	}
	s_laid_zoom = s_zoom;
	s_laid_lat = s_lat0;
	s_laid_lon = s_lon0;
}

static void update_centre(int n)
{
	if (s_centre_fixed)
		return;
	double slat = 0, slon = 0;
	int k = 0;
	for (int i = 0; i < n; i++) {
		if (s_planes[i].has_pos) {
			slat += s_planes[i].lat;
			slon += s_planes[i].lon;
			k++;
		}
	}
	if (!k)
		return;
	double clat = slat / k, clon = slon / k;
	if (s_centre_set) {
		double dx = (clon - s_lon0) * 60.0 * cos(s_lat0 * M_PI / 180.0);
		double dy = (clat - s_lat0) * 60.0;
		double seen = s_nm_per_px > 0 ? SCOPE_R * s_nm_per_px : CONFIG_ADSB_RANGE_NM;
		if (sqrt(dx * dx + dy * dy) < seen * 0.75)
			return;
	}
	s_lat0 = clat;
	s_lon0 = clon;
	s_centre_set = true;
}

static int cmp_order(const void *a, const void *b)
{
	double da = ((const order_t *)a)->dist, db = ((const order_t *)b)->dist;
	return da < db ? -1 : da > db ? 1 : 0;
}

static void name_of(const ui_plane_t *p, char *buf, size_t len)
{
	if (p->callsign[0])
		snprintf(buf, len, "%s", p->callsign);
	else
		snprintf(buf, len, "%06lX", (unsigned long)p->icao);
}

static void refresh(lv_timer_t *t)
{
	int n = s_snapshot(s_planes, UI_MAX_PLANES, &s_st);
	int used = 0;
	char buf[96];

	update_centre(n);
	if (s_centre_set) {
		choose_zoom();
		if (s_zoom != s_laid_zoom || s_lat0 != s_laid_lat || s_lon0 != s_laid_lon)
			layout_map();
	}
	for (int i = 0; i < 3; i++) {
		if (s_centre_set)
			snprintf(buf, sizeof(buf), "%.0f nm", SCOPE_R * (i + 1) / 3.0 * s_nm_per_px);
		else
			buf[0] = 0;
		lv_label_set_text(s_ring_label[i], buf);
	}
	if (s_centre_set)
		snprintf(buf, sizeof(buf), "%s %.3f %.3f   %s", s_centre_fixed ? "HOME" : "CENTRE", s_lat0, s_lon0, s_map_note);
	else
		snprintf(buf, sizeof(buf), "waiting for positions   %s", s_map_note);
	lv_label_set_text(s_centre_label, buf);

	for (int i = 0; i < n; i++) {
		s_order[i].idx = i;
		s_order[i].dist = 1e9;
		ui_plane_t *p = &s_planes[i];
		if (!p->has_pos || !s_centre_set)
			continue;
		double ex = (p->lon - s_lon0) * 60.0 * cos(s_lat0 * M_PI / 180.0);
		double ey = (p->lat - s_lat0) * 60.0;
		s_order[i].dist = sqrt(ex * ex + ey * ey);
		double wx, wy;
		world_px(p->lat, p->lon, s_zoom, &wx, &wy);
		double px = SCOPE / 2.0 + (wx - s_cwx);
		double py = SCOPE / 2.0 + (wy - s_cwy);
		double r = hypot(px - SCOPE / 2.0, py - SCOPE / 2.0);
		if (r > SCOPE_R * 1.02 || used >= MARKERS)
			continue;
		marker_t *m = &s_markers[used++];
		double trk = (p->has_vel ? p->track_deg : 0.0) * M_PI / 180.0;
		double a1 = trk + 2.5, a2 = trk - 2.5;
		m->pts[0].x = (lv_value_precise_t)(px + sin(trk) * 11);
		m->pts[0].y = (lv_value_precise_t)(py - cos(trk) * 11);
		m->pts[1].x = (lv_value_precise_t)(px + sin(a1) * 7);
		m->pts[1].y = (lv_value_precise_t)(py - cos(a1) * 7);
		m->pts[2].x = (lv_value_precise_t)(px + sin(a2) * 7);
		m->pts[2].y = (lv_value_precise_t)(py - cos(a2) * 7);
		m->pts[3] = m->pts[0];
		lv_line_set_points(m->line, m->pts, 4);
		s_marker_icao[used - 1] = p->icao;
		s_marker_x[used - 1] = (int32_t)px;
		s_marker_y[used - 1] = (int32_t)py;
		uint32_t col = p->age_s > 20 ? COL_STALE : COL_PLANE;
		if (s_sel && p->icao == s_sel_icao)
			col = COL_SEL;
		lv_obj_set_style_line_color(m->line, lv_color_hex(col), 0);
		lv_obj_set_hidden(m->line, false);
		char nm[12];
		name_of(p, nm, sizeof(nm));
		if (p->has_alt)
			snprintf(buf, sizeof(buf), "%s\nFL%03d", nm, p->altitude_ft / 100);
		else
			snprintf(buf, sizeof(buf), "%s", nm);
		lv_label_set_text(m->label, buf);
		lv_obj_set_style_text_color(m->label, lv_color_hex(col), 0);
		lv_obj_set_pos(m->label, (int32_t)px + 9, (int32_t)py - 8);
		lv_obj_set_hidden(m->label, false);
	}
	for (int i = used; i < MARKERS; i++) {
		lv_obj_set_hidden(s_markers[i].line, true);
		lv_obj_set_hidden(s_markers[i].label, true);
	}
	s_markers_used = used;

	qsort(s_order, n, sizeof(order_t), cmp_order);
	int sel_row = -1;
	if (s_sel) {
		for (int i = 0; i < n; i++) {
			if (s_planes[s_order[i].idx].icao == s_sel_icao) {
				order_t keep = s_order[i];
				memmove(&s_order[1], &s_order[0], i * sizeof(order_t));
				s_order[0] = keep;
				sel_row = 0;
				break;
			}
		}
		if (sel_row < 0)
			s_sel = false;
	}
	if (sel_row == 0) {
		ui_plane_t *p = &s_planes[s_order[0].idx];
		char nm[12];
		name_of(p, nm, sizeof(nm));
		char d[160];
		int len = snprintf(d, sizeof(d), "> %s  %06lX", nm, (unsigned long)p->icao);
		if (p->has_alt)
			len += snprintf(d + len, sizeof(d) - len, "  FL%03d", p->altitude_ft / 100);
		if (p->has_vel)
			len += snprintf(d + len, sizeof(d) - len, "  %.0fkt %03.0f  %+dfpm", p->speed_kt, p->track_deg, p->vrate_fpm);
		if (s_order[0].dist < 1e8)
			snprintf(d + len, sizeof(d) - len, "  %.1fnm", s_order[0].dist);
		lv_label_set_text(s_detail, d);
	} else {
		lv_label_set_text(s_detail, "tap a plane for details");
	}
	for (int r = 0; r < TABLE_ROWS; r++) {
		if (r >= n) {
			for (int c = 0; c < 4; c++)
				lv_table_set_cell_value(s_table, r + 1, c, "");
			continue;
		}
		ui_plane_t *p = &s_planes[s_order[r].idx];
		char nm[12];
		name_of(p, nm, sizeof(nm));
		if (r == sel_row) {
			char tagged[16];
			snprintf(tagged, sizeof(tagged), "> %s", nm);
			lv_table_set_cell_value(s_table, r + 1, 0, tagged);
		} else {
			lv_table_set_cell_value(s_table, r + 1, 0, nm);
		}
		if (p->has_alt)
			snprintf(buf, sizeof(buf), "%d", p->altitude_ft);
		else
			snprintf(buf, sizeof(buf), "-");
		lv_table_set_cell_value(s_table, r + 1, 1, buf);
		if (p->has_vel)
			snprintf(buf, sizeof(buf), "%.0f", p->speed_kt);
		else
			snprintf(buf, sizeof(buf), "-");
		lv_table_set_cell_value(s_table, r + 1, 2, buf);
		if (s_order[r].dist < 1e8)
			snprintf(buf, sizeof(buf), "%.1f", s_order[r].dist);
		else
			snprintf(buf, sizeof(buf), "-");
		lv_table_set_cell_value(s_table, r + 1, 3, buf);
	}

	lv_label_set_text(s_title, s_st.demo ? "ADS-B 1090 MHz   DEMO" : "ADS-B 1090 MHz");
	lv_obj_set_style_text_color(s_title, lv_color_hex(s_st.demo ? COL_DEMO : COL_TEXT), 0);
	char status[256];
	snprintf(status, sizeof(status), "%s\n%d aircraft   %lu msg/s   %lu total\n%.2f MS/s   decoder %d%% cpu", s_st.source, n,
		(unsigned long)s_st.frames_per_s, (unsigned long)s_st.frames_total, s_st.msps, s_st.decode_cpu);
	lv_label_set_text(s_status, status);
	if (s_st.has_gain)
		snprintf(buf, sizeof(buf), "%.1f dB", s_st.gain_db);
	else
		snprintf(buf, sizeof(buf), "--");
	lv_label_set_text(s_gain_label, buf);
}

void ui_start(ui_snapshot_fn snapshot, ui_gain_fn gain)
{
	s_snapshot = snapshot;
	s_gain = gain;
	if (CONFIG_ADSB_HOME_LAT_E6 != 0 || CONFIG_ADSB_HOME_LON_E6 != 0) {
		s_lat0 = CONFIG_ADSB_HOME_LAT_E6 / 1e6;
		s_lon0 = CONFIG_ADSB_HOME_LON_E6 / 1e6;
		s_centre_set = true;
		s_centre_fixed = true;
	}
	find_style();
	lvgl_port_lock(0);
	lv_obj_t *scr = lv_screen_active();
	lv_obj_set_style_bg_color(scr, lv_color_hex(COL_BG), 0);
	build_scope(scr);
	build_panel(scr);
	lv_timer_create(refresh, 1000, NULL);
	lvgl_port_unlock();
}
