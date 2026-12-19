#include <stdio.h>
#include <string.h>
#include <time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_wifi.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "sdcard.h"
#include "wifi.h"

#define WIFI_TXT SDCARD_MOUNT "/wifi.txt"
#define NVS_NS "wifi"
#define RETRY_MS 10000

typedef enum {
	CMD_CONNECT,
	CMD_JOIN,
	CMD_SCAN,
	CMD_FORGET,
	CMD_SCAN_DONE,
	CMD_LOST,
} cmd_t;

static const char *TAG = "wifi";
static SemaphoreHandle_t s_lock;
static QueueHandle_t s_cmds;
static wifi_info_t s_info;
static char s_ssid[33];
static char s_pass[65];
static char s_new_ssid[33];
static char s_new_pass[65];
static wifi_ap_t s_aps[WIFI_MAX_APS];
static int s_naps;
static bool s_scanning;
static unsigned s_scan_gen;
static bool s_sntp;
static bool s_started;
static esp_netif_t *s_netif;

static void set_state(wifi_state_t st, const char *why)
{
	xSemaphoreTake(s_lock, portMAX_DELAY);
	s_info.state = st;
	snprintf(s_info.why, sizeof(s_info.why), "%s", why ? why : "");
	if (st != WIFI_UP) {
		s_info.ip[0] = 0;
		s_info.rssi = 0;
	}
	xSemaphoreGive(s_lock);
}

static void post(cmd_t c)
{
	if (s_cmds)
		xQueueSend(s_cmds, &c, 0);
}

static const char *reason_text(int r)
{
	switch (r) {
	case WIFI_REASON_NO_AP_FOUND:
		return "network not found";
	case WIFI_REASON_AUTH_FAIL:
	case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
	case WIFI_REASON_HANDSHAKE_TIMEOUT:
		return "wrong password?";
	case WIFI_REASON_ASSOC_FAIL:
		return "couldn't join";
	default:
		return "connection lost";
	}
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
	if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
		wifi_event_sta_disconnected_t *d = data;
		ESP_LOGW(TAG, "disconnected, reason %d", d->reason);
		set_state(WIFI_FAILED, reason_text(d->reason));
		post(CMD_LOST);
	} else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED) {
		ESP_LOGI(TAG, "joined, waiting for an address");
	} else if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
		post(CMD_SCAN_DONE);
	} else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
		ip_event_got_ip_t *e = data;
		xSemaphoreTake(s_lock, portMAX_DELAY);
		snprintf(s_info.ip, sizeof(s_info.ip), IPSTR, IP2STR(&e->ip_info.ip));
		s_info.state = WIFI_UP;
		s_info.why[0] = 0;
		xSemaphoreGive(s_lock);
		ESP_LOGI(TAG, "up: %s", s_info.ip);
		if (!s_sntp) {
			esp_sntp_config_t c = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
			s_sntp = esp_netif_sntp_init(&c) == ESP_OK;
		}
	}
}

static void trim(char *s)
{
	size_t n = strlen(s);
	while (n && (s[n - 1] == '\n' || s[n - 1] == '\r'))
		s[--n] = 0;
}

static void save_creds(void)
{
	nvs_handle_t h;
	if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK)
		return;
	nvs_set_str(h, "ssid", s_ssid);
	nvs_set_str(h, "pass", s_pass);
	nvs_commit(h);
	nvs_close(h);
}

static void load_creds(void)
{
	FILE *f = sdcard_mounted() ? fopen(WIFI_TXT, "r") : NULL;
	if (f) {
		char a[64] = "", b[96] = "";
		if (fgets(a, sizeof(a), f) && a[0]) {
			if (!fgets(b, sizeof(b), f))
				b[0] = 0;
			trim(a);
			trim(b);
			if (a[0] && strlen(a) < sizeof(s_ssid) && strlen(b) < sizeof(s_pass)) {
				memcpy(s_ssid, a, strlen(a) + 1);
				memcpy(s_pass, b, strlen(b) + 1);
				save_creds();
				ESP_LOGI(TAG, "network from %s: %s", WIFI_TXT, s_ssid);
			}
		}
		fclose(f);
		if (s_ssid[0])
			return;
	}
	nvs_handle_t h;
	if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK)
		return;
	size_t n = sizeof(s_ssid);
	if (nvs_get_str(h, "ssid", s_ssid, &n) != ESP_OK)
		s_ssid[0] = 0;
	n = sizeof(s_pass);
	if (nvs_get_str(h, "pass", s_pass, &n) != ESP_OK)
		s_pass[0] = 0;
	nvs_close(h);
}

