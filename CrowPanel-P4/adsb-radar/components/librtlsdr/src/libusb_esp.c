#include <stdlib.h>
#include <string.h>
#include "libusb.h"
#include "rtlsdr_usb.h"
#include "usb/usb_host.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/queue.h"
#include "esp_intr_alloc.h"
#include "esp_log.h"

#define CTRL_DATA_MAX 512
#define BULK_MPS 512
#define DONE_QUEUE_LEN 64
#define CTRL_WAIT_MS 2000
#define RECOVER_AFTER_MS 6000
#define RECOVER_OFF_MS 500
#define RECOVER_TRIES 3

struct libusb_context {
	int unused;
};

struct libusb_device {
	struct libusb_device_descriptor desc;
	uint8_t addr;
};

struct libusb_device_handle {
	usb_device_handle_t hdl;
	libusb_device *dev;
};

static const char *TAG = "rtlsdr_usb";
static libusb_context s_ctx;
static libusb_device s_dev;
static libusb_device_handle s_handle;
static usb_device_info_t s_info;
static usb_host_client_handle_t s_client;
static SemaphoreHandle_t s_dev_sem;
static SemaphoreHandle_t s_ctrl_mutex;
static SemaphoreHandle_t s_ctrl_done;
static usb_transfer_t *s_ctrl;
static QueueHandle_t s_done_q;
static volatile bool s_present;
static volatile bool s_gone;
static volatile int s_pending_addr = -1;
static bool s_started;
static bool s_closing;
static SemaphoreHandle_t s_xfer_lock;
static struct libusb_transfer *s_last_xfer;

static enum libusb_transfer_status map_status(usb_transfer_status_t st)
{
	switch (st) {
	case USB_TRANSFER_STATUS_COMPLETED:
		return LIBUSB_TRANSFER_COMPLETED;
	case USB_TRANSFER_STATUS_TIMED_OUT:
		return LIBUSB_TRANSFER_TIMED_OUT;
	case USB_TRANSFER_STATUS_CANCELED:
		return LIBUSB_TRANSFER_CANCELLED;
	case USB_TRANSFER_STATUS_STALL:
		return LIBUSB_TRANSFER_STALL;
	case USB_TRANSFER_STATUS_NO_DEVICE:
		return LIBUSB_TRANSFER_NO_DEVICE;
	case USB_TRANSFER_STATUS_OVERFLOW:
		return LIBUSB_TRANSFER_OVERFLOW;
	default:
		return LIBUSB_TRANSFER_ERROR;
	}
}

static int status_to_error(usb_transfer_status_t st)
{
	switch (st) {
	case USB_TRANSFER_STATUS_COMPLETED:
		return LIBUSB_SUCCESS;
	case USB_TRANSFER_STATUS_TIMED_OUT:
		return LIBUSB_ERROR_TIMEOUT;
	case USB_TRANSFER_STATUS_STALL:
		return LIBUSB_ERROR_PIPE;
	case USB_TRANSFER_STATUS_NO_DEVICE:
		return LIBUSB_ERROR_NO_DEVICE;
	case USB_TRANSFER_STATUS_OVERFLOW:
		return LIBUSB_ERROR_OVERFLOW;
	default:
		return LIBUSB_ERROR_IO;
	}
}

static void client_event_cb(const usb_host_client_event_msg_t *msg, void *arg)
{
	if (msg->event == USB_HOST_CLIENT_EVENT_NEW_DEV) {
		s_pending_addr = msg->new_dev.address;
	} else if (msg->event == USB_HOST_CLIENT_EVENT_DEV_GONE) {
		if (msg->dev_gone.dev_hdl == s_handle.hdl) {
			s_present = false;
			s_gone = true;
		}
	}
}

