#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "esp_log.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_pthread.h"
#include "esp_heap_caps.h"
#include "miniz.h"
#include "stb_image.h"
#include "sdcard.h"
#include "wifi.h"
#include "details.h"

#define DB_URL "https://github.com/wiedehopf/tar1090-db/raw/refs/heads/csv/aircraft.csv.gz"
#define DB_DIR SDCARD_MOUNT "/adsb"
#define DB_CSV DB_DIR "/aircraft.csv"
#define DB_IDX DB_DIR "/aircraft.idx"
#define DB_CSV_PART DB_DIR "/aircraft.csv.part"
#define DB_IDX_PART DB_DIR "/aircraft.idx.part"
#define DB_MAGIC 0x58424441u
#define DB_STEP 64
#define DB_MAX_AGE (30 * 24 * 3600)
#define DB_MIN_LINES 100000
#define DB_BLOCK_MAX 32768
#define PHOTO_API "https://api.planespotters.net/pub/photos/hex/%06X"
#define CACHE 32
#define RETRY_S 60
#define MAX_BODY (2 * 1024 * 1024)
#define MAX_PIXELS (1024 * 768)
#define HTTP_BUF 8192

typedef struct {
	uint32_t icao;
	uint32_t off;
} db_row_t;

typedef struct {
	uint32_t magic;
	uint32_t count;
	uint32_t size;
	uint32_t stamp;
} db_head_t;

typedef struct {
	details_t d;
	bool used;
	bool pending;
	time_t failed_at;
	uint64_t last_use;
} slot_t;

typedef struct {
	char *data;
	size_t len;
	size_t cap;
} buf_t;

typedef int (*sink_fn)(void *arg, const uint8_t *p, int n);

typedef struct {
	tinfl_decompressor inf;
	uint8_t dict[TINFL_LZ_DICT_SIZE];
	size_t dict_ofs;
	int hstate;
	int hneed;
	uint8_t flags;
	bool done;
	bool bad;
	FILE *out;
	uint32_t written;
	uint32_t lines;
	bool at_start;
	int hexn;
	char hex[8];
	uint32_t line_off;
	db_row_t *rows;
	uint32_t nrows;
	uint32_t cap;
	int64_t total;
	int64_t got;
} gz_t;

static const char *TAG = "details";
static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_wake = PTHREAD_COND_INITIALIZER;
static slot_t s_slots[CACHE];
static uint64_t s_clock;
static uint32_t s_gen;
static char s_agent[128];
static FILE *s_db;
static db_row_t *s_rows;
static uint32_t s_nrows;
static uint32_t s_db_size;
static uint32_t s_db_stamp;
static char *s_block;
static volatile bool s_db_ready;
static char s_db_note[64] = "loading the aircraft database...";

static void set_note(const char *fmt, int v)
{
	pthread_mutex_lock(&s_lock);
	snprintf(s_db_note, sizeof(s_db_note), fmt, v);
	for (int i = 0; i < CACHE; i++) {
		if (s_slots[i].used && !s_db_ready) {
			snprintf(s_slots[i].d.db_note, sizeof(s_slots[i].d.db_note), "%s", s_db_note);
			s_slots[i].d.gen = ++s_gen;
		}
	}
	pthread_mutex_unlock(&s_lock);
}