static void do_connect(void)
{
	xSemaphoreTake(s_lock, portMAX_DELAY);
	snprintf(s_info.ssid, sizeof(s_info.ssid), "%s", s_ssid);
	xSemaphoreGive(s_lock);
	if (!s_ssid[0]) {
		set_state(WIFI_NOT_SET, "no network set");
		return;
	}
	uint8_t mac[6] = {0}, have[6] = {0};
	if (s_netif && esp_wifi_get_mac(WIFI_IF_STA, mac) == ESP_OK && (mac[0] | mac[1] | mac[2] | mac[3] | mac[4] | mac[5]) &&
		esp_netif_get_mac(s_netif, have) == ESP_OK && memcmp(mac, have, 6) != 0) {
		esp_netif_set_mac(s_netif, mac);
		ESP_LOGI(TAG, "address %02x:%02x:%02x:%02x:%02x:%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
	}
	wifi_config_t c = {0};
	memcpy(c.sta.ssid, s_ssid, strlen(s_ssid));
	memcpy(c.sta.password, s_pass, strlen(s_pass));
	c.sta.threshold.authmode = s_pass[0] ? WIFI_AUTH_WPA_PSK : WIFI_AUTH_OPEN;
	c.sta.pmf_cfg.capable = true;
	esp_wifi_disconnect();
	esp_err_t e = esp_wifi_set_config(WIFI_IF_STA, &c);
	if (e == ESP_OK)
		e = esp_wifi_connect();
	if (e != ESP_OK) {
		ESP_LOGW(TAG, "connect: %s", esp_err_to_name(e));
		set_state(WIFI_FAILED, "couldn't start joining");
		return;
	}
	set_state(WIFI_CONNECTING, NULL);
}

static void scan_done(void)
{
	uint16_t n = 0;
	esp_wifi_scan_get_ap_num(&n);
	wifi_ap_record_t *rec = n ? calloc(n, sizeof(*rec)) : NULL;
	if (rec && esp_wifi_scan_get_ap_records(&n, rec) != ESP_OK)
		n = 0;
	xSemaphoreTake(s_lock, portMAX_DELAY);
	s_naps = 0;
	for (int i = 0; rec && i < n && s_naps < WIFI_MAX_APS; i++) {
		const char *ss = (const char *)rec[i].ssid;
		if (!ss[0])
			continue;
		bool dup = false;
		for (int j = 0; j < s_naps; j++)
			if (strcmp(s_aps[j].ssid, ss) == 0)
				dup = true;
		if (dup)
			continue;
		wifi_ap_t *a = &s_aps[s_naps++];
		snprintf(a->ssid, sizeof(a->ssid), "%s", ss);
		a->rssi = rec[i].rssi;
		a->secure = rec[i].authmode != WIFI_AUTH_OPEN;
	}
	s_scanning = false;
	s_scan_gen++;
	int found = s_naps;
	xSemaphoreGive(s_lock);
	free(rec);
	ESP_LOGI(TAG, "scan: %u heard, %d networks listed", (unsigned)n, found);
}

static void wifi_task(void *arg)
{
	TickType_t retry_at = 0;
	TickType_t rssi_at = 0;
	for (;;) {
		cmd_t c;
		if (xQueueReceive(s_cmds, &c, pdMS_TO_TICKS(1000)) == pdTRUE) {
			switch (c) {
			case CMD_CONNECT:
				retry_at = 0;
				do_connect();
				break;
			case CMD_JOIN:
				xSemaphoreTake(s_lock, portMAX_DELAY);
				memcpy(s_ssid, s_new_ssid, sizeof(s_ssid));
				memcpy(s_pass, s_new_pass, sizeof(s_pass));
				xSemaphoreGive(s_lock);
				save_creds();
				retry_at = 0;
				do_connect();
				break;
			case CMD_SCAN:
				esp_err_t se = esp_wifi_scan_start(NULL, false);
				if (se != ESP_OK)
					ESP_LOGW(TAG, "scan start: %s", esp_err_to_name(se));
				if (se != ESP_OK) {
					xSemaphoreTake(s_lock, portMAX_DELAY);
					s_scanning = false;
					s_scan_gen++;
					xSemaphoreGive(s_lock);
				}
				break;
			case CMD_SCAN_DONE:
				scan_done();
				break;
			case CMD_FORGET:
				s_ssid[0] = s_pass[0] = 0;
				save_creds();
				retry_at = 0;
				esp_wifi_disconnect();
				set_state(WIFI_NOT_SET, "no network set");
				break;
			case CMD_LOST:
				if (s_ssid[0])
					retry_at = xTaskGetTickCount() + pdMS_TO_TICKS(RETRY_MS);
				break;
			}
		}
		TickType_t now = xTaskGetTickCount();
		if (retry_at && (int32_t)(now - retry_at) >= 0) {
			retry_at = 0;
			do_connect();
		}
		if (wifi_up() && (int32_t)(now - rssi_at) >= 0) {
			wifi_ap_record_t ap;
			if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
				xSemaphoreTake(s_lock, portMAX_DELAY);
				s_info.rssi = ap.rssi;
				xSemaphoreGive(s_lock);
			}
			rssi_at = now + pdMS_TO_TICKS(5000);
		}
	}
}