static void open_device(uint8_t addr)
{
	usb_device_handle_t hdl;
	const usb_device_desc_t *dd;

	if (usb_host_device_open(s_client, addr, &hdl) != ESP_OK) {
		ESP_LOGW(TAG, "open addr %d failed", addr);
		return;
	}
	if (usb_host_get_device_descriptor(hdl, &dd) != ESP_OK || dd->bDeviceClass == USB_CLASS_HUB) {
		usb_host_device_close(s_client, hdl);
		return;
	}
	usb_host_device_info(hdl, &s_info);
	s_dev.addr = addr;
	s_dev.desc.bLength = dd->bLength;
	s_dev.desc.bDescriptorType = dd->bDescriptorType;
	s_dev.desc.bcdUSB = dd->bcdUSB;
	s_dev.desc.bDeviceClass = dd->bDeviceClass;
	s_dev.desc.bDeviceSubClass = dd->bDeviceSubClass;
	s_dev.desc.bDeviceProtocol = dd->bDeviceProtocol;
	s_dev.desc.bMaxPacketSize0 = dd->bMaxPacketSize0;
	s_dev.desc.idVendor = dd->idVendor;
	s_dev.desc.idProduct = dd->idProduct;
	s_dev.desc.bcdDevice = dd->bcdDevice;
	s_dev.desc.iManufacturer = dd->iManufacturer;
	s_dev.desc.iProduct = dd->iProduct;
	s_dev.desc.iSerialNumber = dd->iSerialNumber;
	s_dev.desc.bNumConfigurations = dd->bNumConfigurations;
	s_handle.dev = &s_dev;
	s_handle.hdl = hdl;
	s_gone = false;
	s_present = true;
	ESP_LOGI(TAG, "device %04x:%04x at addr %d, speed %d", dd->idVendor, dd->idProduct, addr, (int)s_info.speed);
	xSemaphoreGive(s_dev_sem);
}

static void close_device(void)
{
	if (!s_handle.hdl) {
		s_gone = false;
		return;
	}
	if (!s_closing) {
		usb_host_endpoint_halt(s_handle.hdl, 0x81);
		usb_host_endpoint_flush(s_handle.hdl, 0x81);
		s_closing = true;
	}
	if (usb_host_interface_release(s_client, s_handle.hdl, 0) == ESP_ERR_INVALID_STATE)
		return;
	usb_host_device_close(s_client, s_handle.hdl);
	s_handle.hdl = NULL;
	s_closing = false;
	s_gone = false;
	ESP_LOGW(TAG, "device gone");
	xSemaphoreTake(s_xfer_lock, portMAX_DELAY);
	if (s_last_xfer && !s_last_xfer->in_flight) {
		s_last_xfer->status = LIBUSB_TRANSFER_NO_DEVICE;
		s_last_xfer->actual_length = 0;
		xQueueSend(s_done_q, &s_last_xfer, 0);
	}
	xSemaphoreGive(s_xfer_lock);
}

static void host_lib_task(void *arg)
{
	for (;;) {
		uint32_t flags = 0;
		usb_host_lib_handle_events(portMAX_DELAY, &flags);
		if (flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS)
			usb_host_device_free_all();
	}
}

static void client_task(void *arg)
{
	uint8_t addrs[8];
	int n = 0;
	int tries = 0;
	TickType_t quiet_since = xTaskGetTickCount();

	if (usb_host_device_addr_list_fill(sizeof(addrs), addrs, &n) == ESP_OK) {
		for (int i = 0; i < n && s_handle.hdl == NULL; i++)
			open_device(addrs[i]);
	}
	for (;;) {
		usb_host_client_handle_events(s_client, pdMS_TO_TICKS(50));
		if (s_gone)
			close_device();
		if (s_pending_addr >= 0 && s_handle.hdl == NULL) {
			int a = s_pending_addr;
			s_pending_addr = -1;
			open_device((uint8_t)a);
		}
		if (s_handle.hdl) {
			quiet_since = xTaskGetTickCount();
			tries = 0;
		} else if (tries < RECOVER_TRIES && xTaskGetTickCount() - quiet_since > pdMS_TO_TICKS(RECOVER_AFTER_MS)) {
			n = 0;
			if (usb_host_device_addr_list_fill(sizeof(addrs), addrs, &n) == ESP_OK && n > 0) {
				tries++;
				ESP_LOGW(TAG, "USB device up but no dongle after %d ms, power cycling the port (%d/%d)", RECOVER_AFTER_MS, tries, RECOVER_TRIES);
				usb_host_lib_set_root_port_power(false);
				vTaskDelay(pdMS_TO_TICKS(RECOVER_OFF_MS));
				usb_host_lib_set_root_port_power(true);
			}
			quiet_since = xTaskGetTickCount();
		}
	}
}

