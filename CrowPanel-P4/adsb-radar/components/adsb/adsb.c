#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "adsb.h"

#define CRC_POLY 0xFFF409u

static uint16_t s_square[256];
static uint32_t s_syndrome[ADSB_LONG_BITS];
static bool s_tables_ready;

static const char s_charset[] = "#ABCDEFGHIJKLMNOPQRSTUVWXYZ##### ###############0123456789######";

static uint32_t bits_at(const uint8_t *msg, int start, int len)
{
	uint32_t v = 0;
	for (int i = start; i < start + len; i++)
		v = (v << 1) | ((msg[i >> 3] >> (7 - (i & 7))) & 1);
	return v;
}

uint32_t adsb_crc24(const uint8_t *msg, int bits)
{
	uint32_t crc = 0;
	for (int i = 0; i < bits - 24; i++) {
		uint32_t b = (msg[i >> 3] >> (7 - (i & 7))) & 1;
		uint32_t top = (crc >> 23) & 1;
		crc = (crc << 1) & 0xFFFFFF;
		if (top ^ b)
			crc ^= CRC_POLY;
	}
	return crc;
}

int adsb_frame_bits(const uint8_t *msg)
{
	return (msg[0] & 0x80) ? ADSB_LONG_BITS : ADSB_SHORT_BITS;
}

void adsb_init(adsb_ctx_t *ctx)
{
	memset(ctx, 0, sizeof(*ctx));
	if (!s_tables_ready) {
		for (int i = 0; i < 256; i++) {
			int d = i - 127;
			int v = d * d;
			s_square[i] = (uint16_t)(v > 0x7fff ? 0x7fff : v);
		}
		for (int b = 0; b < ADSB_LONG_BITS; b++) {
			uint8_t m[14] = {0};
			m[b >> 3] = (uint8_t)(0x80 >> (b & 7));
			uint32_t parity = ((uint32_t)m[11] << 16) | ((uint32_t)m[12] << 8) | m[13];
			s_syndrome[b] = adsb_crc24(m, ADSB_LONG_BITS) ^ parity;
		}
		s_tables_ready = true;
	}
}

static adsb_aircraft_t *find_aircraft(adsb_ctx_t *ctx, uint32_t icao, int64_t now_ms, bool create)
{
	adsb_aircraft_t *free_slot = NULL;
	adsb_aircraft_t *oldest = NULL;

	for (int i = 0; i < ADSB_MAX_AIRCRAFT; i++) {
		adsb_aircraft_t *a = &ctx->aircraft[i];
		if (a->used && a->icao == icao)
			return a;
		if (!a->used && !free_slot)
			free_slot = a;
		if (a->used && (!oldest || a->last_ms < oldest->last_ms))
			oldest = a;
	}
	if (!create)
		return NULL;
	adsb_aircraft_t *a = free_slot ? free_slot : oldest;
	memset(a, 0, sizeof(*a));
	a->used = true;
	a->icao = icao;
	a->last_ms = now_ms;
	return a;
}

void adsb_expire(adsb_ctx_t *ctx, int64_t now_ms)
{
	for (int i = 0; i < ADSB_MAX_AIRCRAFT; i++) {
		if (ctx->aircraft[i].used && now_ms - ctx->aircraft[i].last_ms > ADSB_EXPIRE_MS)
			ctx->aircraft[i].used = false;
	}
}

int adsb_cpr_nl(double lat)
{
	double a = fabs(lat);
	if (a < 1e-9)
		return 59;
	if (fabs(a - 87.0) < 1e-9)
		return 2;
	if (a > 87.0)
		return 1;
	double nz = 15.0;
	double c = cos(M_PI / 180.0 * a);
	double t = 1.0 - (1.0 - cos(M_PI / (2.0 * nz))) / (c * c);
	return (int)floor(2.0 * M_PI / acos(t));
}

static double cpr_mod(double a, double b)
{
	double r = fmod(a, b);
	return r < 0 ? r + b : r;
}

