#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "gt911.h"
#include "ui.h"

#if CONFIG_IDF_TARGET_ESP32P4
#define PIN_SDA 45
#define PIN_SCL 46
#define PIN_RST 40
#define PIN_INT 42
#define TURNED 0
#else
#define PIN_SDA 33
#define PIN_SCL 32
#define PIN_RST 25
#define PIN_INT 21
#define TURNED 1
#endif
#define CLOCK_HZ 400000
#define WAIT_MS 20
#define REG_SIZE 0x8048
#define REG_STATUS 0x814E
#define REG_POINT 0x8150
#define READY 0x80
#define COUNT 0x0F
#define LOST_US 200000

static i2c_master_dev_handle_t s_dev;
static int s_max_x;
static int s_max_y;
static bool s_down;
static int s_x;
static int s_y;
static int64_t s_seen;

static esp_err_t get(uint16_t reg, uint8_t *out, size_t n)
{
	const uint8_t at[2] = {reg >> 8, reg & 0xFF};

	return i2c_master_transmit_receive(s_dev, at, sizeof(at), out, n, WAIT_MS);
}

static esp_err_t put(uint16_t reg, uint8_t v)
{
	const uint8_t msg[3] = {reg >> 8, reg & 0xFF, v};

	return i2c_master_transmit(s_dev, msg, sizeof(msg), WAIT_MS);
}

static void reset(void)
{
	gpio_reset_pin(PIN_RST);
	gpio_reset_pin(PIN_INT);
	gpio_set_level(PIN_RST, 0);
	gpio_set_level(PIN_INT, 0);
	gpio_set_direction(PIN_RST, GPIO_MODE_OUTPUT);
	gpio_set_direction(PIN_INT, GPIO_MODE_OUTPUT);
	vTaskDelay(pdMS_TO_TICKS(12));
	gpio_set_level(PIN_RST, 1);
	vTaskDelay(pdMS_TO_TICKS(60));
	gpio_set_direction(PIN_INT, GPIO_MODE_INPUT);
	gpio_set_pull_mode(PIN_INT, GPIO_FLOATING);
	vTaskDelay(pdMS_TO_TICKS(50));
}

bool gt911_init(void)
{
	static const uint8_t address[] = {0x5D, 0x14};
	i2c_master_bus_handle_t bus;
	const i2c_master_bus_config_t cfg = {
		.i2c_port = I2C_NUM_0,
		.sda_io_num = PIN_SDA,
		.scl_io_num = PIN_SCL,
		.clk_source = I2C_CLK_SRC_DEFAULT,
		.glitch_ignore_cnt = 7,
		.flags.enable_internal_pullup = true,
	};
	uint8_t size[4];

	reset();
	ESP_ERROR_CHECK(i2c_new_master_bus(&cfg, &bus));
	for (int i = 0; i < sizeof(address) && !s_dev; i++) {
		const i2c_device_config_t dev = {
			.dev_addr_length = I2C_ADDR_BIT_LEN_7,
			.device_address = address[i],
			.scl_speed_hz = CLOCK_HZ,
		};
		if (i2c_master_probe(bus, address[i], WAIT_MS) == ESP_OK)
			ESP_ERROR_CHECK(i2c_master_bus_add_device(bus, &dev, &s_dev));
	}
	if (!s_dev) {
		i2c_del_master_bus(bus);
		return false;
	}
	s_max_x = TURNED ? ui_short() : ui_long();
	s_max_y = TURNED ? ui_long() : ui_short();
	if (get(REG_SIZE, size, sizeof(size)) == ESP_OK) {
		int w = size[0] | size[1] << 8;
		int h = size[2] | size[3] << 8;
		if (w && h) {
			s_max_x = w;
			s_max_y = h;
		}
	}
	put(REG_STATUS, 0);
	return true;
}

bool gt911_read(int *x, int *y)
{
	int64_t now = esp_timer_get_time();
	uint8_t status;
	uint8_t p[4];

	if (get(REG_STATUS, &status, 1) == ESP_OK && status & READY) {
		s_down = status & COUNT && get(REG_POINT, p, sizeof(p)) == ESP_OK;
		put(REG_STATUS, 0);
		s_seen = now;
		if (s_down) {
			int px = p[0] | p[1] << 8;
			int py = p[2] | p[3] << 8;
			s_x = TURNED ? ui_long() - 1 - py * ui_long() / s_max_y : px * ui_long() / s_max_x;
			s_y = TURNED ? px * ui_short() / s_max_x : py * ui_short() / s_max_y;
		}
	} else if (now - s_seen > LOST_US) {
		s_down = false;
	}
	*x = s_x;
	*y = s_y;
	return s_down;
}
