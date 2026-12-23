#include <stdbool.h>
#include "driver/uart.h"
#include "link.h"
#include "model.h"

#define PORT UART_NUM_0
#define BAUD 115200
#define RX_BYTES 8192
#define LINE_BYTES 256
#define SEND_MAX 2048

static char s_line[LINE_BYTES];
static size_t s_len;
static bool s_skip;
static uint8_t s_chunk[128];
static int s_have;
static int s_used;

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

char *link_line(void)
{
	for (;;) {
		if (s_used == s_have) {
			s_used = 0;
			s_have = uart_read_bytes(PORT, s_chunk, sizeof(s_chunk), 0);
			if (s_have <= 0) {
				s_have = 0;
				return NULL;
			}
		}
		char c = s_chunk[s_used++];
		if (c == '$') {
			s_len = 0;
			s_skip = false;
		}
		if (c == '\n') {
			bool ready = s_len && !s_skip;
			s_line[s_len] = 0;
			s_len = 0;
			s_skip = false;
			if (ready)
				return s_line;
		} else if (c != '\r') {
			if (s_len < LINE_BYTES - 1)
				s_line[s_len++] = c;
			else
				s_skip = true;
		}
	}
}

void link_send(const char *body)
{
	static char out[SEND_MAX];
	int n = model_wrap(out, sizeof(out), body);

	if (n > 0 && n < sizeof(out))
		uart_write_bytes(PORT, out, n);
}