bool adsb_cpr_global(uint32_t lat_even, uint32_t lon_even, uint32_t lat_odd, uint32_t lon_odd, bool odd_latest, double *lat, double *lon)
{
	double lat0 = lat_even / 131072.0;
	double lon0 = lon_even / 131072.0;
	double lat1 = lat_odd / 131072.0;
	double lon1 = lon_odd / 131072.0;
	double dlat0 = 360.0 / 60.0;
	double dlat1 = 360.0 / 59.0;
	double j = floor(59.0 * lat0 - 60.0 * lat1 + 0.5);
	double rlat0 = dlat0 * (cpr_mod(j, 60.0) + lat0);
	double rlat1 = dlat1 * (cpr_mod(j, 59.0) + lat1);

	if (rlat0 >= 270.0)
		rlat0 -= 360.0;
	if (rlat1 >= 270.0)
		rlat1 -= 360.0;
	if (rlat0 < -90.0 || rlat0 > 90.0 || rlat1 < -90.0 || rlat1 > 90.0)
		return false;
	if (adsb_cpr_nl(rlat0) != adsb_cpr_nl(rlat1))
		return false;
	double rlat = odd_latest ? rlat1 : rlat0;
	int nl = adsb_cpr_nl(rlat);
	int ni = odd_latest ? nl - 1 : nl;
	if (ni < 1)
		ni = 1;
	double m = floor(lon0 * (nl - 1) - lon1 * nl + 0.5);
	double rlon = (360.0 / ni) * (cpr_mod(m, ni) + (odd_latest ? lon1 : lon0));
	if (rlon >= 180.0)
		rlon -= 360.0;
	*lat = rlat;
	*lon = rlon;
	return true;
}

static void decode_ident(adsb_aircraft_t *a, const uint8_t *me)
{
	char cs[9];
	for (int i = 0; i < 8; i++)
		cs[i] = s_charset[bits_at(me, 8 + i * 6, 6)];
	cs[8] = 0;
	for (int i = 7; i >= 0 && (cs[i] == ' ' || cs[i] == '#'); i--)
		cs[i] = 0;
	memcpy(a->callsign, cs, sizeof(cs));
}

static void decode_position(adsb_ctx_t *ctx, adsb_aircraft_t *a, const uint8_t *me, int tc, int64_t now_ms)
{
	uint32_t alt = bits_at(me, 8, 12);
	if (tc >= 9 && tc <= 18 && alt && (alt & 0x10)) {
		uint32_t n = ((alt & 0xFE0) >> 1) | (alt & 0x0F);
		a->altitude_ft = (int)n * 25 - 1000;
		a->has_alt = true;
	}
	int odd = (int)bits_at(me, 21, 1);
	a->cpr_lat[odd] = bits_at(me, 22, 17);
	a->cpr_lon[odd] = bits_at(me, 39, 17);
	a->cpr_ms[odd] = now_ms;
	if (a->cpr_ms[0] && a->cpr_ms[1] && llabs(a->cpr_ms[0] - a->cpr_ms[1]) <= ADSB_CPR_PAIR_MS) {
		double lat, lon;
		if (adsb_cpr_global(a->cpr_lat[0], a->cpr_lon[0], a->cpr_lat[1], a->cpr_lon[1], odd == 1, &lat, &lon)) {
			a->lat = lat;
			a->lon = lon;
			a->has_pos = true;
			a->pos_ms = now_ms;
			ctx->stats.positions++;
		}
	}
}

static void decode_velocity(adsb_aircraft_t *a, const uint8_t *me)
{
	int st = (int)bits_at(me, 5, 3);
	if (st != 1 && st != 2)
		return;
	int sew = (int)bits_at(me, 13, 1);
	int vew = (int)bits_at(me, 14, 10);
	int sns = (int)bits_at(me, 24, 1);
	int vns = (int)bits_at(me, 25, 10);
	int svr = (int)bits_at(me, 36, 1);
	int vr = (int)bits_at(me, 37, 9);
	if (vew == 0 || vns == 0)
		return;
	double mult = st == 2 ? 4.0 : 1.0;
	double ve = (vew - 1) * mult * (sew ? -1.0 : 1.0);
	double vn = (vns - 1) * mult * (sns ? -1.0 : 1.0);
	a->speed_kt = sqrt(ve * ve + vn * vn);
	double trk = atan2(ve, vn) * 180.0 / M_PI;
	a->track_deg = trk < 0 ? trk + 360.0 : trk;
	a->vrate_fpm = vr ? (vr - 1) * 64 * (svr ? -1 : 1) : 0;
	a->has_vel = true;
}

