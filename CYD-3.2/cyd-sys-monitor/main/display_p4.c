#include <assert.h>
#include "driver/ledc.h"
#include "esp_heap_caps.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_ldo_regulator.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "display.h"

#define WIDE 1024
#define HIGH 600
#define PIN_LIGHT 31
#define LIGHT_HZ 30000
#define LIGHT_FULL 2000
#define RESET 0x01
#define WAKE 0x11
#define RESET_MS 20
#define WAKE_MS 120

static const uint8_t s_ek79007_setup[][2] = {
	{0xB2, 0x10},
	{0x80, 0x8B},
	{0x81, 0x78},
	{0x82, 0x84},
	{0x83, 0x88},
	{0x84, 0xA8},
	{0x85, 0xE3},
	{0x86, 0x88},
};

static esp_lcd_panel_handle_t s_panel;
static uint16_t *s_frame;
static uint16_t *s_strip;
static int s_turn;

static void power(int channel, int millivolts)
{
	const esp_ldo_channel_config_t cfg = {
		.chan_id = channel,
		.voltage_mv = millivolts,
	};
	esp_ldo_channel_handle_t ldo;

	ESP_ERROR_CHECK(esp_ldo_acquire_channel(&cfg, &ldo));
}

static void light_init(void)
{
	const ledc_timer_config_t timer = {
		.speed_mode = LEDC_LOW_SPEED_MODE,
		.duty_resolution = LEDC_TIMER_11_BIT,
		.timer_num = LEDC_TIMER_0,
		.freq_hz = LIGHT_HZ,
		.clk_cfg = LEDC_USE_PLL_DIV_CLK,
	};
	const ledc_channel_config_t channel = {
		.gpio_num = PIN_LIGHT,
		.speed_mode = LEDC_LOW_SPEED_MODE,
		.channel = LEDC_CHANNEL_0,
		.timer_sel = LEDC_TIMER_0,
	};

	ESP_ERROR_CHECK(ledc_timer_config(&timer));
	ESP_ERROR_CHECK(ledc_channel_config(&channel));
}

int display_init(int turn)
{
	esp_lcd_dsi_bus_handle_t bus;
	esp_lcd_panel_io_handle_t io;
	const esp_lcd_dsi_bus_config_t lanes = {
		.num_data_lanes = 2,
		.lane_bit_rate_mbps = 900,
	};
	const esp_lcd_dbi_io_config_t commands = {
		.lcd_cmd_bits = 8,
		.lcd_param_bits = 8,
	};
	const esp_lcd_dpi_panel_config_t panel = {
		.dpi_clock_freq_mhz = 51,
		.in_color_format = LCD_COLOR_FMT_RGB565,
		.video_timing = {
			.h_size = WIDE,
			.v_size = HIGH,
			.hsync_pulse_width = 70,
			.hsync_back_porch = 160,
			.hsync_front_porch = 160,
			.vsync_pulse_width = 10,
			.vsync_back_porch = 23,
			.vsync_front_porch = 12,
		},
	};

	light_init();
	power(3, 2500);
	power(4, 3300);
	s_strip = heap_caps_malloc(STRIP_PIXELS * sizeof(uint16_t), MALLOC_CAP_INTERNAL);
	assert(s_strip);

	ESP_ERROR_CHECK(esp_lcd_new_dsi_bus(&lanes, &bus));
	ESP_ERROR_CHECK(esp_lcd_new_panel_io_dbi(bus, &commands, &io));
	ESP_ERROR_CHECK(esp_lcd_new_panel_dpi(bus, &panel, &s_panel));
	ESP_ERROR_CHECK(esp_lcd_dpi_panel_get_frame_buffer(s_panel, 1, (void **)&s_frame));
	ESP_ERROR_CHECK(esp_lcd_panel_io_tx_param(io, RESET, NULL, 0));
	vTaskDelay(pdMS_TO_TICKS(RESET_MS));
	for (int i = 0; i < sizeof(s_ek79007_setup) / sizeof(s_ek79007_setup[0]); i++)
		ESP_ERROR_CHECK(esp_lcd_panel_io_tx_param(io, s_ek79007_setup[i][0], &s_ek79007_setup[i][1], 1));
	ESP_ERROR_CHECK(esp_lcd_panel_io_tx_param(io, WAKE, NULL, 0));
	vTaskDelay(pdMS_TO_TICKS(WAKE_MS));
	ESP_ERROR_CHECK(esp_lcd_panel_init(s_panel));
	display_turn(turn);
	return WIDE;
}

void display_turn(int turn)
{
	s_turn = turn;
}

void display_light(bool on)
{
	ESP_ERROR_CHECK(ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, on ? LIGHT_FULL : 0));
	ESP_ERROR_CHECK(ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0));
}

uint16_t *display_buffer(void)
{
	return s_strip;
}

void display_send(int x, int y, int w, int h)
{
	static const int step[] = {1, WIDE, -1, -WIDE};
	const int start[] = {y * WIDE + x, x * WIDE + WIDE - 1 - y, (HIGH - 1 - y) * WIDE + WIDE - 1 - x, (HIGH - 1 - x) * WIDE + y};
	const int top[] = {y, x, HIGH - y - h, HIGH - x - w};
	bool side = s_turn % 2;
	int across = step[s_turn];
	int down = step[(s_turn + 1) % 4];
	int next = side ? down : across;
	int rows = side ? w : h;
	int len = side ? h : w;

	for (int r = 0; r < rows; r++) {
		const uint16_t *from = s_strip + r * (side ? 1 : w);
		uint16_t *to = s_frame + start[s_turn] + r * (side ? across : down);
		for (int i = 0; i < len; i++, from += side ? w : 1, to += next)
			*to = *from;
	}
	ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(s_panel, 0, top[s_turn], WIDE, top[s_turn] + rows, s_frame));
}
