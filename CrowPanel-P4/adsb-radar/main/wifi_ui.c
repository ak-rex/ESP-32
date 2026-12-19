#include <stdio.h>
#include <string.h>
#include "lvgl.h"
#include "wifi.h"
#include "wifi_ui.h"

#define COL_BG 0x050b0d
#define COL_PANEL 0x0a1416
#define COL_RING 0x1d6b55
#define COL_TEXT 0x3dff93
#define COL_DIM 0x2a8a5e
#define COL_SEL 0x40e0ff

static lv_obj_t *s_root;
static lv_obj_t *s_back;
static lv_obj_t *s_status;
static lv_obj_t *s_list;
static lv_obj_t *s_scan_note;
static lv_obj_t *s_net;
static lv_obj_t *s_pass;
static lv_obj_t *s_kb;
static lv_timer_t *s_timer;
static unsigned s_shown_gen = (unsigned)-1;
static char s_pick[33];
static wifi_ap_t s_aps[WIFI_MAX_APS];

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, uint32_t colour)
{
	lv_obj_t *l = lv_label_create(parent);
	lv_obj_set_style_text_font(l, font, 0);
	lv_obj_set_style_text_color(l, lv_color_hex(colour), 0);
	return l;
}

static lv_obj_t *button(lv_obj_t *parent, const char *text, int w, lv_event_cb_t cb)
{
	lv_obj_t *b = lv_button_create(parent);
	lv_obj_set_size(b, w, 40);
	lv_obj_set_style_bg_color(b, lv_color_hex(0x10302a), 0);
	lv_obj_set_style_border_color(b, lv_color_hex(COL_RING), 0);
	lv_obj_set_style_border_width(b, 1, 0);
	lv_obj_set_style_shadow_width(b, 0, 0);
	lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
	lv_obj_t *l = label(b, &lv_font_montserrat_16, COL_TEXT);
	lv_label_set_text(l, text);
	lv_obj_center(l);
	return b;
}

static void close_cb(lv_event_t *e)
{
	(void)e;
	if (s_timer)
		lv_timer_delete(s_timer);
	s_timer = NULL;
	lv_screen_load(s_back);
	lv_obj_delete_async(s_root);
	s_root = NULL;
}

static void scan_cb(lv_event_t *e)
{
	(void)e;
	wifi_scan();
}

static void forget_cb(lv_event_t *e)
{
	(void)e;
	wifi_forget();
}

static void join(void)
{
	if (!s_pick[0])
		return;
	wifi_join(s_pick, lv_textarea_get_text(s_pass));
	lv_textarea_set_text(s_pass, "");
}

static void connect_cb(lv_event_t *e)
{
	(void)e;
	join();
}

static void kb_cb(lv_event_t *e)
{
	if (lv_event_get_code(e) == LV_EVENT_READY)
		join();
}

static void show_cb(lv_event_t *e)
{
	lv_obj_t *cb = lv_event_get_target(e);
	lv_textarea_set_password_mode(s_pass, !lv_obj_has_state(cb, LV_STATE_CHECKED));
}

static void pick_cb(lv_event_t *e)
{
	int i = (int)(intptr_t)lv_event_get_user_data(e);
	snprintf(s_pick, sizeof(s_pick), "%s", s_aps[i].ssid);
	char t[80];
	snprintf(t, sizeof(t), "Network: %s", s_pick);
	lv_label_set_text(s_net, t);
	lv_textarea_set_text(s_pass, "");
}

static void set_text(lv_obj_t *l, const char *text)
{
	if (strcmp(lv_label_get_text(l), text) != 0)
		lv_label_set_text(l, text);
}

void wifi_ui_status(char *buf, size_t len)
{
	wifi_info_t w;
	wifi_info(&w);
	switch (w.state) {
	case WIFI_UP:
		snprintf(buf, len, "connected to %s (%d dBm), IP %s", w.ssid, w.rssi, w.ip);
		break;
	case WIFI_CONNECTING:
		snprintf(buf, len, "joining %s...", w.ssid);
		break;
	case WIFI_FAILED:
		snprintf(buf, len, "%s: %s, trying again", w.ssid, w.why);
		break;
	case WIFI_NOT_SET:
		snprintf(buf, len, "no network set: pick one, type the password, Connect");
		break;
	default:
		snprintf(buf, len, "off: %s", w.why);
		break;
	}
}

