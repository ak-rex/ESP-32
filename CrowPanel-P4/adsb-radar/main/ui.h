#pragma once

#include <stdbool.h>
#include <stdint.h>

#define UI_MAX_PLANES 128

typedef struct {
	uint32_t icao;
	char callsign[9];
	bool has_alt;
	int altitude_ft;
	bool has_pos;
	double lat;
	double lon;
	bool has_vel;
	double speed_kt;
	double track_deg;
	int vrate_fpm;
	int age_s;
} ui_plane_t;

typedef struct {
	char source[64];
	bool demo;
	bool streaming;
	double msps;
	uint32_t frames_per_s;
	uint32_t frames_total;
	int decode_cpu;
	bool has_gain;
	double gain_db;
} ui_status_t;

typedef int (*ui_snapshot_fn)(ui_plane_t *out, int max, ui_status_t *status);
typedef void (*ui_gain_fn)(int step);

void ui_start(ui_snapshot_fn snapshot, ui_gain_fn gain);
