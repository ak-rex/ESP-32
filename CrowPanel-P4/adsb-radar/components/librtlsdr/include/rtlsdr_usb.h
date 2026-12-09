#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "freertos/FreeRTOS.h"

esp_err_t rtlsdr_usb_start(void);
bool rtlsdr_usb_wait_device(TickType_t timeout);
bool rtlsdr_usb_device_present(void);
uint16_t rtlsdr_usb_vid(void);
uint16_t rtlsdr_usb_pid(void);
int rtlsdr_usb_speed(void);
