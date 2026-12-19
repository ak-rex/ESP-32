#pragma once

#include <stdbool.h>
#include <stddef.h>

#define WIFI_MAX_APS 20

typedef enum {
	WIFI_OFF,
	WIFI_NOT_SET,
	WIFI_CONNECTING,
	WIFI_UP,
	WIFI_FAILED,
} wifi_state_t;

typedef struct {
	char ssid[33];
	int rssi;
	bool secure;
} wifi_ap_t;

typedef struct {
	wifi_state_t state;
	char ssid[33];
	char ip[16];
	int rssi;
	char why[48];
} wifi_info_t;

void wifi_start(void);
void wifi_info(wifi_info_t *out);
bool wifi_up(void);
bool wifi_time_ok(void);
void wifi_scan(void);
int wifi_scan_results(wifi_ap_t *out, int max, bool *busy, unsigned *gen);
void wifi_join(const char *ssid, const char *pass);
void wifi_forget(void);
