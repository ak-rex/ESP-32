#include "display.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_ldo_regulator.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_ek79007.h"
#include "esp_lvgl_port.h"
#include "driver/i2c_master.h"
#include "esp_lcd_touch_gt911.h"

#define LCD_GPIO_BLIGHT GPIO_NUM_31
#define BLIGHT_PWM_HZ 30000
#define TOUCH_I2C_PORT 0
#define TOUCH_GPIO_SDA 45
#define TOUCH_GPIO_SCL 46
#define TOUCH_GPIO_RST 40
#define TOUCH_GPIO_INT 42

static const char *TAG = "display";

static void backlight_on(uint32_t percent)
{
	const gpio_config_t io = {
		.pin_bit_mask = 1ULL << LCD_GPIO_BLIGHT,
		.mode = GPIO_MODE_OUTPUT,
	};
	ESP_ERROR_CHECK(gpio_config(&io));
	const ledc_timer_config_t timer = {
		.clk_cfg = LEDC_USE_PLL_DIV_CLK,
		.duty_resolution = LEDC_TIMER_11_BIT,
		.freq_hz = BLIGHT_PWM_HZ,
		.speed_mode = LEDC_LOW_SPEED_MODE,
		.timer_num = LEDC_TIMER_0,
	};
	const ledc_channel_config_t ch = {
		.gpio_num = LCD_GPIO_BLIGHT,
		.speed_mode = LEDC_LOW_SPEED_MODE,
		.channel = LEDC_CHANNEL_0,
		.timer_sel = LEDC_TIMER_0,
		.duty = 0,
	};
	ESP_ERROR_CHECK(ledc_timer_config(&timer));
	ESP_ERROR_CHECK(ledc_channel_config(&ch));
	ESP_ERROR_CHECK(ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, percent * 18 + 200));
	ESP_ERROR_CHECK(ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0));
}

lv_display_t *display_start(void)
{
	esp_ldo_channel_handle_t ldo3 = NULL;
	esp_ldo_channel_config_t ldo3_cfg = {.chan_id = 3, .voltage_mv = 2500};
	ESP_ERROR_CHECK(esp_ldo_acquire_channel(&ldo3_cfg, &ldo3));
	esp_ldo_channel_handle_t ldo4 = NULL;
	esp_ldo_channel_config_t ldo4_cfg = {.chan_id = 4, .voltage_mv = 3300};
	ESP_ERROR_CHECK(esp_ldo_acquire_channel(&ldo4_cfg, &ldo4));

	esp_lcd_dsi_bus_handle_t bus = NULL;
	esp_lcd_dsi_bus_config_t bus_cfg = EK79007_PANEL_BUS_DSI_2CH_CONFIG();
	ESP_ERROR_CHECK(esp_lcd_new_dsi_bus(&bus_cfg, &bus));
	esp_lcd_panel_io_handle_t io = NULL;
	esp_lcd_dbi_io_config_t dbi_cfg = EK79007_PANEL_IO_DBI_CONFIG();
	ESP_ERROR_CHECK(esp_lcd_new_panel_io_dbi(bus, &dbi_cfg, &io));

	esp_lcd_dpi_panel_config_t dpi_cfg = {
		.dpi_clk_src = MIPI_DSI_DPI_CLK_SRC_DEFAULT,
		.dpi_clock_freq_mhz = 51,
		.virtual_channel = 0,
		.pixel_format = LCD_COLOR_PIXEL_FORMAT_RGB565,
		.num_fbs = 2,
		.video_timing = {
			.h_size = DISPLAY_W,
			.v_size = DISPLAY_H,
			.hsync_back_porch = 160,
			.hsync_pulse_width = 70,
			.hsync_front_porch = 160,
			.vsync_back_porch = 23,
			.vsync_pulse_width = 10,
			.vsync_front_porch = 12,
		},
		.flags.use_dma2d = true,
	};
	ek79007_vendor_config_t vendor = {
		.mipi_config = {
			.dsi_bus = bus,
			.dpi_config = &dpi_cfg,
			.lane_num = 2,
		},
	};
	const esp_lcd_panel_dev_config_t panel_cfg = {
		.reset_gpio_num = -1,
		.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
		.bits_per_pixel = 16,
		.vendor_config = &vendor,
	};
	esp_lcd_panel_handle_t panel = NULL;
	ESP_ERROR_CHECK(esp_lcd_new_panel_ek79007(io, &panel_cfg, &panel));
	ESP_ERROR_CHECK(esp_lcd_panel_reset(panel));
	ESP_ERROR_CHECK(esp_lcd_panel_init(panel));

	lvgl_port_cfg_t port_cfg = ESP_LVGL_PORT_INIT_CONFIG();
	port_cfg.task_affinity = 0;
	port_cfg.task_stack = 12288;
	ESP_ERROR_CHECK(lvgl_port_init(&port_cfg));

	const lvgl_port_display_cfg_t disp_cfg = {
		.io_handle = io,
		.panel_handle = panel,
		.buffer_size = DISPLAY_W * DISPLAY_H,
		.double_buffer = true,
		.hres = DISPLAY_W,
		.vres = DISPLAY_H,
		.color_format = LV_COLOR_FORMAT_RGB565,
		.flags = {
			.buff_spiram = true,
			.direct_mode = true,
		},
	};
	const lvgl_port_display_dsi_cfg_t dsi_cfg = {
		.flags = {
			.avoid_tearing = true,
		},
	};
	lv_display_t *disp = lvgl_port_add_disp_dsi(&disp_cfg, &dsi_cfg);
	backlight_on(100);
	ESP_LOGI(TAG, "display %dx%d up", DISPLAY_W, DISPLAY_H);
	touch_start(disp);
	return disp;
}