esp_err_t rtlsdr_usb_start(void)
{
	if (s_started)
		return ESP_OK;
	usb_host_config_t cfg = {
		.skip_phy_setup = false,
		.intr_flags = ESP_INTR_FLAG_LEVEL1,
	};
	esp_err_t err = usb_host_install(&cfg);
	if (err != ESP_OK)
		return err;
	s_dev_sem = xSemaphoreCreateBinary();
	s_ctrl_mutex = xSemaphoreCreateMutex();
	s_ctrl_done = xSemaphoreCreateBinary();
	s_xfer_lock = xSemaphoreCreateMutex();
	s_done_q = xQueueCreate(DONE_QUEUE_LEN, sizeof(struct libusb_transfer *));
	xTaskCreatePinnedToCore(host_lib_task, "usb_lib", 4096, NULL, 10, NULL, 0);
	usb_host_client_config_t ccfg = {
		.is_synchronous = false,
		.max_num_event_msg = 5,
		.async = {
			.client_event_callback = client_event_cb,
			.callback_arg = NULL,
		},
	};
	err = usb_host_client_register(&ccfg, &s_client);
	if (err != ESP_OK)
		return err;
	err = usb_host_transfer_alloc(USB_SETUP_PACKET_SIZE + CTRL_DATA_MAX, 0, &s_ctrl);
	if (err != ESP_OK)
		return err;
	xTaskCreatePinnedToCore(client_task, "usb_client", 4096, NULL, 9, NULL, 0);
	s_started = true;
	return ESP_OK;
}

bool rtlsdr_usb_wait_device(TickType_t timeout)
{
	if (s_present)
		return true;
	return xSemaphoreTake(s_dev_sem, timeout) == pdTRUE && s_present;
}

bool rtlsdr_usb_device_present(void)
{
	return s_present;
}

uint16_t rtlsdr_usb_vid(void)
{
	return s_present ? s_dev.desc.idVendor : 0;
}

uint16_t rtlsdr_usb_pid(void)
{
	return s_present ? s_dev.desc.idProduct : 0;
}

int rtlsdr_usb_speed(void)
{
	return s_present ? (int)s_info.speed : -1;
}

int libusb_init(libusb_context **ctx)
{
	if (!s_started)
		return LIBUSB_ERROR_OTHER;
	if (ctx)
		*ctx = &s_ctx;
	return LIBUSB_SUCCESS;
}

void libusb_exit(libusb_context *ctx)
{
}

ssize_t libusb_get_device_list(libusb_context *ctx, libusb_device ***list)
{
	libusb_device **l = calloc(2, sizeof(libusb_device *));
	if (!l)
		return LIBUSB_ERROR_NO_MEM;
	if (s_present)
		l[0] = &s_dev;
	*list = l;
	return s_present ? 1 : 0;
}

void libusb_free_device_list(libusb_device **list, int unref_devices)
{
	free(list);
}

int libusb_get_device_descriptor(libusb_device *dev, struct libusb_device_descriptor *desc)
{
	if (!dev)
		return LIBUSB_ERROR_INVALID_PARAM;
	memcpy(desc, &dev->desc, sizeof(*desc));
	return LIBUSB_SUCCESS;
}

libusb_device *libusb_get_device(libusb_device_handle *dev_handle)
{
	return dev_handle ? dev_handle->dev : NULL;
}

int libusb_open(libusb_device *dev, libusb_device_handle **dev_handle)
{
	if (dev != &s_dev || !s_present)
		return LIBUSB_ERROR_NO_DEVICE;
	*dev_handle = &s_handle;
	return LIBUSB_SUCCESS;
}

void libusb_close(libusb_device_handle *dev_handle)
{
}

int libusb_kernel_driver_active(libusb_device_handle *dev_handle, int interface_number)
{
	return 0;
}