static int http_get(const char *url, sink_fn sink, void *arg, int timeout_ms, int64_t *length)
{
	esp_http_client_config_t cfg = {
		.url = url,
		.user_agent = s_agent,
		.crt_bundle_attach = esp_crt_bundle_attach,
		.timeout_ms = timeout_ms,
		.buffer_size = HTTP_BUF,
		.buffer_size_tx = 2048,
		.keep_alive_enable = false,
	};
	esp_http_client_handle_t c = esp_http_client_init(&cfg);
	if (!c)
		return -1;
	int code = -1;
	for (int hop = 0; hop < 5; hop++) {
		if (esp_http_client_open(c, 0) != ESP_OK) {
			code = -1;
			break;
		}
		int64_t len = esp_http_client_fetch_headers(c);
		code = esp_http_client_get_status_code(c);
		if (code == 301 || code == 302 || code == 303 || code == 307 || code == 308) {
			esp_http_client_set_redirection(c);
			esp_http_client_close(c);
			continue;
		}
		if (length)
			*length = len;
		break;
	}
	if (code == 200) {
		uint8_t *buf = malloc(HTTP_BUF);
		if (!buf) {
			code = -1;
		} else {
			for (;;) {
				int n = esp_http_client_read(c, (char *)buf, HTTP_BUF);
				if (n < 0) {
					code = -1;
					break;
				}
				if (n == 0) {
					if (!esp_http_client_is_complete_data_received(c))
						code = -1;
					break;
				}
				if (sink(arg, buf, n) != 0) {
					code = -1;
					break;
				}
			}
			free(buf);
		}
	}
	esp_http_client_close(c);
	esp_http_client_cleanup(c);
	return code;
}

static int to_buf(void *arg, const uint8_t *p, int n)
{
	buf_t *b = arg;
	if (b->len + n + 1 > MAX_BODY)
		return -1;
	if (b->len + n + 1 > b->cap) {
		size_t cap = b->cap ? b->cap * 2 : 65536;
		while (cap < b->len + n + 1)
			cap *= 2;
		char *d = realloc(b->data, cap);
		if (!d)
			return -1;
		b->data = d;
		b->cap = cap;
	}
	memcpy(b->data + b->len, p, (size_t)n);
	b->len += (size_t)n;
	b->data[b->len] = 0;
	return 0;
}

static int gz_emit(gz_t *g, const uint8_t *p, size_t n)
{
	if (n && fwrite(p, 1, n, g->out) != n)
		return -1;
	for (size_t i = 0; i < n; i++) {
		char ch = (char)p[i];
		if (g->at_start) {
			if (ch == ';' && g->hexn == 6) {
				g->hex[6] = 0;
				char *e;
				unsigned long v = strtoul(g->hex, &e, 16);
				if (*e == 0) {
					if (g->lines % DB_STEP == 0) {
						if (g->nrows == g->cap) {
							uint32_t cap = g->cap ? g->cap * 2 : 16384;
							db_row_t *r = realloc(g->rows, cap * sizeof(db_row_t));
							if (!r)
								return -1;
							g->rows = r;
							g->cap = cap;
						}
						g->rows[g->nrows].icao = (uint32_t)v;
						g->rows[g->nrows].off = g->line_off;
						g->nrows++;
					}
					g->lines++;
				}
				g->at_start = false;
			} else if (ch == '\n') {
				g->hexn = 0;
			} else if (g->hexn < 6) {
				g->hex[g->hexn++] = ch;
			} else {
				g->at_start = false;
			}
		}
		if (ch == '\n') {
			g->at_start = true;
			g->hexn = 0;
			g->line_off = g->written + (uint32_t)i + 1;
		}
	}
	g->written += (uint32_t)n;
	return 0;
}