void wifi_start(void)
{
	s_lock = xSemaphoreCreateMutex();
	s_info.state = WIFI_OFF;
	snprintf(s_info.why, sizeof(s_info.why), "starting");
	ESP_ERROR_CHECK(esp_netif_init());
	ESP_ERROR_CHECK(esp_event_loop_create_default());
	esp_err_t e = nvs_flash_init();
	if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
		nvs_flash_erase();
		e = nvs_flash_init();
	}
	if (e != ESP_OK) {
		ESP_LOGE(TAG, "nvs: %s", esp_err_to_name(e));
		set_state(WIFI_OFF, "no settings storage");
		return;
	}
	s_netif = esp_netif_create_default_wifi_sta();
	wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
	e = esp_wifi_init(&cfg);
	if (e != ESP_OK) {
		ESP_LOGE(TAG, "init: %s (is the C6 link up?)", esp_err_to_name(e));
		set_state(WIFI_OFF, "C6 not answering");
		return;
	}
	esp_wifi_set_storage(WIFI_STORAGE_RAM);
	esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL);
	esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL);
	esp_wifi_set_mode(WIFI_MODE_STA);
	e = esp_wifi_start();
	if (e != ESP_OK) {
		ESP_LOGE(TAG, "start: %s", esp_err_to_name(e));
		set_state(WIFI_OFF, "C6 not answering");
		return;
	}
	load_creds();
	s_cmds = xQueueCreate(8, sizeof(cmd_t));
	s_started = true;
	if (xTaskCreatePinnedToCore(wifi_task, "wifi", 6144, NULL, 4, NULL, 0) != pdPASS) {
		ESP_LOGE(TAG, "no memory for the wifi task");
		set_state(WIFI_OFF, "out of memory");
		s_started = false;
		return;
	}
	post(CMD_CONNECT);
	if (!s_ssid[0])
		wifi_scan();
}

void wifi_info(wifi_info_t *out)
{
	if (!s_lock) {
		memset(out, 0, sizeof(*out));
		return;
	}
	xSemaphoreTake(s_lock, portMAX_DELAY);
	*out = s_info;
	xSemaphoreGive(s_lock);
}

bool wifi_up(void)
{
	return s_lock && s_info.state == WIFI_UP;
}

bool wifi_time_ok(void)
{
	time_t now = time(NULL);
	struct tm tm;
	gmtime_r(&now, &tm);
	return tm.tm_year + 1900 >= 2025;
}

void wifi_scan(void)
{
	if (!s_started)
		return;
	xSemaphoreTake(s_lock, portMAX_DELAY);
	bool busy = s_scanning;
	s_scanning = true;
	xSemaphoreGive(s_lock);
	if (!busy)
		post(CMD_SCAN);
}

int wifi_scan_results(wifi_ap_t *out, int max, bool *busy, unsigned *gen)
{
	if (!s_lock) {
		*busy = false;
		*gen = 0;
		return 0;
	}
	xSemaphoreTake(s_lock, portMAX_DELAY);
	int n = s_naps < max ? s_naps : max;
	memcpy(out, s_aps, (size_t)n * sizeof(wifi_ap_t));
	*busy = s_scanning;
	*gen = s_scan_gen;
	xSemaphoreGive(s_lock);
	return n;
}

void wifi_join(const char *ssid, const char *pass)
{
	if (!s_started)
		return;
	xSemaphoreTake(s_lock, portMAX_DELAY);
	snprintf(s_new_ssid, sizeof(s_new_ssid), "%s", ssid);
	snprintf(s_new_pass, sizeof(s_new_pass), "%s", pass ? pass : "");
	xSemaphoreGive(s_lock);
	post(CMD_JOIN);
}

void wifi_forget(void)
{
	post(CMD_FORGET);
}