static int fix_single_bit(uint8_t *msg, uint32_t syndrome)
{
	for (int b = 5; b < ADSB_LONG_BITS; b++) {
		if (s_syndrome[b] == syndrome) {
			msg[b >> 3] ^= (uint8_t)(0x80 >> (b & 7));
			return b;
		}
	}
	return -1;
}

bool adsb_handle_frame(adsb_ctx_t *ctx, const uint8_t *in, int bits, int64_t now_ms)
{
	uint8_t msg[14];
	int df = in[0] >> 3;

	if (bits != ADSB_LONG_BITS || (df != 17 && df != 18))
		return false;
	memcpy(msg, in, sizeof(msg));
	uint32_t parity = ((uint32_t)msg[11] << 16) | ((uint32_t)msg[12] << 8) | msg[13];
	uint32_t syndrome = adsb_crc24(msg, bits) ^ parity;
	if (syndrome != 0) {
		if (fix_single_bit(msg, syndrome) < 0) {
			ctx->stats.crc_bad++;
			return false;
		}
		ctx->stats.fixed++;
	}
	ctx->stats.crc_ok++;
	ctx->stats.df17++;
	if (ctx->on_frame)
		ctx->on_frame(msg, bits, ctx->on_frame_arg);
	uint32_t icao = ((uint32_t)msg[1] << 16) | ((uint32_t)msg[2] << 8) | msg[3];
	adsb_aircraft_t *a = find_aircraft(ctx, icao, now_ms, true);
	const uint8_t *me = &msg[4];
	int tc = me[0] >> 3;
	a->last_ms = now_ms;
	a->messages++;
	if (tc >= 1 && tc <= 4)
		decode_ident(a, me);
	else if ((tc >= 9 && tc <= 18) || (tc >= 20 && tc <= 22))
		decode_position(ctx, a, me, tc, now_ms);
	else if (tc == 19)
		decode_velocity(a, me);
	return true;
}

static bool is_preamble(const uint16_t *m)
{
	if (!(m[0] > m[1] && m[1] < m[2] && m[2] > m[3] && m[3] < m[0] && m[4] < m[0] &&
	      m[5] < m[0] && m[6] < m[0] && m[7] > m[8] && m[8] < m[9] && m[9] > m[6]))
		return false;
	uint32_t high = ((uint32_t)m[0] + m[2] + m[7] + m[9]) / 6;
	if (m[4] >= high || m[5] >= high)
		return false;
	if (m[11] >= high || m[12] >= high || m[13] >= high || m[14] >= high)
		return false;
	return true;
}

static void demod(adsb_ctx_t *ctx, int count, int64_t now_ms)
{
	const uint16_t *mag = ctx->mag;
	int last = count - ADSB_TAIL;
	uint8_t msg[14];

	for (int i = 0; i < last; i++) {
		if (!is_preamble(&mag[i]))
			continue;
		ctx->stats.preambles++;
		const uint16_t *p = &mag[i + ADSB_PREAMBLE_SAMPLES];
		memset(msg, 0, sizeof(msg));
		for (int b = 0; b < ADSB_LONG_BITS; b++) {
			if (p[2 * b] > p[2 * b + 1])
				msg[b >> 3] |= (uint8_t)(0x80 >> (b & 7));
		}
		int bits = adsb_frame_bits(msg);
		if (adsb_handle_frame(ctx, msg, bits, now_ms))
			i += ADSB_PREAMBLE_SAMPLES + bits * 2 - 1;
	}
}

void adsb_feed_iq(adsb_ctx_t *ctx, const uint8_t *iq, size_t len, int64_t now_ms)
{
	size_t samples = len / 2;
	size_t done = 0;

	while (done < samples) {
		size_t n = samples - done;
		if (n > ADSB_MAX_CHUNK)
			n = ADSB_MAX_CHUNK;
		const uint8_t *src = iq + done * 2;
		uint16_t *dst = ctx->mag + ctx->tail_len;
		for (size_t k = 0; k < n; k++)
			dst[k] = (uint16_t)(s_square[src[2 * k]] + s_square[src[2 * k + 1]]);
		int count = ctx->tail_len + (int)n;
		demod(ctx, count, now_ms);
		int keep = count < ADSB_TAIL ? count : ADSB_TAIL;
		memmove(ctx->mag, ctx->mag + count - keep, keep * sizeof(uint16_t));
		ctx->tail_len = keep;
		done += n;
	}
}