static void update(lv_timer_t *t)
{
	(void)t;
	char buf[200];
	wifi_ui_status(buf, sizeof(buf));
	buf[0] = (char)(buf[0] >= 'a' && buf[0] <= 'z' ? buf[0] - 32 : buf[0]);
	set_text(s_status, buf);

	bool busy;
	unsigned gen;
	int n = wifi_scan_results(s_aps, WIFI_MAX_APS, &busy, &gen);
	set_text(s_scan_note, busy ? "scanning..." : n ? "" : "no networks found yet: tap Scan");
	if (gen == s_shown_gen)
		return;
	s_shown_gen = gen;
	lv_obj_clean(s_list);
	for (int i = 0; i < n; i++) {
		lv_obj_t *b = lv_button_create(s_list);
		lv_obj_set_size(b, LV_PCT(100), 44);
		lv_obj_set_style_bg_color(b, lv_color_hex(0x10302a), 0);
		lv_obj_set_style_border_color(b, lv_color_hex(COL_RING), 0);
		lv_obj_set_style_border_width(b, 1, 0);
		lv_obj_set_style_shadow_width(b, 0, 0);
		lv_obj_add_event_cb(b, pick_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
		lv_obj_t *l = label(b, &lv_font_montserrat_16, COL_TEXT);
		char row[96];
		snprintf(row, sizeof(row), "%s  %s   %d dBm%s", s_aps[i].secure ? LV_SYMBOL_WIFI : LV_SYMBOL_EYE_OPEN, s_aps[i].ssid,
			s_aps[i].rssi, s_aps[i].secure ? "" : "   open");
		lv_label_set_text(l, row);
		lv_obj_set_width(l, LV_PCT(100));
		lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
		lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
	}
}

void wifi_ui_open(void)
{
	if (s_root)
		return;
	s_back = lv_screen_active();
	s_root = lv_obj_create(NULL);
	lv_obj_set_style_bg_color(s_root, lv_color_hex(COL_BG), 0);
	lv_obj_set_style_bg_opa(s_root, LV_OPA_COVER, 0);
	lv_obj_set_style_border_width(s_root, 0, 0);
	lv_obj_set_style_radius(s_root, 0, 0);
	lv_obj_set_style_pad_all(s_root, 0, 0);
	lv_obj_set_scrollable(s_root, false);

	lv_obj_t *title = label(s_root, &lv_font_montserrat_20, COL_TEXT);
	lv_label_set_text(title, LV_SYMBOL_WIFI "  Wi-Fi");
	lv_obj_set_pos(title, 24, 16);
	lv_obj_t *close = button(s_root, LV_SYMBOL_CLOSE "  Close", 130, close_cb);
	lv_obj_set_pos(close, 1024 - 24 - 130, 10);

	s_status = label(s_root, &lv_font_montserrat_16, COL_SEL);
	lv_obj_set_pos(s_status, 24, 56);
	lv_obj_set_width(s_status, 1024 - 48);
	lv_label_set_long_mode(s_status, LV_LABEL_LONG_WRAP);

	s_list = lv_obj_create(s_root);
	lv_obj_set_pos(s_list, 24, 112);
	lv_obj_set_size(s_list, 440, 400);
	lv_obj_set_flex_flow(s_list, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_style_pad_all(s_list, 6, 0);
	lv_obj_set_style_pad_row(s_list, 6, 0);
	lv_obj_set_style_bg_color(s_list, lv_color_hex(COL_PANEL), 0);
	lv_obj_set_style_border_color(s_list, lv_color_hex(COL_RING), 0);
	s_scan_note = label(s_root, &lv_font_montserrat_14, COL_DIM);
	lv_obj_set_pos(s_scan_note, 24, 520);
	lv_obj_t *scan = button(s_root, LV_SYMBOL_REFRESH "  Scan", 140, scan_cb);
	lv_obj_set_pos(scan, 24, 550);
	lv_obj_t *forget = button(s_root, LV_SYMBOL_TRASH "  Forget", 140, forget_cb);
	lv_obj_set_pos(forget, 180, 550);

	s_net = label(s_root, &lv_font_montserrat_16, COL_TEXT);
	lv_obj_set_pos(s_net, 490, 112);
	lv_obj_set_width(s_net, 510);
	lv_label_set_long_mode(s_net, LV_LABEL_LONG_DOT);
	lv_label_set_text(s_net, "Network: tap one on the left");
	s_pass = lv_textarea_create(s_root);
	lv_obj_set_pos(s_pass, 490, 142);
	lv_obj_set_size(s_pass, 360, 44);
	lv_textarea_set_one_line(s_pass, true);
	lv_textarea_set_password_mode(s_pass, true);
	lv_textarea_set_max_length(s_pass, 64);
	lv_textarea_set_placeholder_text(s_pass, "password");
	lv_obj_set_style_text_font(s_pass, &lv_font_montserrat_16, 0);
	lv_obj_t *show = lv_checkbox_create(s_root);
	lv_checkbox_set_text(show, "show");
	lv_obj_set_style_text_color(show, lv_color_hex(COL_DIM), 0);
	lv_obj_set_pos(show, 862, 152);
	lv_obj_add_event_cb(show, show_cb, LV_EVENT_VALUE_CHANGED, NULL);
	lv_obj_t *conn = button(s_root, LV_SYMBOL_OK "  Connect", 160, connect_cb);
	lv_obj_set_pos(conn, 490, 196);

	s_kb = lv_keyboard_create(s_root);
	lv_obj_align(s_kb, LV_ALIGN_TOP_LEFT, 480, 250);
	lv_obj_set_size(s_kb, 530, 340);
	lv_keyboard_set_textarea(s_kb, s_pass);
	lv_obj_add_event_cb(s_kb, kb_cb, LV_EVENT_READY, NULL);

	s_shown_gen = (unsigned)-1;
	s_pick[0] = 0;
	update(NULL);
	s_timer = lv_timer_create(update, 500, NULL);
	lv_screen_load(s_root);
	wifi_scan();
}
