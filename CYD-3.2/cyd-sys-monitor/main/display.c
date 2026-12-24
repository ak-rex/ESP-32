#include <assert.h>
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_lcd_io_spi.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_st7789.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "display.h"

#define PIN_MOSI 13
#define PIN_MISO 12
#define PIN_SCLK 14
#define PIN_CS 15
#define PIN_DC 2
#define PIN_LIGHT 27
#define PIN_SPEAKER 26
#define PIN_RED 4
#define PIN_GREEN 16
#define PIN_BLUE 17
#define CLOCK_HZ (40 * 1000 * 1000)
#define ASK_HZ (4 * 1000 * 1000)
#define ASK_NAME 0xD3
#define ST7796 0x7796
#define TRIES 3
#define TRY_MS 20
#define BUFFERS 2
#define BUFFER_BYTES (STRIP_PIXELS * sizeof(uint16_t))

static const uint8_t s_st7796_setup[] = {
	0xF0, 1, 0xC3,
	0xF0, 1, 0x96,
	0xB4, 1, 0x01,
	0xB7, 1, 0xC6,
	0xC0, 2, 0x80, 0x45,
	0xC1, 1, 0x13,
	0xC2, 1, 0xA7,
	0xC5, 1, 0x20,
	0xE8, 8, 0x40, 0x8A, 0x00, 0x00, 0x29, 0x19, 0xA5, 0x33,
	0xE0, 14, 0xD0, 0x08, 0x0F, 0x06, 0x06, 0x33, 0x30, 0x33, 0x47, 0x17, 0x13, 0x13, 0x2B, 0x31,
	0xE1, 14, 0xD0, 0x0A, 0x11, 0x0B, 0x09, 0x07, 0x2F, 0x33, 0x47, 0x38, 0x15, 0x16, 0x2C, 0x32,
	0xF0, 1, 0x3C,
	0xF0, 1, 0x69,
};

static bool s_big;
static esp_lcd_panel_handle_t s_panel;
static SemaphoreHandle_t s_free;
static uint16_t *s_buffer[BUFFERS];
static int s_next;

static bool on_sent(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *event, void *arg)
{
	BaseType_t woke = pdFALSE;

	xSemaphoreGiveFromISR(s_free, &woke);
	return woke == pdTRUE;
}

static void output(int pin, int level)
{
	gpio_reset_pin(pin);
	gpio_set_level(pin, level);
	gpio_set_direction(pin, GPIO_MODE_OUTPUT);
}

static esp_lcd_panel_io_handle_t open_io(int hz)
{
	esp_lcd_panel_io_handle_t io;
	const esp_lcd_panel_io_spi_config_t cfg = {
		.cs_gpio_num = PIN_CS,
		.dc_gpio_num = PIN_DC,
		.spi_mode = 3,
		.pclk_hz = hz,
		.trans_queue_depth = BUFFERS,
		.on_color_trans_done = on_sent,
		.lcd_cmd_bits = 8,
		.lcd_param_bits = 8,
	};

	ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)DISPLAY_HOST, &cfg, &io));
	return io;
}

static bool is_st7796(void)
{
	static WORD_ALIGNED_ATTR DMA_ATTR uint8_t name[4];
	esp_lcd_panel_io_handle_t io = open_io(ASK_HZ);
	bool yes = false;

	for (int i = 0; i < TRIES && !yes; i++) {
		if (i)
			vTaskDelay(pdMS_TO_TICKS(TRY_MS));
		yes = esp_lcd_panel_io_rx_param(io, ASK_NAME, name, sizeof(name)) == ESP_OK &&
			((name[1] << 16 | name[2] << 8 | name[3]) >> 7 & 0xFFFF) == ST7796;
	}
	ESP_ERROR_CHECK(esp_lcd_panel_io_del(io));
	return yes;
}

int display_init(int turn)
{
	esp_lcd_panel_io_handle_t io;
	const spi_bus_config_t bus = {
		.mosi_io_num = PIN_MOSI,
		.miso_io_num = PIN_MISO,
		.sclk_io_num = PIN_SCLK,
		.quadwp_io_num = -1,
		.quadhd_io_num = -1,
		.max_transfer_sz = BUFFER_BYTES,
	};
	esp_lcd_panel_dev_config_t panel = {
		.reset_gpio_num = -1,
		.bits_per_pixel = 16,
	};

	output(PIN_LIGHT, 0);
	ESP_ERROR_CHECK(spi_bus_initialize(DISPLAY_HOST, &bus, SPI_DMA_CH_AUTO));
	s_big = is_st7796();
	if (!s_big) {
		output(PIN_SPEAKER, 0);
		output(PIN_RED, 1);
		output(PIN_GREEN, 1);
		output(PIN_BLUE, 1);
	}

	s_free = xSemaphoreCreateCounting(BUFFERS, BUFFERS);
	assert(s_free);
	for (int i = 0; i < BUFFERS; i++) {
		s_buffer[i] = heap_caps_malloc(BUFFER_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_32BIT);
		assert(s_buffer[i]);
	}
	io = open_io(CLOCK_HZ);
	panel.rgb_ele_order = s_big ? LCD_RGB_ELEMENT_ORDER_BGR : LCD_RGB_ELEMENT_ORDER_RGB;
	ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(io, &panel, &s_panel));
	ESP_ERROR_CHECK(esp_lcd_panel_reset(s_panel));
	ESP_ERROR_CHECK(esp_lcd_panel_init(s_panel));
	for (int i = 0; s_big && i < sizeof(s_st7796_setup); i += 2 + s_st7796_setup[i + 1])
		ESP_ERROR_CHECK(esp_lcd_panel_io_tx_param(io, s_st7796_setup[i], s_st7796_setup + i + 2, s_st7796_setup[i + 1]));
	ESP_ERROR_CHECK(esp_lcd_panel_invert_color(s_panel, !s_big));
	display_turn(turn);
	ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(s_panel, true));
	return s_big ? 480 : 320;
}

void display_turn(int turn)
{
	ESP_ERROR_CHECK(esp_lcd_panel_swap_xy(s_panel, turn % 2 == 0));
	ESP_ERROR_CHECK(esp_lcd_panel_mirror(s_panel, (turn >= 2) != s_big, turn == 0 || turn == 3));
}

void display_light(bool on)
{
	gpio_set_level(PIN_LIGHT, on);
}

uint16_t *display_buffer(void)
{
	xSemaphoreTake(s_free, portMAX_DELAY);
	return s_buffer[s_next];
}

void display_send(int x, int y, int w, int h)
{
	uint32_t *p = (uint32_t *)s_buffer[s_next];

	for (int n = (w * h + 1) / 2; n; n--, p++)
		*p = (*p & 0x00FF00FF) << 8 | (*p >> 8 & 0x00FF00FF);
	ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(s_panel, x, y, x + w, y + h, s_buffer[s_next]));
	s_next = (s_next + 1) % BUFFERS;
}