int libusb_detach_kernel_driver(libusb_device_handle *dev_handle, int interface_number)
{
	return LIBUSB_SUCCESS;
}

int libusb_attach_kernel_driver(libusb_device_handle *dev_handle, int interface_number)
{
	return LIBUSB_SUCCESS;
}

int libusb_claim_interface(libusb_device_handle *dev_handle, int interface_number)
{
	if (!dev_handle || !dev_handle->hdl)
		return LIBUSB_ERROR_NO_DEVICE;
	esp_err_t err = usb_host_interface_claim(s_client, dev_handle->hdl, interface_number, 0);
	if (err != ESP_OK) {
		ESP_LOGE(TAG, "claim interface %d: %s", interface_number, esp_err_to_name(err));
		return LIBUSB_ERROR_BUSY;
	}
	return LIBUSB_SUCCESS;
}

int libusb_release_interface(libusb_device_handle *dev_handle, int interface_number)
{
	if (!dev_handle || !dev_handle->hdl)
		return LIBUSB_ERROR_NO_DEVICE;
	if (!s_present || s_closing)
		return LIBUSB_SUCCESS;
	return usb_host_interface_release(s_client, dev_handle->hdl, interface_number) == ESP_OK ? LIBUSB_SUCCESS : LIBUSB_ERROR_NOT_FOUND;
}

int libusb_reset_device(libusb_device_handle *dev_handle)
{
	return LIBUSB_SUCCESS;
}

static const usb_str_desc_t *string_for(uint8_t idx)
{
	if (idx == 0)
		return NULL;
	if (idx == s_dev.desc.iManufacturer)
		return s_info.str_desc_manufacturer;
	if (idx == s_dev.desc.iProduct)
		return s_info.str_desc_product;
	if (idx == s_dev.desc.iSerialNumber)
		return s_info.str_desc_serial_num;
	return NULL;
}

int libusb_get_string_descriptor_ascii(libusb_device_handle *dev_handle, uint8_t desc_index, unsigned char *data, int length)
{
	const usb_str_desc_t *s = string_for(desc_index);
	int i = 0;

	if (!s || length <= 0)
		return LIBUSB_ERROR_NOT_FOUND;
	int n = (s->bLength - 2) / 2;
	for (; i < n && i < length - 1; i++) {
		uint16_t c = s->wData[i];
		data[i] = c < 0x80 ? (unsigned char)c : '?';
	}
	data[i] = 0;
	return i;
}

static void ctrl_cb(usb_transfer_t *t)
{
	xSemaphoreGive(s_ctrl_done);
}

int libusb_control_transfer(libusb_device_handle *dev_handle, uint8_t request_type, uint8_t bRequest, uint16_t wValue, uint16_t wIndex, unsigned char *data, uint16_t wLength, unsigned int timeout)
{
	int r;

	if (!dev_handle || !dev_handle->hdl || !s_present)
		return LIBUSB_ERROR_NO_DEVICE;
	if (wLength > CTRL_DATA_MAX)
		return LIBUSB_ERROR_INVALID_PARAM;
	xSemaphoreTake(s_ctrl_mutex, portMAX_DELAY);
	usb_setup_packet_t *setup = (usb_setup_packet_t *)s_ctrl->data_buffer;
	setup->bmRequestType = request_type;
	setup->bRequest = bRequest;
	setup->wValue = wValue;
	setup->wIndex = wIndex;
	setup->wLength = wLength;
	if (!(request_type & LIBUSB_ENDPOINT_IN) && wLength)
		memcpy(s_ctrl->data_buffer + USB_SETUP_PACKET_SIZE, data, wLength);
	s_ctrl->num_bytes = USB_SETUP_PACKET_SIZE + wLength;
	s_ctrl->device_handle = dev_handle->hdl;
	s_ctrl->bEndpointAddress = 0;
	s_ctrl->callback = ctrl_cb;
	s_ctrl->context = NULL;
	s_ctrl->timeout_ms = timeout;
	if (usb_host_transfer_submit_control(s_client, s_ctrl) != ESP_OK) {
		r = LIBUSB_ERROR_IO;
	} else if (xSemaphoreTake(s_ctrl_done, pdMS_TO_TICKS(CTRL_WAIT_MS)) != pdTRUE) {
		ESP_LOGE(TAG, "control transfer req %02x val %04x idx %04x stuck", bRequest, wValue, wIndex);
		usb_transfer_t *fresh = NULL;
		if (usb_host_transfer_alloc(USB_SETUP_PACKET_SIZE + CTRL_DATA_MAX, 0, &fresh) == ESP_OK)
			s_ctrl = fresh;
		r = LIBUSB_ERROR_TIMEOUT;
	} else if (s_ctrl->status != USB_TRANSFER_STATUS_COMPLETED) {
		r = status_to_error(s_ctrl->status);
	} else {
		r = s_ctrl->actual_num_bytes - USB_SETUP_PACKET_SIZE;
		if (r < 0)
			r = 0;
		if ((request_type & LIBUSB_ENDPOINT_IN) && r)
			memcpy(data, s_ctrl->data_buffer + USB_SETUP_PACKET_SIZE, r);
	}
	xSemaphoreGive(s_ctrl_mutex);
	return r;
}

