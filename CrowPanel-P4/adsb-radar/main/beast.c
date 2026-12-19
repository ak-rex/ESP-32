#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "lwip/sockets.h"
#include "lwip/netdb.h"
#include "nvs.h"
#include "adsb.h"
#include "beast_codec.h"
#include "sdcard.h"
#include "wifi.h"
#include "beast.h"

#define MAX_CLIENTS 4
#define QUEUE_LEN 256
#define FEED_TXT SDCARD_MOUNT "/beast.txt"
#define NVS_NS "feed"
#define RETRY_S 10

typedef struct {
	int64_t us;
	uint8_t len;
	uint8_t sig;
	uint8_t msg[14];
} frame_t;

typedef struct {
	int fd;
	bool beast;
} client_t;

typedef enum {
	IN_OFF,
	IN_WAIT,
	IN_CONNECTING,
	IN_UP,
	IN_FAILED,
} in_state_t;

static const char *TAG = "beast";
static QueueHandle_t s_q;
static client_t s_clients[MAX_CLIENTS];
static volatile int s_nclients;
static beast_in_fn s_in_fn;
static SemaphoreHandle_t s_in_lock;
static char s_target[80];
static volatile unsigned s_in_gen;
static in_state_t s_in_state;
static char s_in_why[40];
static volatile unsigned s_in_rate;
static int s_in_port;
static int s_in_fmt;
static volatile bool s_out_on = true;
static const int s_ports[] = {BEAST_PORT, RAW_PORT};

void beast_frame(const uint8_t *msg, int bits, double signal)
{
	if (!s_q || s_nclients == 0 || !s_out_on)
		return;
	frame_t f;
	f.us = esp_timer_get_time();
	f.len = (uint8_t)(bits / 8);
	double level = signal > 0 ? sqrt(signal / ADSB_FULL_SCALE) * 255.0 : 0;
	f.sig = (uint8_t)(level > 255 ? 255 : level);
	memcpy(f.msg, msg, f.len);
	xQueueSend(s_q, &f, 0);
}

int beast_clients(void)
{
	return s_nclients;
}

static int listener(int port)
{
	int fd = socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
	if (fd < 0)
		return -1;
	int one = 1;
	setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	struct sockaddr_in a = {
		.sin_family = AF_INET,
		.sin_port = htons(port),
		.sin_addr.s_addr = htonl(INADDR_ANY),
	};
	if (bind(fd, (struct sockaddr *)&a, sizeof(a)) != 0 || listen(fd, 2) != 0) {
		ESP_LOGE(TAG, "port %d: %s", port, strerror(errno));
		close(fd);
		return -1;
	}
	fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
	return fd;
}

static void drop(int i)
{
	close(s_clients[i].fd);
	s_clients[i].fd = -1;
	int n = 0;
	for (int k = 0; k < MAX_CLIENTS; k++)
		if (s_clients[k].fd >= 0)
			n++;
	s_nclients = n;
	ESP_LOGI(TAG, "client left, %d connected", n);
}

static void accept_on(int lfd, bool beast)
{
	struct sockaddr_in from;
	socklen_t fl = sizeof(from);
	int fd = accept(lfd, (struct sockaddr *)&from, &fl);
	if (fd < 0)
		return;
	for (int i = 0; i < MAX_CLIENTS; i++) {
		if (s_clients[i].fd < 0) {
			fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
			int one = 1;
			setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
			s_clients[i].fd = fd;
			s_clients[i].beast = beast;
			int n = 0;
			for (int k = 0; k < MAX_CLIENTS; k++)
				if (s_clients[k].fd >= 0)
					n++;
			s_nclients = n;
			ESP_LOGI(TAG, "%s client %s, %d connected", beast ? "beast" : "raw", inet_ntoa(from.sin_addr), n);
			return;
		}
	}
	close(fd);
}

