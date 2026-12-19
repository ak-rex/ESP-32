#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "esp_lvgl_port.h"
#include "rtl-sdr.h"
#include "rtlsdr_usb.h"
#include "adsb.h"
#include "beast.h"
#include "details.h"
#include "tiles.h"
#include "display.h"
#include "sdcard.h"
#include "settings_ui.h"
#include "shot.h"
#include "ui.h"
#include "wifi.h"
#include "wifi_ui.h"

#define ADSB_FREQ_HZ 1090000000
#define SAMPLE_RATE 2000000
#define BUF_NUM 12
#define BUF_LEN (64 * 1024)
#define BENCH_FRAMES 100
#define DEMO_PLANES 9
#define DEMO_LAT 28.0
#define DEMO_LON -81.5
#define AGENT "adsb-radar-crowpanel/" VERSION " (+https://github.com/ak-rex)"

static const char *TAG = "adsb";
static rtlsdr_dev_t *s_dev;
static adsb_ctx_t s_adsb;
static SemaphoreHandle_t s_adsb_lock;
static bool s_from_net;
static char s_source[64] = "waiting for RTL-SDR on USB-C";
static volatile bool s_streaming;

static volatile uint64_t s_bytes;
static volatile uint32_t s_blocks;
static volatile uint32_t s_short;
static volatile uint64_t s_decode_us;

static int s_gains[64];
static volatile int s_gain_count;
static volatile int s_gain_idx = -1;
static volatile bool s_gain_dirty;

static int64_t now_ms(void)
{
	return esp_timer_get_time() / 1000;
}

static void on_samples(unsigned char *buf, uint32_t len, void *ctx)
{
	if (s_gain_dirty && s_dev) {
		s_gain_dirty = false;
		int g = s_gains[s_gain_idx];
		int r = rtlsdr_set_tuner_gain(s_dev, g);
		ESP_LOGI(TAG, "gain %.1f dB -> %d", g / 10.0, r);
	}
	int64_t t0 = esp_timer_get_time();
	xSemaphoreTake(s_adsb_lock, portMAX_DELAY);
	adsb_feed_iq(&s_adsb, buf, len, now_ms());
	xSemaphoreGive(s_adsb_lock);
	s_decode_us += esp_timer_get_time() - t0;
	if (len != BUF_LEN)
		s_short++;
	s_bytes += len;
	s_blocks++;
}

static void gain_step(int step)
{
	int n = s_gain_count;
	if (n <= 0 || s_gain_idx < 0)
		return;
	int i = s_gain_idx + step;
	if (i < 0)
		i = 0;
	if (i > n - 1)
		i = n - 1;
	if (i == s_gain_idx)
		return;
	s_gain_idx = i;
	s_gain_dirty = true;
}

static int demo_planes(ui_plane_t *out, int max)
{
	static const char *calls[DEMO_PLANES] = {"DEMO101", "DEMO202", "DEMO303", "DEMO404", "DEMO505", "DEMO606", "DEMO707", "DEMO808", ""};
	double t = esp_timer_get_time() / 1e6;
	int n = 0;

	for (int i = 0; i < DEMO_PLANES && n < max; i++) {
		ui_plane_t *p = &out[n++];
		memset(p, 0, sizeof(*p));
		double r = CONFIG_ADSB_RANGE_NM * (0.15 + 0.1 * i);
		double w = (i % 2 ? 1 : -1) * (0.004 + 0.0015 * i);
		double a = i * 0.7 + w * t;
		double dx = r * sin(a), dy = r * cos(a);
		p->icao = 0xD00000 + i;
		snprintf(p->callsign, sizeof(p->callsign), "%s", calls[i]);
		p->has_pos = true;
		p->lat = DEMO_LAT + dy / 60.0;
		p->lon = DEMO_LON + dx / (60.0 * cos(DEMO_LAT * M_PI / 180.0));
		p->has_alt = true;
		p->altitude_ft = 4000 + i * 4000;
		p->has_vel = true;
		p->speed_kt = fabs(w) * r * 3600.0;
		double trk = atan2(cos(a), -sin(a)) * 180.0 / M_PI;
		if (w < 0)
			trk += 180.0;
		p->track_deg = fmod(trk + 360.0, 360.0);
	}
	return n;
}

