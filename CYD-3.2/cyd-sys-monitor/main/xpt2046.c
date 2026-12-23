#include <string.h>
#include "driver/spi_master.h"
#include "esp_attr.h"
#include "display.h"
#include "xpt2046.h"

#define PIN_CS 33
#define CLOCK_HZ (2 * 1000 * 1000)
#define ASK_X 0xD1
#define ASK_Y 0x91
#define ASK_Z1 0xB1
#define ASK_Z2 0xC1
#define ASK_TEMP0 0x85
#define ASK_TEMP1 0xF5
#define SLEEP 0x90
#define FULL_SCALE 4095
#define PRESS 600
#define RELEASE 350
#define STEADY 2
#define ANSWERS 11
#define BYTES 24

static spi_device_handle_t s_dev;
static int s_pressed;

static bool ask(const uint8_t *what, int n, int *answer)
{
	static WORD_ALIGNED_ATTR DMA_ATTR uint8_t out[BYTES];
	static WORD_ALIGNED_ATTR DMA_ATTR uint8_t in[BYTES];
	spi_transaction_t t = {
		.length = BYTES * 8,
		.tx_buffer = out,
		.rx_buffer = in,
	};

	memset(out, 0, sizeof(out));
	for (int i = 0; i < n; i++)
		out[i * 2] = what[i];
	if (spi_device_polling_transmit(s_dev, &t) != ESP_OK)
		return false;
	for (int i = 0; i < n; i++)
		answer[i] = (in[i * 2 + 1] << 8 | in[i * 2 + 2]) >> 3 & FULL_SCALE;
	return true;
}

static int middle(int a, int b, int c)
{
	int low = a < b ? a : b;
	int high = a < b ? b : a;

	return c < low ? low : c > high ? high : c;
}

bool xpt2046_init(void)
{
	static const uint8_t temps[] = {ASK_TEMP0, ASK_TEMP0, ASK_TEMP0, ASK_TEMP1, ASK_TEMP1, ASK_TEMP1, SLEEP};
	const spi_device_interface_config_t cfg = {
		.mode = 0,
		.clock_speed_hz = CLOCK_HZ,
		.spics_io_num = PIN_CS,
		.queue_size = 1,
	};
	int v[7];

	if (spi_bus_add_device(DISPLAY_HOST, &cfg, &s_dev) != ESP_OK)
		return false;
	if (ask(temps, sizeof(temps), v) && v[2] > 300 && v[2] < 1500 && v[5] - v[2] > 40 && v[5] - v[2] < 500)
		return true;
	spi_bus_remove_device(s_dev);
	s_dev = NULL;
	return false;
}

bool xpt2046_read(int *x, int *y)
{
	static const uint8_t all[ANSWERS] = {ASK_Z1, ASK_Z2, ASK_X, ASK_X, ASK_X, ASK_X, ASK_Y, ASK_Y, ASK_Y, ASK_Y, SLEEP};
	int v[ANSWERS];

	if (!ask(all, ANSWERS, v))
		return false;
	if (v[0] + FULL_SCALE - v[1] < (s_pressed ? RELEASE : PRESS)) {
		s_pressed = 0;
		return false;
	}
	*x = middle(v[3], v[4], v[5]);
	*y = middle(v[7], v[8], v[9]);
	if (s_pressed < STEADY)
		s_pressed++;
	return s_pressed >= STEADY;
}