bool touch_start(lv_display_t *disp)
{
	i2c_master_bus_handle_t bus = NULL;
	const i2c_master_bus_config_t bus_cfg = {
		.i2c_port = TOUCH_I2C_PORT,
		.sda_io_num = TOUCH_GPIO_SDA,
		.scl_io_num = TOUCH_GPIO_SCL,
		.clk_source = I2C_CLK_SRC_DEFAULT,
		.glitch_ignore_cnt = 7,
		.flags.enable_internal_pullup = true,
	};
	if (i2c_new_master_bus(&bus_cfg, &bus) != ESP_OK) {
		ESP_LOGE(TAG, "touch: i2c bus failed");
		return false;
	}
	esp_lcd_panel_io_i2c_config_t io_cfg = ESP_LCD_TOUCH_IO_I2C_GT911_CONFIG();
	io_cfg.scl_speed_hz = 400000;
	esp_lcd_touch_config_t tp_cfg = {
		.x_max = DISPLAY_W,
		.y_max = DISPLAY_H,
		.rst_gpio_num = TOUCH_GPIO_RST,
		.int_gpio_num = TOUCH_GPIO_INT,
		.levels = {
			.reset = 0,
			.interrupt = 0,
		},
	};
	const uint32_t addrs[2] = {ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS, ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS_BACKUP};
	esp_lcd_touch_handle_t tp = NULL;
	for (int i = 0; i < 2 && tp == NULL; i++) {
		esp_lcd_panel_io_handle_t tp_io = NULL;
		io_cfg.dev_addr = addrs[i];
		if (esp_lcd_new_panel_io_i2c(bus, &io_cfg, &tp_io) != ESP_OK)
			continue;
		if (esp_lcd_touch_new_i2c_gt911(tp_io, &tp_cfg, &tp) != ESP_OK) {
			tp = NULL;
			esp_lcd_panel_io_del(tp_io);
		} else {
			ESP_LOGI(TAG, "touch: GT911 at 0x%02lx", (unsigned long)addrs[i]);
		}
	}
	if (tp == NULL) {
		ESP_LOGE(TAG, "touch: GT911 not found");
		return false;
	}
	const lvgl_port_touch_cfg_t touch_cfg = {
		.disp = disp,
		.handle = tp,
	};
	if (lvgl_port_add_touch(&touch_cfg) == NULL) {
		ESP_LOGE(TAG, "touch: lvgl_port_add_touch failed");
		return false;
	}
	return true;
}