static void out_task(void *arg)
{
	int lb = -1, lr = -1;
	uint8_t bb[BEAST_MAX_FRAME];
	char rb[40];
	char junk[64];

	for (int i = 0; i < MAX_CLIENTS; i++)
		s_clients[i].fd = -1;
	for (;;) {
		if (!s_out_on) {
			for (int i = 0; i < MAX_CLIENTS; i++)
				if (s_clients[i].fd >= 0)
					drop(i);
			if (lb >= 0)
				close(lb);
			if (lr >= 0)
				close(lr);
			lb = lr = -1;
			xQueueReset(s_q);
			vTaskDelay(pdMS_TO_TICKS(500));
			continue;
		}
		if (lb < 0)
			lb = listener(BEAST_PORT);
		if (lr < 0)
			lr = listener(RAW_PORT);
		if (lb < 0 || lr < 0) {
			vTaskDelay(pdMS_TO_TICKS(5000));
			continue;
		}
		fd_set rd;
		FD_ZERO(&rd);
		FD_SET(lb, &rd);
		FD_SET(lr, &rd);
		int top = lb > lr ? lb : lr;
		for (int i = 0; i < MAX_CLIENTS; i++) {
			if (s_clients[i].fd >= 0) {
				FD_SET(s_clients[i].fd, &rd);
				if (s_clients[i].fd > top)
					top = s_clients[i].fd;
			}
		}
		struct timeval tv = {0, 0};
		if (select(top + 1, &rd, NULL, NULL, &tv) > 0) {
			if (FD_ISSET(lb, &rd))
				accept_on(lb, true);
			if (FD_ISSET(lr, &rd))
				accept_on(lr, false);
			for (int i = 0; i < MAX_CLIENTS; i++) {
				if (s_clients[i].fd >= 0 && FD_ISSET(s_clients[i].fd, &rd)) {
					int r = recv(s_clients[i].fd, junk, sizeof(junk), 0);
					if (r == 0 || (r < 0 && errno != EAGAIN && errno != EWOULDBLOCK))
						drop(i);
				}
			}
		}
		frame_t f;
		TickType_t wait = pdMS_TO_TICKS(20);
		while (xQueueReceive(s_q, &f, wait) == pdTRUE) {
			wait = 0;
			int nb = beast_encode(bb, (uint64_t)f.us * 12, f.sig, f.msg, f.len);
			int nr = beast_raw(rb, f.msg, f.len);
			for (int i = 0; i < MAX_CLIENTS; i++) {
				if (s_clients[i].fd < 0)
					continue;
				const void *p = s_clients[i].beast ? (const void *)bb : (const void *)rb;
				int n = s_clients[i].beast ? nb : nr;
				int w = send(s_clients[i].fd, p, n, MSG_DONTWAIT);
				if (w < 0 && errno != EAGAIN && errno != EWOULDBLOCK)
					drop(i);
			}
		}
	}
}

static void set_in(in_state_t st, const char *why)
{
	xSemaphoreTake(s_in_lock, portMAX_DELAY);
	s_in_state = st;
	snprintf(s_in_why, sizeof(s_in_why), "%s", why ? why : "");
	xSemaphoreGive(s_in_lock);
}

static void save_target(void)
{
	nvs_handle_t h;
	if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK)
		return;
	nvs_set_str(h, "host", s_target);
	nvs_commit(h);
	nvs_close(h);
}

void beast_out_set(bool on)
{
	s_out_on = on;
	nvs_handle_t h;
	if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK)
		return;
	nvs_set_u8(h, "out", on ? 1 : 0);
	nvs_commit(h);
	nvs_close(h);
}

bool beast_out_on(void)
{
	return s_out_on;
}

void beast_out_status(char *text, size_t len)
{
	wifi_info_t w;
	wifi_info(&w);
	if (!s_out_on)
		snprintf(text, len, "off");
	else if (w.state != WIFI_UP)
		snprintf(text, len, "Beast on port %d, raw on %d, once Wi-Fi is up", BEAST_PORT, RAW_PORT);
	else
		snprintf(text, len, "Beast on %s:%d, raw on %d, %d connected", w.ip, BEAST_PORT, RAW_PORT, s_nclients);
}

static void load_target(void)
{
	FILE *f = sdcard_mounted() ? fopen(FEED_TXT, "r") : NULL;
	if (f) {
		char t[96] = "";
		if (fgets(t, sizeof(t), f)) {
			size_t n = strlen(t);
			while (n && (t[n - 1] == '\n' || t[n - 1] == '\r' || t[n - 1] == ' '))
				t[--n] = 0;
			if (n < sizeof(s_target)) {
				memcpy(s_target, t, n + 1);
				save_target();
				ESP_LOGI(TAG, "feed from %s: %s", FEED_TXT, s_target[0] ? s_target : "(off)");
			}
		}
		fclose(f);
		return;
	}
	nvs_handle_t h;
	if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK)
		return;
	size_t n = sizeof(s_target);
	if (nvs_get_str(h, "host", s_target, &n) != ESP_OK)
		s_target[0] = 0;
	nvs_close(h);
}

