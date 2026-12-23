#include "nvs.h"
#include "nvs_flash.h"
#include "store.h"

static nvs_handle_t s_nvs;

void store_init(void)
{
	esp_err_t err = nvs_flash_init();

	if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
		ESP_ERROR_CHECK(nvs_flash_erase());
		err = nvs_flash_init();
	}
	ESP_ERROR_CHECK(err);
	ESP_ERROR_CHECK(nvs_open("monitor", NVS_READWRITE, &s_nvs));
}

bool store_get(const char *key, void *out, size_t n)
{
	size_t got = n;

	return nvs_get_blob(s_nvs, key, out, &got) == ESP_OK && got == n;
}

void store_set(const char *key, const void *data, size_t n)
{
	if (nvs_set_blob(s_nvs, key, data, n) == ESP_OK)
		nvs_commit(s_nvs);
}