static int snapshot(ui_plane_t *out, int max, ui_status_t *st)
{
	static uint64_t last_bytes;
	static uint64_t last_us;
	static uint32_t last_frames;
	static int64_t last_t;
	int64_t t = esp_timer_get_time();
	double secs = last_t ? (t - last_t) / 1e6 : 1.0;
	int n = 0;

	memset(st, 0, sizeof(*st));
	bool feed = beast_in_up();
	if (feed && s_streaming) {
		snprintf(st->source, sizeof(st->source), "%.36s + Beast feed", s_source);
	} else if (feed) {
		char f[80];
		beast_in_status(f, sizeof(f));
		snprintf(st->source, sizeof(st->source), "Beast feed %.52s", f);
	} else {
		snprintf(st->source, sizeof(st->source), "%s", s_source);
	}
	st->streaming = s_streaming;
	if (s_streaming && s_gain_count > 0 && s_gain_idx >= 0) {
		st->has_gain = true;
		st->gain_db = s_gains[s_gain_idx] / 10.0;
	}
	uint64_t b = s_bytes, us = s_decode_us;
	st->msps = (b - last_bytes) / 2.0 / secs / 1e6;
	st->decode_cpu = (int)((us - last_us) / (secs * 1e6) * 100.0);
	last_bytes = b;
	last_us = us;
	last_t = t;

	xSemaphoreTake(s_adsb_lock, portMAX_DELAY);
	adsb_expire(&s_adsb, now_ms());
	int64_t now = now_ms();
	for (int i = 0; i < ADSB_MAX_AIRCRAFT && n < max; i++) {
		adsb_aircraft_t *a = &s_adsb.aircraft[i];
		if (!a->used)
			continue;
		ui_plane_t *p = &out[n++];
		p->icao = a->icao;
		memcpy(p->callsign, a->callsign, sizeof(p->callsign));
		p->has_alt = a->has_alt;
		p->altitude_ft = a->altitude_ft;
		p->has_pos = a->has_pos;
		p->lat = a->lat;
		p->lon = a->lon;
		p->has_vel = a->has_vel;
		p->speed_kt = a->speed_kt;
		p->track_deg = a->track_deg;
		p->vrate_fpm = a->vrate_fpm;
		p->age_s = (int)((now - a->last_ms) / 1000);
		p->messages = a->messages;
		memcpy(p->category, a->category, sizeof(p->category));
		p->has_gnss_alt = a->has_gnss_alt;
		p->gnss_alt_ft = a->gnss_alt_ft;
		p->has_squawk = a->has_squawk;
		p->squawk = a->squawk;
		p->emergency = a->emergency;
		p->has_airspeed = a->has_airspeed;
		p->airspeed_kt = a->airspeed_kt;
		p->tas = a->tas;
		p->has_heading = a->has_heading;
		p->heading_deg = a->heading_deg;
		p->has_nav_alt = a->has_nav_alt;
		p->nav_alt_ft = a->nav_alt_ft;
		p->has_nav_hdg = a->has_nav_hdg;
		p->nav_hdg_deg = a->nav_hdg_deg;
		p->has_qnh = a->has_qnh;
		p->qnh_hpa = a->qnh_hpa;
		p->has_nav_modes = a->has_nav_modes;
		p->nav_modes = a->nav_modes;
		p->has_rssi = a->signal > 0;
		p->rssi_db = a->signal > 0 ? 10.0 * log10(a->signal / ADSB_FULL_SCALE) : 0;
	}
	uint32_t frames = s_adsb.stats.crc_ok;
	xSemaphoreGive(s_adsb_lock);
	st->frames_total = frames;
	st->frames_per_s = (uint32_t)((frames - last_frames) / secs);
	last_frames = frames;

	wifi_info_t w;
	wifi_info(&w);
	st->has_net = true;
	st->net_up = w.state == WIFI_UP;
	switch (w.state) {
	case WIFI_UP:
		snprintf(st->net, sizeof(st->net), "%s", w.ssid);
		break;
	case WIFI_CONNECTING:
		snprintf(st->net, sizeof(st->net), "joining...");
		break;
	case WIFI_FAILED:
		snprintf(st->net, sizeof(st->net), "Wi-Fi: retrying");
		break;
	case WIFI_NOT_SET:
		snprintf(st->net, sizeof(st->net), "Wi-Fi: set up");
		break;
	default:
		snprintf(st->net, sizeof(st->net), "Wi-Fi off");
		break;
	}

	if (!s_streaming && !feed && n == 0 && CONFIG_ADSB_DEMO_TRAFFIC) {
		st->demo = true;
		n = demo_planes(out, max);
	}
	return n;
}

