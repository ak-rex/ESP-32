#include <stdio.h>
#include "sdcard.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"
#include "driver/sdmmc_host.h"

static const char *TAG = "sdcard";
static sdmmc_card_t *s_card;

bool sdcard_mount(void)
{
	esp_vfs_fat_sdmmc_mount_config_t mount = {
		.format_if_mount_failed = false,
		.max_files = 8,
		.allocation_unit_size = 16 * 1024,
	};
	sdmmc_host_t host = SDMMC_HOST_DEFAULT();
	host.slot = SDMMC_HOST_SLOT_0;
	host.max_freq_khz = 20000;
	sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
	slot.clk = GPIO_NUM_43;
	slot.cmd = GPIO_NUM_44;
	slot.d0 = GPIO_NUM_39;
	slot.width = 1;
	slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
	esp_err_t err = esp_vfs_fat_sdmmc_mount(SDCARD_MOUNT, &host, &slot, &mount, &s_card);
	if (err != ESP_OK) {
		ESP_LOGW(TAG, "no SD card: %s", esp_err_to_name(err));
		s_card = NULL;
		return false;
	}
	sdmmc_card_print_info(stdout, s_card);
	return true;
}

bool sdcard_mounted(void)
{
	return s_card != NULL;
}