static int gz_header(gz_t *g, const uint8_t **p, int *n)
{
	while (*n > 0 && g->hstate >= 0) {
		uint8_t b = **p;
		(*p)++;
		(*n)--;
		switch (g->hstate) {
		case 0:
			if (b != 0x1f)
				return -1;
			g->hstate = 1;
			break;
		case 1:
			if (b != 0x8b)
				return -1;
			g->hstate = 2;
			break;
		case 2:
			if (b != 8)
				return -1;
			g->hstate = 3;
			break;
		case 3:
			g->flags = b;
			g->hneed = 6;
			g->hstate = 4;
			break;
		case 4:
			if (--g->hneed == 0)
				g->hstate = 5;
			break;
		case 5:
			if (g->flags & 4) {
				g->hneed = b;
				g->hstate = 6;
			} else {
				g->hstate = 8;
				(*p)--;
				(*n)++;
			}
			break;
		case 6:
			g->hneed |= b << 8;
			g->hstate = g->hneed ? 7 : 8;
			break;
		case 7:
			if (--g->hneed == 0)
				g->hstate = 8;
			break;
		case 8:
			if (g->flags & 8) {
				if (b == 0)
					g->flags &= (uint8_t)~8;
			} else {
				g->hstate = 9;
				(*p)--;
				(*n)++;
			}
			break;
		case 9:
			if (g->flags & 16) {
				if (b == 0)
					g->flags &= (uint8_t)~16;
			} else {
				g->hstate = 10;
				g->hneed = (g->flags & 2) ? 2 : 0;
				(*p)--;
				(*n)++;
			}
			break;
		case 10:
			if (g->hneed == 0) {
				g->hstate = -1;
				(*p)--;
				(*n)++;
			} else if (--g->hneed == 0) {
				g->hstate = -1;
			}
			break;
		}
	}
	return 0;
}

static int to_gz(void *arg, const uint8_t *p, int n)
{
	gz_t *g = arg;
	int last = (int)(g->total > 0 ? g->got * 100 / g->total : -1);
	g->got += n;
	if (g->hstate >= 0 && gz_header(g, &p, &n) != 0) {
		g->bad = true;
		return -1;
	}
	while (!g->done && (n > 0 || g->hstate < 0)) {
		size_t in = (size_t)n;
		size_t out = TINFL_LZ_DICT_SIZE - g->dict_ofs;
		tinfl_status st = tinfl_decompress(&g->inf, p, &in, g->dict, g->dict + g->dict_ofs, &out, TINFL_FLAG_HAS_MORE_INPUT);
		p += in;
		n -= (int)in;
		if (gz_emit(g, g->dict + g->dict_ofs, out) != 0)
			return -1;
		g->dict_ofs = (g->dict_ofs + out) & (TINFL_LZ_DICT_SIZE - 1);
		if (st == TINFL_STATUS_DONE) {
			g->done = true;
			break;
		}
		if (st < 0) {
			g->bad = true;
			return -1;
		}
		if (st == TINFL_STATUS_NEEDS_MORE_INPUT && n == 0)
			break;
		if (in == 0 && out == 0 && n == 0)
			break;
	}
	int pct = (int)(g->total > 0 ? g->got * 100 / g->total : -1);
	if (pct >= 0 && pct / 5 != last / 5)
		set_note("downloading the aircraft database: %d%%", pct);
	return 0;
}

static bool write_index(const char *path, const db_row_t *rows, uint32_t n, uint32_t size, uint32_t stamp)
{
	FILE *f = fopen(path, "wb");
	if (!f)
		return false;
	db_head_t h = {DB_MAGIC, n, size, stamp};
	bool ok = fwrite(&h, sizeof(h), 1, f) == 1 && fwrite(rows, sizeof(db_row_t), n, f) == n;
	return fclose(f) == 0 && ok;
}

static bool open_db(void)
{
	FILE *f = fopen(DB_IDX, "rb");
	db_head_t h;
	if (!f)
		return false;
	if (fread(&h, sizeof(h), 1, f) != 1 || h.magic != DB_MAGIC || h.count == 0 || h.count > 1000000) {
		fclose(f);
		return false;
	}
	db_row_t *rows = malloc(h.count * sizeof(db_row_t));
	bool ok = rows && fread(rows, sizeof(db_row_t), h.count, f) == h.count;
	fclose(f);
	struct stat st;
	if (ok && (stat(DB_CSV, &st) != 0 || (uint32_t)st.st_size != h.size))
		ok = false;
	FILE *db = ok ? fopen(DB_CSV, "rb") : NULL;
	if (!db) {
		free(rows);
		return false;
	}
	pthread_mutex_lock(&s_lock);
	if (s_db)
		fclose(s_db);
	free(s_rows);
	s_db = db;
	s_rows = rows;
	s_nrows = h.count;
	s_db_size = h.size;
	s_db_stamp = h.stamp;
	pthread_mutex_unlock(&s_lock);
	ESP_LOGI(TAG, "aircraft database: %lu index rows (about %lu aircraft), %lu bytes",
		(unsigned long)h.count, (unsigned long)h.count * DB_STEP, (unsigned long)h.size);
	return true;
}

