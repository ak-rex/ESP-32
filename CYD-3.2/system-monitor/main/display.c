#include <assert.h>
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "esp_lcd_io_spi.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_st7789.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "display.h"
#include "ui.h"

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
#define BUFFERS 2
#define BUFFER_BYTES (UI_LONG * STRIP_H * sizeof(uint16_t))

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

void display_init(int turn)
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
	const esp_lcd_panel_io_spi_config_t io_cfg = {
		.cs_gpio_num = PIN_CS,
		.dc_gpio_num = PIN_DC,
		.spi_mode = 3,
		.pclk_hz = CLOCK_HZ,
		.trans_queue_depth = BUFFERS,
		.on_color_trans_done = on_sent,
		.lcd_cmd_bits = 8,
		.lcd_param_bits = 8,
	};
	const esp_lcd_panel_dev_config_t panel = {
		.reset_gpio_num = -1,
		.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
		.bits_per_pixel = 16,
	};

	output(PIN_LIGHT, 0);
	output(PIN_SPEAKER, 0);
	output(PIN_RED, 1);
	output(PIN_GREEN, 1);
	output(PIN_BLUE, 1);

	s_free = xSemaphoreCreateCounting(BUFFERS, BUFFERS);
	assert(s_free);
	for (int i = 0; i < BUFFERS; i++) {
		s_buffer[i] = heap_caps_malloc(BUFFER_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_32BIT);
		assert(s_buffer[i]);
	}
	ESP_ERROR_CHECK(spi_bus_initialize(DISPLAY_HOST, &bus, SPI_DMA_CH_AUTO));
	ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)DISPLAY_HOST, &io_cfg, &io));
	ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(io, &panel, &s_panel));
	ESP_ERROR_CHECK(esp_lcd_panel_reset(s_panel));
	ESP_ERROR_CHECK(esp_lcd_panel_init(s_panel));
	ESP_ERROR_CHECK(esp_lcd_panel_invert_color(s_panel, true));
	display_turn(turn);
	ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(s_panel, true));
}

void display_turn(int turn)
{
	ESP_ERROR_CHECK(esp_lcd_panel_swap_xy(s_panel, turn % 2 == 0));
	ESP_ERROR_CHECK(esp_lcd_panel_mirror(s_panel, turn >= 2, turn == 0 || turn == 3));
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