static void load_out(void)
{
	nvs_handle_t h;
	uint8_t v = 1;
	if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK)
		return;
	if (nvs_get_u8(h, "out", &v) == ESP_OK)
		s_out_on = v != 0;
	nvs_close(h);
}

void beast_in_set(const char *target)
{
	char t[sizeof(s_target)];
	size_t n = 0;
	while (*target == ' ')
		target++;
	while (target[n] && target[n] != ' ' && n < sizeof(t) - 1) {
		t[n] = target[n];
		n++;
	}
	t[n] = 0;
	xSemaphoreTake(s_in_lock, portMAX_DELAY);
	memcpy(s_target, t, n + 1);
	s_in_gen++;
	xSemaphoreGive(s_in_lock);
	save_target();
}

void beast_in_get(char *target, size_t len)
{
	if (!s_in_lock) {
		if (len)
			target[0] = 0;
		return;
	}
	xSemaphoreTake(s_in_lock, portMAX_DELAY);
	snprintf(target, len, "%s", s_target);
	xSemaphoreGive(s_in_lock);
}

bool beast_in_up(void)
{
	return s_in_lock && s_in_state == IN_UP;
}

void beast_in_status(char *text, size_t len)
{
	if (!s_in_lock) {
		snprintf(text, len, "off");
		return;
	}
	xSemaphoreTake(s_in_lock, portMAX_DELAY);
	switch (s_in_state) {
	case IN_OFF:
		snprintf(text, len, "off");
		break;
	case IN_WAIT:
		snprintf(text, len, "%.60s: waiting for Wi-Fi", s_target);
		break;
	case IN_CONNECTING:
		snprintf(text, len, "connecting to %.60s port %d", s_target, s_in_port);
		break;
	case IN_UP:
		if (s_in_fmt == FEED_UNKNOWN)
			snprintf(text, len, "%.60s port %d, connected, no messages yet", s_target, s_in_port);
		else
			snprintf(text, len, "%.60s port %d %s, %u msg/s", s_target, s_in_port, feed_format_name(s_in_fmt), s_in_rate);
		break;
	default:
		snprintf(text, len, "%.60s: %s, retrying in %d s", s_target, s_in_why, RETRY_S);
		break;
	}
	xSemaphoreGive(s_in_lock);
}

typedef struct {
	unsigned frames;
} in_ctx_t;

static void on_in_msg(void *arg, const uint8_t *msg, int len, uint8_t sig, uint64_t ts)
{
	(void)ts;
	in_ctx_t *c = arg;
	c->frames++;
	if (s_in_fn)
		s_in_fn(msg, len * 8, sig);
}

static bool changed(unsigned gen)
{
	return gen != s_in_gen;
}

static void pause_s(int secs, unsigned gen)
{
	for (int i = 0; i < secs * 4 && !changed(gen); i++)
		vTaskDelay(pdMS_TO_TICKS(250));
}

static int dial(const char *host, int port, const char **why)
{
	struct addrinfo hints = {.ai_family = AF_INET, .ai_socktype = SOCK_STREAM};
	struct addrinfo *res = NULL;
	char ps[8];
	snprintf(ps, sizeof(ps), "%d", port);
	if (getaddrinfo(host, ps, &hints, &res) != 0 || !res) {
		*why = "can't find that host";
		return -1;
	}
	int fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
	if (fd < 0) {
		freeaddrinfo(res);
		*why = "no socket";
		return -1;
	}
	fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
	int r = connect(fd, res->ai_addr, res->ai_addrlen);
	freeaddrinfo(res);
	if (r != 0 && errno != EINPROGRESS) {
		close(fd);
		*why = "no answer";
		return -1;
	}
	fd_set wr;
	FD_ZERO(&wr);
	FD_SET(fd, &wr);
	struct timeval tv = {5, 0};
	int err = 0;
	socklen_t el = sizeof(err);
	if (select(fd + 1, NULL, &wr, NULL, &tv) <= 0 || getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) != 0 || err != 0) {
		close(fd);
		*why = err == ECONNREFUSED ? "refused" : "no answer";
		return -1;
	}
	fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) & ~O_NONBLOCK);
	struct timeval rt = {1, 0};
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &rt, sizeof(rt));
	int one = 1;
	setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &one, sizeof(one));
	return fd;
}

