#include <string.h>
#include "driver/uart.h"
#include "esp_timer.h"
#include "display.h"
#include "link.h"
#include "model.h"
#include "radio.h"

#define PORT UART_NUM_0
#define BAUD 115200
#define RX_BYTES 8192
#define LINE_BYTES 256
#define SEND_MAX (DISPLAY_LONG * 6 + 32)
#define USB_QUIET_US 3000000

typedef struct {
	int (*read)(void *out, size_t n);
	char line[LINE_BYTES];
	size_t len;
	bool skip;
	uint8_t chunk[128];
	int have;
	int used;
} source_t;

static int read_usb(void *out, size_t n)
{
	return uart_read_bytes(PORT, out, n, 0);
}

static source_t s_usb = {.read = read_usb};
static source_t s_radio = {.read = radio_read};
static source_t *s_from = &s_usb;
static int64_t s_usb_at;
static bool s_bye;

void link_init(void)
{
	const uart_config_t cfg = {
		.baud_rate = BAUD,
		.data_bits = UART_DATA_8_BITS,
		.parity = UART_PARITY_DISABLE,
		.stop_bits = UART_STOP_BITS_1,
		.flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
		.source_clk = UART_SCLK_DEFAULT,
	};

	ESP_ERROR_CHECK(uart_driver_install(PORT, RX_BYTES, 0, 0, NULL, 0));
	ESP_ERROR_CHECK(uart_param_config(PORT, &cfg));
}

static char *next_line(source_t *s)
{
	for (;;) {
		if (s->used == s->have) {
			s->used = 0;
			s->have = s->read(s->chunk, sizeof(s->chunk));
			if (s->have <= 0) {
				s->have = 0;
				return NULL;
			}
		}
		char c = s->chunk[s->used++];
		if (c == '$') {
			s->len = 0;
			s->skip = false;
		}
		if (c == '\n') {
			bool ready = s->len && !s->skip;
			s->line[s->len] = 0;
			s->len = 0;
			s->skip = false;
			if (ready)
				return s->line;
		} else if (c != '\r') {
			if (s->len < LINE_BYTES - 1)
				s->line[s->len++] = c;
			else
				s->skip = true;
		}
	}
}

static char *next_body(source_t *s)
{
	char *line;
	char *body = NULL;

	while (!body && (line = next_line(s)))
		body = model_unwrap(line);
	return body;
}

char *link_line(void)
{
	char *body;

	while ((body = next_body(&s_usb))) {
		s_usb_at = esp_timer_get_time();
		s_bye = !strcmp(body, "B");
		s_from = &s_usb;
		if (!s_bye)
			return body;
	}
	while ((body = next_body(&s_radio))) {
		if (!link_quiet())
			continue;
		s_from = &s_radio;
		return body;
	}
	return NULL;
}

void link_send(const char *body)
{
	static char out[SEND_MAX];
	int n = model_wrap(out, sizeof(out), body);

	if (n <= 0 || n >= sizeof(out))
		return;
	if (s_from == &s_radio)
		radio_write(out, n);
	else
		uart_write_bytes(PORT, out, n);
}

bool link_quiet(void)
{
	return !s_bye && esp_timer_get_time() - s_usb_at > USB_QUIET_US;
}

void link_wake(void)
{
	s_bye = false;
}
