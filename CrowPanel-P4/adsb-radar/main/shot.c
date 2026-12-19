#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/uart.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "lvgl.h"
#include "esp_lvgl_port.h"
#include "shot.h"

#define SHOT_UART UART_NUM_0
#define SHOT_BAUD_SLOW 115200
#define SHOT_BAUD_FAST 460800

static volatile bool s_busy;

bool shot_busy(void)
{
	return s_busy;
}

static uint32_t crc32(const uint8_t *p, size_t n)
{
	uint32_t c = 0xFFFFFFFFu;
	while (n--) {
		c ^= *p++;
		for (int k = 0; k < 8; k++)
			c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
	}
	return ~c;
}

static void send_shot(void)
{
	lvgl_port_lock(0);
	lv_draw_buf_t *buf = lv_snapshot_take(lv_screen_active(), LV_COLOR_FORMAT_RGB565);
	lvgl_port_unlock();
	if (!buf) {
		printf("SHOTFAIL\n");
		return;
	}
	uint32_t w = buf->header.w, h = buf->header.h, stride = buf->header.stride;
	size_t len = (size_t)stride * h;
	uint32_t crc = crc32(buf->data, len);
	char head[96];
	int n = snprintf(head, sizeof(head), "SHOT %lu %lu %lu %lu %08lx\n", (unsigned long)w, (unsigned long)h,
		(unsigned long)stride, (unsigned long)len, (unsigned long)crc);

	s_busy = true;
	esp_log_level_set("*", ESP_LOG_NONE);
	vTaskDelay(pdMS_TO_TICKS(200));
	uart_wait_tx_done(SHOT_UART, pdMS_TO_TICKS(200));
	printf("SHOTBAUD %d\n", SHOT_BAUD_FAST);
	fflush(stdout);
	uart_wait_tx_done(SHOT_UART, pdMS_TO_TICKS(200));
	vTaskDelay(pdMS_TO_TICKS(50));
	uart_set_baudrate(SHOT_UART, SHOT_BAUD_FAST);
	vTaskDelay(pdMS_TO_TICKS(300));
	uart_write_bytes(SHOT_UART, head, n);
	uart_write_bytes(SHOT_UART, buf->data, len);
	uart_write_bytes(SHOT_UART, "SHOTEND\n", 8);
	uart_wait_tx_done(SHOT_UART, pdMS_TO_TICKS(60000));
	vTaskDelay(pdMS_TO_TICKS(300));
	uart_set_baudrate(SHOT_UART, SHOT_BAUD_SLOW);
	esp_log_level_set("*", ESP_LOG_INFO);
	s_busy = false;

	lvgl_port_lock(0);
	lv_draw_buf_destroy(buf);
	lvgl_port_unlock();
}

static void shot_task(void *arg)
{
	char line[16];
	int n = 0;
	uint8_t c;

	for (;;) {
		if (uart_read_bytes(SHOT_UART, &c, 1, portMAX_DELAY) != 1)
			continue;
		if (c == '\r' || c == '\n') {
			line[n] = 0;
			if (strcmp(line, "shot") == 0)
				send_shot();
			n = 0;
		} else if (n < (int)sizeof(line) - 1) {
			line[n++] = (char)c;
		} else {
			n = 0;
		}
	}
}

void shot_start(void)
{
	if (uart_driver_install(SHOT_UART, 1024, 0, 0, NULL, 0) != ESP_OK) {
		ESP_LOGW("shot", "uart driver install failed, no screenshots");
		return;
	}
	if (xTaskCreatePinnedToCoreWithCaps(shot_task, "shot", 32768, NULL, 2, NULL, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS)
		ESP_LOGW("shot", "no memory for the shot task, no screenshots");
}