static bool download_db(void)
{
	gz_t *g = calloc(1, sizeof(gz_t));
	if (!g)
		return false;
	tinfl_init(&g->inf);
	g->at_start = true;
	mkdir(DB_DIR, 0755);
	unlink(DB_CSV_PART);
	g->out = fopen(DB_CSV_PART, "wb");
	if (!g->out) {
		ESP_LOGE(TAG, "can't write %s: %s", DB_CSV_PART, strerror(errno));
		free(g);
		return false;
	}
	setvbuf(g->out, NULL, _IOFBF, 32768);
	ESP_LOGI(TAG, "downloading the aircraft database");
	set_note("downloading the aircraft database...", 0);
	int code = http_get(DB_URL, to_gz, g, 30000, &g->total);
	bool ok = fclose(g->out) == 0 && code == 200 && g->done && !g->bad && g->lines >= DB_MIN_LINES;
	ESP_LOGI(TAG, "download: HTTP %d, %lu bytes in, %lu out, %lu aircraft, %s", code, (unsigned long)g->got,
		(unsigned long)g->written, (unsigned long)g->lines, ok ? "ok" : "failed");
	uint32_t stamp = wifi_time_ok() ? (uint32_t)time(NULL) : 0;
	if (ok)
		ok = write_index(DB_IDX_PART, g->rows, g->nrows, g->written, stamp);
	if (ok) {
		pthread_mutex_lock(&s_lock);
		if (s_db) {
			fclose(s_db);
			s_db = NULL;
		}
		s_db_ready = false;
		pthread_mutex_unlock(&s_lock);
		unlink(DB_CSV);
		unlink(DB_IDX);
		ok = rename(DB_CSV_PART, DB_CSV) == 0 && rename(DB_IDX_PART, DB_IDX) == 0;
	}
	if (!ok) {
		unlink(DB_CSV_PART);
		unlink(DB_IDX_PART);
	}
	free(g->rows);
	free(g);
	return ok;
}

static void field(const char *line, int idx, char *out, size_t len)
{
	const char *p = line;
	for (int i = 0; i < idx && p; i++) {
		p = strchr(p, ';');
		if (p)
			p++;
	}
	out[0] = 0;
	if (!p)
		return;
	const char *e = strchr(p, ';');
	size_t n = e ? (size_t)(e - p) : strlen(p);
	if (n >= len)
		n = len - 1;
	memcpy(out, p, n);
	out[n] = 0;
}

static void db_fill(details_t *d)
{
	d->db_ready = s_db_ready;
	d->db_found = false;
	snprintf(d->db_note, sizeof(d->db_note), "%s", s_db_note);
	if (!s_db_ready || !s_db || !s_block)
		return;
	uint32_t lo = 0, hi = s_nrows;
	while (lo < hi) {
		uint32_t mid = (lo + hi) / 2;
		if (s_rows[mid].icao <= d->icao)
			lo = mid + 1;
		else
			hi = mid;
	}
	if (lo == 0)
		return;
	uint32_t from = s_rows[lo - 1].off;
	uint32_t to = lo < s_nrows ? s_rows[lo].off : s_db_size;
	if (to <= from || to - from >= DB_BLOCK_MAX)
		return;
	if (fseek(s_db, (long)from, SEEK_SET) != 0)
		return;
	size_t n = fread(s_block, 1, to - from, s_db);
	s_block[n] = 0;
	char *p = s_block;
	while (p && *p) {
		char *nl = strchr(p, '\n');
		if (nl)
			*nl = 0;
		char *e;
		unsigned long v = strtoul(p, &e, 16);
		if (e - p == 6 && *e == ';' && v == d->icao) {
			field(p, 1, d->reg, sizeof(d->reg));
			field(p, 2, d->type, sizeof(d->type));
			field(p, 4, d->desc, sizeof(d->desc));
			field(p, 5, d->year, sizeof(d->year));
			field(p, 6, d->owner, sizeof(d->owner));
			d->db_found = d->reg[0] || d->type[0] || d->desc[0] || d->owner[0];
			return;
		}
		p = nl ? nl + 1 : NULL;
	}
}