static void sync_bulk_cb(usb_transfer_t *t)
{
	xSemaphoreGive((SemaphoreHandle_t)t->context);
}

int libusb_bulk_transfer(libusb_device_handle *dev_handle, unsigned char endpoint, unsigned char *data, int length, int *actual_length, unsigned int timeout)
{
	usb_transfer_t *t = NULL;
	int want = (length + BULK_MPS - 1) / BULK_MPS * BULK_MPS;
	int r;

	if (!dev_handle || !dev_handle->hdl || !s_present)
		return LIBUSB_ERROR_NO_DEVICE;
	if (usb_host_transfer_alloc(want, 0, &t) != ESP_OK)
		return LIBUSB_ERROR_NO_MEM;
	SemaphoreHandle_t done = xSemaphoreCreateBinary();
	t->device_handle = dev_handle->hdl;
	t->bEndpointAddress = endpoint;
	t->num_bytes = want;
	t->callback = sync_bulk_cb;
	t->context = done;
	t->timeout_ms = timeout;
	if (!(endpoint & LIBUSB_ENDPOINT_IN))
		memcpy(t->data_buffer, data, length);
	if (usb_host_transfer_submit(t) != ESP_OK) {
		r = LIBUSB_ERROR_IO;
	} else {
		xSemaphoreTake(done, timeout ? pdMS_TO_TICKS(timeout + CTRL_WAIT_MS) : portMAX_DELAY);
		r = status_to_error(t->status);
		int n = t->actual_num_bytes < length ? t->actual_num_bytes : length;
		if ((endpoint & LIBUSB_ENDPOINT_IN) && n > 0)
			memcpy(data, t->data_buffer, n);
		if (actual_length)
			*actual_length = n;
	}
	usb_host_transfer_free(t);
	vSemaphoreDelete(done);
	return r;
}

struct libusb_transfer *libusb_alloc_transfer(int iso_packets)
{
	return calloc(1, sizeof(struct libusb_transfer));
}

void libusb_free_transfer(struct libusb_transfer *transfer)
{
	if (!transfer)
		return;
	for (int i = 0; transfer->in_flight && i < CTRL_WAIT_MS; i += 10)
		vTaskDelay(pdMS_TO_TICKS(10));
	xSemaphoreTake(s_xfer_lock, portMAX_DELAY);
	if (s_last_xfer == transfer)
		s_last_xfer = NULL;
	if (s_done_q)
		xQueueReset(s_done_q);
	xSemaphoreGive(s_xfer_lock);
	if (transfer->in_flight) {
		ESP_LOGE(TAG, "transfer still in flight after %d ms, leaking it", CTRL_WAIT_MS);
		transfer->callback = NULL;
		transfer->buffer = NULL;
		return;
	}
	if (transfer->priv)
		usb_host_transfer_free((usb_transfer_t *)transfer->priv);
	free(transfer);
}