static void set_port(int port, int fmt)
{
	xSemaphoreTake(s_in_lock, portMAX_DELAY);
	s_in_port = port;
	s_in_fmt = fmt;
	xSemaphoreGive(s_in_lock);
}

static const char *feed_from(const char *host, int port, unsigned gen, uint8_t *buf, size_t blen)
{
	feed_parser_t p;
	in_ctx_t ctx = {0};
	const char *why = "";
	set_port(port, FEED_UNKNOWN);
	set_in(IN_CONNECTING, NULL);
	int fd = dial(host, port, &why);
	if (fd < 0)
		return why;
	ESP_LOGI(TAG, "feed in from %s port %d", host, port);
	set_in(IN_UP, NULL);
	feed_parser_init(&p);
	unsigned last = 0;
	int64_t mark = esp_timer_get_time();
	why = "connection lost";
	while (!changed(gen) && wifi_up()) {
		int r = recv(fd, buf, blen, 0);
		if (r > 0) {
			int fmt = feed_parse(&p, buf, (size_t)r, on_in_msg, &ctx);
			if (fmt != s_in_fmt) {
				set_port(port, fmt);
				ESP_LOGI(TAG, "feed port %d is %s", port, feed_format_name(fmt));
			}
			if (fmt == FEED_OTHER) {
				why = "not Beast or raw";
				break;
			}
		} else if (r == 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) {
			break;
		}
		int64_t now = esp_timer_get_time();
		if (now - mark >= 1000000) {
			s_in_rate = (unsigned)((ctx.frames - last) * 1000000LL / (now - mark));
			last = ctx.frames;
			mark = now;
		}
	}
	close(fd);
	s_in_rate = 0;
	if (changed(gen))
		why = "new address";
	return why;
}

static void in_task(void *arg)
{
	uint8_t buf[1024];

	for (;;) {
		char target[sizeof(s_target)];
		xSemaphoreTake(s_in_lock, portMAX_DELAY);
		memcpy(target, s_target, sizeof(target));
		unsigned gen = s_in_gen;
		xSemaphoreGive(s_in_lock);
		if (!target[0]) {
			set_in(IN_OFF, NULL);
			pause_s(3600, gen);
			continue;
		}
		if (!wifi_up()) {
			set_in(IN_WAIT, NULL);
			pause_s(1, gen);
			continue;
		}
		char host[sizeof(s_target)];
		int port = 0;
		memcpy(host, target, sizeof(host));
		char *colon = strrchr(host, ':');
		if (colon) {
			*colon = 0;
			port = atoi(colon + 1);
			if (port <= 0 || port > 65535)
				port = -1;
		}
		if (!host[0] || port < 0) {
			set_in(IN_FAILED, "not host or host:port");
			pause_s(3600, gen);
			continue;
		}
		const char *why = NULL;
		int tries = port ? 1 : (int)(sizeof(s_ports) / sizeof(s_ports[0]));
		for (int k = 0; k < tries && !changed(gen); k++) {
			int pt = port ? port : s_ports[k];
			const char *w = feed_from(host, pt, gen, buf, sizeof(buf));
			ESP_LOGW(TAG, "feed %s port %d: %s", host, pt, w);
			if (!why || (strcmp(w, "refused") != 0 && strcmp(w, "no answer") != 0))
				why = w;
		}
		if (changed(gen))
			continue;
		if (!port && (strcmp(why, "refused") == 0 || strcmp(why, "no answer") == 0))
			why = "nothing on 30005 or 30002";
		set_in(IN_FAILED, why);
		pause_s(RETRY_S, gen);
	}
}

void beast_start(beast_in_fn in)
{
	s_in_fn = in;
	s_in_lock = xSemaphoreCreateMutex();
	load_target();
	load_out();
	s_q = xQueueCreate(QUEUE_LEN, sizeof(frame_t));
	if (xTaskCreatePinnedToCoreWithCaps(out_task, "beast", 6144, NULL, 4, NULL, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS)
		ESP_LOGE(TAG, "no memory for the feed server");
	if (xTaskCreatePinnedToCoreWithCaps(in_task, "feedin", 6144, NULL, 4, NULL, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS)
		ESP_LOGE(TAG, "no memory for the feed client");
}