static void refill_slots(void)
{
	for (int i = 0; i < CACHE; i++) {
		if (s_slots[i].used) {
			db_fill(&s_slots[i].d);
			s_slots[i].d.gen = ++s_gen;
		}
	}
}

static bool db_stale(void)
{
	if (!wifi_time_ok() || s_db_stamp == 0)
		return false;
	return (int64_t)time(NULL) - (int64_t)s_db_stamp > DB_MAX_AGE;
}

static void *db_thread(void *arg)
{
	for (int i = 0; i < 50 && !sdcard_mounted(); i++)
		usleep(100000);
	if (!sdcard_mounted()) {
		set_note("no SD card: no aircraft database", 0);
		return NULL;
	}
	if (open_db()) {
		pthread_mutex_lock(&s_lock);
		s_db_ready = true;
		refill_slots();
		pthread_mutex_unlock(&s_lock);
	}
	for (;;) {
		if (s_db_ready && !db_stale()) {
			sleep(3600);
			continue;
		}
		if (!wifi_up()) {
			if (!s_db_ready)
				set_note("no aircraft database yet: connect Wi-Fi to get it", 0);
			while (!wifi_up())
				sleep(2);
		}
		for (int i = 0; i < 30 && !wifi_time_ok(); i++)
			sleep(1);
		if (download_db() && open_db()) {
			pthread_mutex_lock(&s_lock);
			s_db_ready = true;
			refill_slots();
			pthread_mutex_unlock(&s_lock);
			continue;
		}
		if (s_db_ready) {
			if (!s_db)
				open_db();
			sleep(3600);
		} else {
			set_note("aircraft database download failed, retrying", 0);
			sleep(600);
		}
	}
	return NULL;
}