static void bulk_cb(usb_transfer_t *ut)
{
	struct libusb_transfer *x = (struct libusb_transfer *)ut->context;
	x->status = s_present ? map_status(ut->status) : LIBUSB_TRANSFER_NO_DEVICE;
	x->actual_length = ut->actual_num_bytes < x->length ? ut->actual_num_bytes : x->length;
	x->in_flight = 0;
	xQueueSend(s_done_q, &x, 0);
}

int libusb_submit_transfer(struct libusb_transfer *transfer)
{
	usb_transfer_t *ut = (usb_transfer_t *)transfer->priv;
	int want = (transfer->length + BULK_MPS - 1) / BULK_MPS * BULK_MPS;

	s_last_xfer = transfer;
	if (!s_present || s_closing || !transfer->dev_handle || !transfer->dev_handle->hdl) {
		transfer->status = LIBUSB_TRANSFER_NO_DEVICE;
		transfer->actual_length = 0;
		xQueueSend(s_done_q, &transfer, 0);
		return LIBUSB_ERROR_NO_DEVICE;
	}
	if (!ut || (int)ut->data_buffer_size < want) {
		if (ut)
			usb_host_transfer_free(ut);
		ut = NULL;
		if (usb_host_transfer_alloc(want, 0, &ut) != ESP_OK) {
			transfer->priv = NULL;
			return LIBUSB_ERROR_NO_MEM;
		}
		transfer->priv = ut;
	}
	ut->device_handle = transfer->dev_handle->hdl;
	ut->bEndpointAddress = transfer->endpoint;
	ut->num_bytes = want;
	ut->callback = bulk_cb;
	ut->context = transfer;
	ut->timeout_ms = transfer->timeout;
	transfer->in_flight = 1;
	if (usb_host_transfer_submit(ut) != ESP_OK) {
		transfer->in_flight = 0;
		transfer->status = s_present ? LIBUSB_TRANSFER_ERROR : LIBUSB_TRANSFER_NO_DEVICE;
		transfer->actual_length = 0;
		xQueueSend(s_done_q, &transfer, 0);
		return LIBUSB_ERROR_IO;
	}
	return LIBUSB_SUCCESS;
}

int libusb_cancel_transfer(struct libusb_transfer *transfer)
{
	if (!transfer->in_flight)
		return LIBUSB_ERROR_NOT_FOUND;
	if (!transfer->dev_handle || !transfer->dev_handle->hdl)
		return LIBUSB_ERROR_NO_DEVICE;
	usb_host_endpoint_halt(transfer->dev_handle->hdl, transfer->endpoint);
	usb_host_endpoint_flush(transfer->dev_handle->hdl, transfer->endpoint);
	usb_host_endpoint_clear(transfer->dev_handle->hdl, transfer->endpoint);
	return LIBUSB_SUCCESS;
}

static void deliver(struct libusb_transfer *x)
{
	usb_transfer_t *ut = (usb_transfer_t *)x->priv;
	if (x->status == LIBUSB_TRANSFER_COMPLETED && x->actual_length > 0 && ut && x->buffer && x->buffer != ut->data_buffer)
		memcpy(x->buffer, ut->data_buffer, x->actual_length);
	if (x->callback)
		x->callback(x);
}

int libusb_handle_events_timeout_completed(libusb_context *ctx, struct timeval *tv, int *completed)
{
	struct libusb_transfer *x;
	TickType_t wait = tv ? pdMS_TO_TICKS(tv->tv_sec * 1000 + tv->tv_usec / 1000) : portMAX_DELAY;

	if (completed && *completed)
		return LIBUSB_SUCCESS;
	if (xQueueReceive(s_done_q, &x, wait) != pdTRUE)
		return LIBUSB_SUCCESS;
	do {
		deliver(x);
		if (completed && *completed)
			break;
	} while (xQueueReceive(s_done_q, &x, 0) == pdTRUE);
	return LIBUSB_SUCCESS;
}

unsigned char *libusb_dev_mem_alloc(libusb_device_handle *dev_handle, size_t length)
{
	return NULL;
}

int libusb_dev_mem_free(libusb_device_handle *dev_handle, unsigned char *buffer, size_t length)
{
	return LIBUSB_SUCCESS;
}