static void on_frame(const uint8_t *msg, int bits, void *arg)
{
	const adsb_ctx_t *ctx = arg;
	if (!s_from_net)
		beast_frame(msg, bits, ctx->cur_signal);
}

static void feed_frame(const uint8_t *msg, int bits, uint8_t sig)
{
	double level = sig / 255.0;
	xSemaphoreTake(s_adsb_lock, portMAX_DELAY);
	s_from_net = true;
	s_adsb.cur_signal = level * level * ADSB_FULL_SCALE;
	adsb_handle_frame(&s_adsb, msg, bits, now_ms());
	s_from_net = false;
	xSemaphoreGive(s_adsb_lock);
}

static void stats_task(void *arg)
{
	uint64_t last_bytes = 0;
	uint64_t last_decode = 0;
	int64_t last_t = esp_timer_get_time();
	int tick = 0;

	for (;;) {
		vTaskDelay(pdMS_TO_TICKS(1000));
		int64_t t = esp_timer_get_time();
		uint64_t b = s_bytes;
		uint64_t d = s_decode_us;
		double secs = (t - last_t) / 1e6;
		if (!shot_busy() && (b != last_bytes || tick % 10 == 0)) {
			adsb_stats_t st = s_adsb.stats;
			printf("STREAM: %.2f MB/s (%.3f MS/s of %.3f) blocks=%lu short=%lu decode_cpu=%.0f%% frames=%lu fixed=%lu positions=%lu heap_int=%u psram=%u\n",
				(b - last_bytes) / secs / 1e6, (b - last_bytes) / 2.0 / secs / 1e6, SAMPLE_RATE / 1e6,
				(unsigned long)s_blocks, (unsigned long)s_short, (d - last_decode) / (secs * 1e6) * 100.0,
				(unsigned long)st.crc_ok, (unsigned long)st.fixed, (unsigned long)st.positions,
				(unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
		}
		last_bytes = b;
		last_decode = d;
		last_t = t;
		tick++;
	}
}

static uint32_t s_rng = 0x1090u;

static uint32_t xorshift(void)
{
	s_rng ^= s_rng << 13;
	s_rng ^= s_rng >> 17;
	s_rng ^= s_rng << 5;
	return s_rng;
}

static void bench_put(uint8_t *iq, size_t idx, int amp)
{
	uint32_t r = xorshift();
	int ni = (int)(r % 9) - 4;
	int nq = (int)((r >> 8) % 9) - 4;
	int i = 127 + amp + ni;
	int q = 127 + nq;
	iq[2 * idx] = (uint8_t)(i < 0 ? 0 : i > 255 ? 255 : i);
	iq[2 * idx + 1] = (uint8_t)(q < 0 ? 0 : q > 255 ? 255 : q);
}

static void bench(void)
{
	static const uint8_t frames[4][14] = {
		{0x8D, 0x48, 0x40, 0xD6, 0x20, 0x2C, 0xC3, 0x71, 0xC3, 0x2C, 0xE0, 0x57, 0x60, 0x98},
		{0x8D, 0x40, 0x62, 0x1D, 0x58, 0xC3, 0x86, 0x43, 0x5C, 0xC4, 0x12, 0x69, 0x2A, 0xD6},
		{0x8D, 0x40, 0x62, 0x1D, 0x58, 0xC3, 0x82, 0xD6, 0x90, 0xC8, 0xAC, 0x28, 0x63, 0xA7},
		{0x8D, 0x48, 0x50, 0x20, 0x99, 0x44, 0x09, 0x94, 0x08, 0x38, 0x17, 0x5B, 0x28, 0x4F},
	};
	static const int pre[ADSB_PREAMBLE_SAMPLES] = {1, 0, 1, 0, 0, 0, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0};
	size_t samples = SAMPLE_RATE;
	uint8_t *iq = heap_caps_malloc(samples * 2, MALLOC_CAP_SPIRAM);

	if (!iq) {
		ESP_LOGE(TAG, "bench: no PSRAM");
		return;
	}
	s_rng = esp_random() | 1u;
	for (size_t s = 0; s < samples; s++) {
		bench_put(iq, s, 0);
		if ((s & 0x3FFFF) == 0)
			vTaskDelay(1);
	}
	size_t spacing = samples / (BENCH_FRAMES + 1);
	for (int f = 0; f < BENCH_FRAMES; f++) {
		size_t at = spacing * (f + 1);
		const uint8_t *m = frames[f % 4];
		for (int s = 0; s < ADSB_PREAMBLE_SAMPLES; s++)
			bench_put(iq, at + s, pre[s] ? 60 : 0);
		for (int b = 0; b < ADSB_LONG_BITS; b++) {
			int bit = (m[b >> 3] >> (7 - (b & 7))) & 1;
			bench_put(iq, at + ADSB_PREAMBLE_SAMPLES + 2 * b, bit ? 60 : 0);
			bench_put(iq, at + ADSB_PREAMBLE_SAMPLES + 2 * b + 1, bit ? 0 : 60);
		}
	}
	adsb_ctx_t *ctx = heap_caps_malloc(sizeof(adsb_ctx_t), MALLOC_CAP_SPIRAM);
	if (!ctx) {
		heap_caps_free(iq);
		return;
	}
	adsb_init(ctx);
	int64_t us = 0;
	for (size_t off = 0; off < samples * 2; off += BUF_LEN) {
		size_t n = samples * 2 - off < BUF_LEN ? samples * 2 - off : BUF_LEN;
		int64_t t0 = esp_timer_get_time();
		adsb_feed_iq(ctx, iq + off, n, now_ms());
		us += esp_timer_get_time() - t0;
		vTaskDelay(1);
	}
	ESP_LOGI(TAG, "BENCH: 1.000 s of 2 MS/s decoded in %lld ms (%.0f%% of one core), %lu of %d frames, crc_bad %lu, preambles %lu",
		(long long)(us / 1000), us / 1e4, (unsigned long)ctx->stats.crc_ok, BENCH_FRAMES,
		(unsigned long)ctx->stats.crc_bad, (unsigned long)ctx->stats.preambles);
	heap_caps_free(ctx);
	heap_caps_free(iq);
}

static void sdr_task(void *arg)
{
	char manufact[256], product[256], serial[256];
	static const char *tuners[] = {"unknown", "E4000", "FC0012", "FC0013", "FC2580", "R820T", "R828D"};

	bench();
	for (;;) {
		ESP_LOGI(TAG, "waiting for an RTL-SDR on the USB-C OTG port");
		snprintf(s_source, sizeof(s_source), "waiting for RTL-SDR on USB-C");
		while (!rtlsdr_usb_wait_device(pdMS_TO_TICKS(5000)))
			ESP_LOGI(TAG, "no USB device yet");
		ESP_LOGI(TAG, "usb device %04x:%04x speed=%d (2=high)", rtlsdr_usb_vid(), rtlsdr_usb_pid(), rtlsdr_usb_speed());

		uint32_t count = rtlsdr_get_device_count();
		if (count == 0) {
			ESP_LOGE(TAG, "device is not a known RTL2832U dongle");
			snprintf(s_source, sizeof(s_source), "USB %04x:%04x is not an RTL-SDR", rtlsdr_usb_vid(), rtlsdr_usb_pid());
			vTaskDelay(pdMS_TO_TICKS(5000));
			continue;
		}
		ESP_LOGI(TAG, "found %s", rtlsdr_get_device_name(0));
		if (rtlsdr_open(&s_dev, 0) != 0) {
			ESP_LOGE(TAG, "rtlsdr_open failed");
			snprintf(s_source, sizeof(s_source), "RTL-SDR open failed");
			vTaskDelay(pdMS_TO_TICKS(5000));
			continue;
		}
		rtlsdr_get_usb_strings(s_dev, manufact, product, serial);
		int tt = rtlsdr_get_tuner_type(s_dev);
		ESP_LOGI(TAG, "manufacturer='%s' product='%s' serial='%s' tuner=%d", manufact, product, serial, tt);

		int r = rtlsdr_set_sample_rate(s_dev, SAMPLE_RATE);
		ESP_LOGI(TAG, "set_sample_rate %d -> %d (actual %lu)", SAMPLE_RATE, r, (unsigned long)rtlsdr_get_sample_rate(s_dev));
		r = rtlsdr_set_center_freq(s_dev, ADSB_FREQ_HZ);
		ESP_LOGI(TAG, "set_center_freq %d -> %d (actual %lu)", ADSB_FREQ_HZ, r, (unsigned long)rtlsdr_get_center_freq(s_dev));
		int ng = rtlsdr_get_tuner_gains(s_dev, NULL);
		if (ng > 64)
			ng = 0;
		if (ng > 0)
			ng = rtlsdr_get_tuner_gains(s_dev, s_gains);
		if (ng > 0) {
			if (s_gain_idx < 0 || s_gain_idx > ng - 1)
				s_gain_idx = ng - 1;
			s_gain_count = ng;
			s_gain_dirty = false;
			rtlsdr_set_tuner_gain_mode(s_dev, 1);
			r = rtlsdr_set_tuner_gain(s_dev, s_gains[s_gain_idx]);
			ESP_LOGI(TAG, "%d gain steps, set %.1f dB -> %d", ng, s_gains[s_gain_idx] / 10.0, r);
		} else {
			s_gain_count = 0;
		}
		snprintf(s_source, sizeof(s_source), "%.24s %s, 1090 MHz", product[0] ? product : "RTL-SDR",
			tt >= 0 && tt < 7 ? tuners[tt] : "?");
		rtlsdr_reset_buffer(s_dev);
		ESP_LOGI(TAG, "streaming %d x %d byte buffers", BUF_NUM, BUF_LEN);
		s_streaming = true;
		r = rtlsdr_read_async(s_dev, on_samples, NULL, BUF_NUM, BUF_LEN);
		s_streaming = false;
		ESP_LOGW(TAG, "read_async ended (%d)", r);
		rtlsdr_close(s_dev);
		s_dev = NULL;
		vTaskDelay(pdMS_TO_TICKS(2000));
	}
}

void app_main(void)
{
	s_adsb_lock = xSemaphoreCreateMutex();
	adsb_init(&s_adsb);
	s_adsb.on_frame = on_frame;
	s_adsb.on_frame_arg = &s_adsb;
	sdcard_mount();
	display_start();
	ui_config_t cfg = {
		.range_nm = CONFIG_ADSB_RANGE_NM,
		.home_set = CONFIG_ADSB_HOME_LAT_E6 != 0 || CONFIG_ADSB_HOME_LON_E6 != 0,
		.home_lat = CONFIG_ADSB_HOME_LAT_E6 / 1e6,
		.home_lon = CONFIG_ADSB_HOME_LON_E6 / 1e6,
		.settings_open = settings_ui_open,
		.tile_source = tiles_source,
		.tile_carto = tiles_carto,
		.tile_want = tiles_want,
		.tile_landed = tiles_landed,
	};
	snprintf(cfg.maps_dir, sizeof(cfg.maps_dir), "%s/maps", SDCARD_MOUNT);
	snprintf(cfg.style, sizeof(cfg.style), "%s", CONFIG_ADSB_MAP_STYLE);
	tiles_start(AGENT, SDCARD_MOUNT "/maps", SDCARD_MOUNT "/carto-key.txt");
	settings_hooks_t hooks = {
		.app = "adsb-radar " VERSION " for the CrowPanel ESP32-P4",
		.feed_get = beast_in_get,
		.feed_set = beast_in_set,
		.feed_status = beast_in_status,
		.out_get = beast_out_on,
		.out_set = beast_out_set,
		.out_status = beast_out_status,
		.wifi_open = wifi_ui_open,
		.wifi_status = wifi_ui_status,
	};
	settings_ui_init(&hooks);
	lvgl_port_lock(0);
	ui_start(&cfg, snapshot, gain_step);
	lvgl_port_unlock();
	shot_start();
	ESP_ERROR_CHECK(rtlsdr_usb_start());
	wifi_start();
	beast_start(feed_frame);
	details_start(AGENT);
	if (xTaskCreatePinnedToCore(stats_task, "stats", 4096, NULL, 3, NULL, 0) != pdPASS)
		ESP_LOGE(TAG, "no memory for the stats task");
	if (xTaskCreatePinnedToCoreWithCaps(sdr_task, "sdr", 16384, NULL, 8, NULL, 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS)
		ESP_LOGE(TAG, "no memory for the receiver task");
}