static void put_utf8(char **o, char *end, unsigned cp)
{
	char tmp[4];
	int n;
	if (cp < 0x80) {
		tmp[0] = (char)cp;
		n = 1;
	} else if (cp < 0x800) {
		tmp[0] = (char)(0xC0 | (cp >> 6));
		tmp[1] = (char)(0x80 | (cp & 0x3F));
		n = 2;
	} else {
		tmp[0] = (char)(0xE0 | (cp >> 12));
		tmp[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
		tmp[2] = (char)(0x80 | (cp & 0x3F));
		n = 3;
	}
	if (*o + n >= end)
		return;
	memcpy(*o, tmp, (size_t)n);
	*o += n;
}

static bool json_str(const char *from, const char *key, char *out, size_t len)
{
	char pat[64];
	snprintf(pat, sizeof(pat), "\"%s\"", key);
	const char *p = strstr(from, pat);
	if (!p)
		return false;
	p += strlen(pat);
	while (*p == ' ' || *p == ':')
		p++;
	if (*p != '"')
		return false;
	p++;
	char *o = out, *end = out + len;
	while (*p && *p != '"') {
		if (*p == '\\' && p[1]) {
			p++;
			if (*p == 'u') {
				unsigned cp = 0;
				if (sscanf(p + 1, "%4x", &cp) == 1) {
					put_utf8(&o, end, cp);
					p += 5;
					continue;
				}
			}
			char c = *p == 'n' ? ' ' : *p == 't' ? ' ' : *p;
			if (o + 1 < end)
				*o++ = c;
			p++;
			continue;
		}
		if (o + 1 < end)
			*o++ = *p;
		p++;
	}
	*o = 0;
	return true;
}

static uint8_t *decode_jpeg(const uint8_t *data, size_t len, int *w, int *h)
{
	int n;
	if (len < 4 || data[0] != 0xFF || data[1] != 0xD8)
		return NULL;
	if (!stbi_info_from_memory(data, (int)len, w, h, &n) || (long)*w * *h > MAX_PIXELS)
		return NULL;
	return stbi_load_from_memory(data, (int)len, w, h, &n, 3);
}

static void bgr_from_rgb(uint8_t *px, int n)
{
	for (int i = 0; i < n; i++) {
		uint8_t t = px[3 * i];
		px[3 * i] = px[3 * i + 2];
		px[3 * i + 2] = t;
	}
}

static int fetch_photo(uint32_t icao, char *who, size_t who_len, uint8_t **rgb, int *w, int *h)
{
	char url[96], img[512];
	buf_t b = {0};

	snprintf(url, sizeof(url), PHOTO_API, (unsigned)icao);
	int code = http_get(url, to_buf, &b, 15000, NULL);
	if (code != 200 || !b.data) {
		ESP_LOGW(TAG, "photo lookup %06lX: HTTP %d", (unsigned long)icao, code);
		free(b.data);
		return PHOTO_FAILED;
	}
	const char *p = strstr(b.data, "\"thumbnail_large\"");
	if (!p)
		p = strstr(b.data, "\"thumbnail\"");
	if (!p || !json_str(p, "src", img, sizeof(img))) {
		int st = strstr(b.data, "\"photos\"") ? PHOTO_NONE : PHOTO_FAILED;
		free(b.data);
		return st;
	}
	if (!json_str(b.data, "photographer", who, who_len))
		who[0] = 0;
	free(b.data);
	b = (buf_t){0};
	code = http_get(img, to_buf, &b, 15000, NULL);
	if (code != 200 || !b.data) {
		ESP_LOGW(TAG, "photo %06lX: HTTP %d", (unsigned long)icao, code);
		free(b.data);
		return PHOTO_FAILED;
	}
	*rgb = decode_jpeg((const uint8_t *)b.data, b.len, w, h);
	free(b.data);
	if (!*rgb) {
		ESP_LOGW(TAG, "photo %06lX: can't decode (%s)", (unsigned long)icao, stbi_failure_reason());
		return PHOTO_FAILED;
	}
	bgr_from_rgb(*rgb, *w * *h);
	return PHOTO_OK;
}

static slot_t *find(uint32_t icao)
{
	for (int i = 0; i < CACHE; i++)
		if (s_slots[i].used && s_slots[i].d.icao == icao)
			return &s_slots[i];
	return NULL;
}

static slot_t *take_slot(void)
{
	slot_t *best = NULL;
	for (int i = 0; i < CACHE; i++) {
		slot_t *s = &s_slots[i];
		if (!s->used)
			return s;
		if (s->pending)
			continue;
		if (!best || s->last_use < best->last_use)
			best = s;
	}
	if (best) {
		stbi_image_free(best->d.rgb);
		memset(best, 0, sizeof(*best));
	}
	return best;
}

static void wake_offline(void)
{
	for (int i = 0; i < CACHE; i++) {
		slot_t *s = &s_slots[i];
		if (s->used && s->d.photo == PHOTO_OFF) {
			s->d.photo = PHOTO_LOADING;
			s->pending = true;
			s->d.gen = ++s_gen;
		}
	}
}

static void *worker(void *arg)
{
	pthread_mutex_lock(&s_lock);
	for (;;) {
		if (wifi_up())
			wake_offline();
		slot_t *job = NULL;
		for (int i = 0; i < CACHE; i++)
			if (s_slots[i].used && s_slots[i].pending)
				job = &s_slots[i];
		if (!job) {
			struct timespec ts;
			clock_gettime(CLOCK_REALTIME, &ts);
			ts.tv_sec += 2;
			pthread_cond_timedwait(&s_wake, &s_lock, &ts);
			continue;
		}
		uint32_t icao = job->d.icao;
		if (!wifi_up()) {
			job->pending = false;
			job->d.photo = PHOTO_OFF;
			job->d.gen = ++s_gen;
			continue;
		}
		pthread_mutex_unlock(&s_lock);

		char who[64] = "";
		uint8_t *rgb = NULL;
		int w = 0, h = 0;
		int st = fetch_photo(icao, who, sizeof(who), &rgb, &w, &h);

		pthread_mutex_lock(&s_lock);
		slot_t *s = find(icao);
		if (!s) {
			stbi_image_free(rgb);
			continue;
		}
		s->pending = false;
		s->d.photo = st;
		snprintf(s->d.photographer, sizeof(s->d.photographer), "%s", who);
		stbi_image_free(s->d.rgb);
		s->d.rgb = rgb;
		s->d.w = w;
		s->d.h = h;
		s->failed_at = st == PHOTO_FAILED ? time(NULL) : 0;
		s->d.gen = ++s_gen;
	}
	return NULL;
}

static void spawn(void *(*fn)(void *), const char *name)
{
	esp_pthread_cfg_t cfg = esp_pthread_get_default_config();
	cfg.stack_size = 16384;
	cfg.thread_name = name;
	cfg.pin_to_core = 0;
	cfg.prio = 3;
	cfg.stack_alloc_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
	esp_pthread_set_cfg(&cfg);
	pthread_t t;
	if (pthread_create(&t, NULL, fn, NULL) == 0)
		pthread_detach(t);
	else
		ESP_LOGE(TAG, "can't start %s", name);
}

void details_start(const char *agent)
{
	snprintf(s_agent, sizeof(s_agent), "%s", agent);
	s_block = malloc(DB_BLOCK_MAX);
	spawn(db_thread, "acdb");
	spawn(worker, "photo");
}

void details_request(uint32_t icao)
{
	pthread_mutex_lock(&s_lock);
	slot_t *s = find(icao);
	if (s && s->d.photo == PHOTO_FAILED && time(NULL) - s->failed_at >= RETRY_S) {
		s->d.photo = PHOTO_LOADING;
		s->pending = true;
		s->d.gen = ++s_gen;
		pthread_cond_signal(&s_wake);
	}
	if (!s && (s = take_slot()) != NULL) {
		s->used = true;
		s->d.icao = icao;
		db_fill(&s->d);
		bool on = wifi_up();
		s->d.photo = on ? PHOTO_LOADING : PHOTO_OFF;
		s->pending = on;
		s->d.gen = ++s_gen;
		if (s->pending)
			pthread_cond_signal(&s_wake);
	}
	if (s)
		s->last_use = ++s_clock;
	pthread_mutex_unlock(&s_lock);
}

bool details_get(uint32_t icao, details_t *out, uint8_t *rgb, int rgb_max)
{
	bool ok = false;
	pthread_mutex_lock(&s_lock);
	slot_t *s = find(icao);
	if (s) {
		uint32_t had = out->icao == icao ? out->gen : 0;
		*out = s->d;
		out->rgb = NULL;
		if (s->d.gen != had && s->d.photo == PHOTO_OK && s->d.rgb && s->d.w * s->d.h * 3 <= rgb_max) {
			memcpy(rgb, s->d.rgb, (size_t)s->d.w * s->d.h * 3);
			out->rgb = rgb;
		}
		s->last_use = ++s_clock;
		ok = true;
	}
	pthread_mutex_unlock(&s_lock);
	return ok;
}
