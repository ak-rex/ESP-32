#include <string.h>
#include <unistd.h>
#include "esp_bt.h"
#include "esp_bt_device.h"
#include "esp_bt_main.h"
#include "esp_gap_bt_api.h"
#include "esp_spp_api.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "radio.h"
#include "store.h"

#define NAME "CYD Sys Monitor"
#define CHANNEL 22
#define SECURITY (ESP_SPP_SEC_AUTHENTICATE | ESP_SPP_SEC_ENCRYPT)
#define SEND_BYTES 2048
#define MAX_NEWS 24
#define MAX_BONDS 8
#define MINOR_DISPLAY 4
#define SECOND 1000000LL
#define SOON_US (2 * SECOND)
#define LATER_US (10 * SECOND)
#define SILENT_US (10 * SECOND)
#define PAIRING_US (180 * SECOND)
#define STUCK_US (180 * SECOND)

typedef enum {
	NEWS_READY,
	NEWS_LINK,
	NEWS_OPEN,
	NEWS_CLOSED,
	NEWS_NUMBER,
	NEWS_KEY,
} news_kind_t;

typedef struct {
	news_kind_t kind;
	bool good;
	int fd;
	uint32_t value;
	esp_bd_addr_t who;
	char name[RADIO_NAME];
} news_t;

typedef struct {
	esp_bd_addr_t addr;
	char name[RADIO_NAME];
} pc_t;

static QueueHandle_t s_news;
static radio_t s_now = {.name = NAME};
static bool s_changed;
static pc_t s_pc;
static bool s_known;
static bool s_near;
static bool s_busy;
static bool s_leaving;
static int s_fd = -1;
static uint32_t s_handle;
static int64_t s_since;
static int64_t s_heard;
static int64_t s_call_at;
static int64_t s_until;
static esp_bd_addr_t s_guest;

static void plain(char *out, const char *name)
{
	int n = 0;

	for (; *name && n < RADIO_NAME - 1; name++)
		if ((*name & 0xC0) != 0x80)
			out[n++] = *name >= ' ' && *name <= '~' ? *name : '?';
	out[n] = 0;
}

static void on_spp(esp_spp_cb_event_t event, esp_spp_cb_param_t *p)
{
	news_t n = {.kind = NEWS_CLOSED};

	switch (event) {
	case ESP_SPP_INIT_EVT:
		if (p->init.status == ESP_SPP_SUCCESS)
			esp_spp_vfs_register();
		return;
	case ESP_SPP_VFS_REGISTER_EVT:
		if (p->vfs_register.status != ESP_SPP_SUCCESS)
			return;
		n.kind = NEWS_READY;
		break;
	case ESP_SPP_CL_INIT_EVT:
		if (p->cl_init.status == ESP_SPP_SUCCESS)
			return;
		break;
	case ESP_SPP_OPEN_EVT:
		if (p->open.status != ESP_SPP_SUCCESS)
			break;
		n.kind = NEWS_OPEN;
		n.fd = p->open.fd;
		n.value = p->open.handle;
		break;
	case ESP_SPP_CLOSE_EVT:
		if (p->close.status == ESP_SPP_NO_CONNECTION || p->close.status == ESP_SPP_FAILURE)
			return;
		break;
	default:
		return;
	}
	xQueueSend(s_news, &n, 0);
}

static void on_gap(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t *p)
{
	esp_bt_pin_code_t none = {0};
	news_t n = {.kind = NEWS_LINK};

	switch (event) {
	case ESP_BT_GAP_ACL_CONN_CMPL_STAT_EVT:
		n.good = p->acl_conn_cmpl_stat.stat == ESP_BT_STATUS_SUCCESS;
		memcpy(n.who, p->acl_conn_cmpl_stat.bda, sizeof(n.who));
		break;
	case ESP_BT_GAP_ACL_DISCONN_CMPL_STAT_EVT:
		memcpy(n.who, p->acl_disconn_cmpl_stat.bda, sizeof(n.who));
		break;
	case ESP_BT_GAP_PIN_REQ_EVT:
		esp_bt_gap_pin_reply(p->pin_req.bda, false, 0, none);
		return;
	case ESP_BT_GAP_CFM_REQ_EVT:
		n.kind = NEWS_NUMBER;
		n.value = p->cfm_req.num_val;
		memcpy(n.who, p->cfm_req.bda, sizeof(n.who));
		break;
	case ESP_BT_GAP_KEY_NOTIF_EVT:
		n.kind = NEWS_NUMBER;
		n.good = true;
		n.value = p->key_notif.passkey;
		memcpy(n.who, p->key_notif.bda, sizeof(n.who));
		break;
	case ESP_BT_GAP_AUTH_CMPL_EVT:
		n.kind = NEWS_KEY;
		n.good = p->auth_cmpl.stat == ESP_BT_STATUS_SUCCESS;
		n.value = p->auth_cmpl.lk_type;
		memcpy(n.who, p->auth_cmpl.bda, sizeof(n.who));
		plain(n.name, (const char *)p->auth_cmpl.device_name);
		break;
	default:
		return;
	}
	xQueueSend(s_news, &n, 0);
}

static void become(radio_state_t state)
{
	s_now.state = state;
	s_changed = true;
}

bool radio_pairing(void)
{
	return s_now.state >= RADIO_PAIRING;
}

static bool is_pc(const esp_bd_addr_t who)
{
	return !memcmp(who, s_pc.addr, sizeof(s_pc.addr));
}

static bool bonded(const esp_bd_addr_t who)
{
	esp_bd_addr_t bond[MAX_BONDS];
	int n = MAX_BONDS;

	if (esp_bt_gap_get_bond_device_list(&n, bond) != ESP_OK)
		return false;
	for (int i = 0; i < n; i++)
		if (!memcmp(bond[i], who, sizeof(bond[i])))
			return true;
	return false;
}

static void let_in(bool on)
{
	esp_bt_gap_set_scan_mode(on ? ESP_BT_CONNECTABLE : ESP_BT_NON_CONNECTABLE, on ? ESP_BT_GENERAL_DISCOVERABLE : ESP_BT_NON_DISCOVERABLE);
}

static void hang_up(void)
{
	if (s_fd < 0 || s_leaving)
		return;
	s_leaving = true;
	s_since = esp_timer_get_time();
	esp_spp_disconnect(s_handle);
	if (!radio_pairing())
		become(RADIO_LOOKING);
}

static void forget(void)
{
	esp_bt_gap_remove_bond_device(s_pc.addr);
	memset(&s_pc, 0, sizeof(s_pc));
	store_set("pc", &s_pc, sizeof(s_pc));
	s_known = false;
}

static void remember(const news_t *n)
{
	if (s_known && !is_pc(n->who))
		esp_bt_gap_remove_bond_device(s_pc.addr);
	memcpy(s_pc.addr, n->who, sizeof(s_pc.addr));
	strcpy(s_pc.name, n->name[0] ? n->name : "your PC");
	strcpy(s_now.pc, s_pc.name);
	store_set("pc", &s_pc, sizeof(s_pc));
	s_known = true;
	s_near = true;
}

static void on_ready(void)
{
	esp_bd_addr_t bond[MAX_BONDS];
	int n = MAX_BONDS;

	store_get("pc", &s_pc, sizeof(s_pc));
	s_pc.name[RADIO_NAME - 1] = 0;
	strcpy(s_now.pc, s_pc.name);
	if (esp_bt_gap_get_bond_device_list(&n, bond) != ESP_OK)
		n = 0;
	for (int i = 0; i < n; i++)
		if (!is_pc(bond[i]))
			esp_bt_gap_remove_bond_device(bond[i]);
	s_known = bonded(s_pc.addr);
	let_in(false);
	become(s_known ? RADIO_LOOKING : RADIO_ALONE);
}

static void on_closed(int64_t now)
{
	bool was_open = s_fd >= 0;

	if (!s_busy)
		return;
	s_busy = false;
	s_leaving = false;
	s_fd = -1;
	s_call_at = now + (was_open || s_near ? SOON_US : LATER_US);
	if (!radio_pairing() && s_known)
		become(was_open ? RADIO_LOOKING : s_near ? RADIO_REFUSED : RADIO_UNANSWERED);
}

static void on_number(const news_t *n)
{
	if (s_now.state != RADIO_PAIRING) {
		if (!n->good)
			esp_bt_gap_ssp_confirm_reply((uint8_t *)n->who, false);
		if (s_known && is_pc(n->who) && !radio_pairing()) {
			forget();
			become(RADIO_ALONE);
		}
		return;
	}
	memcpy(s_guest, n->who, sizeof(s_guest));
	s_now.number = n->value;
	become(n->good ? RADIO_AGREED : RADIO_NUMBER);
}

static void on_key(const news_t *n, int64_t now)
{
	bool strong = n->value == ESP_BT_LINK_KEY_AUTHED_COMB_P192 || n->value == ESP_BT_LINK_KEY_AUTHED_COMB_P256;
	bool guest = !memcmp(n->who, s_guest, sizeof(s_guest));

	if (n->good && strong && guest && s_now.state == RADIO_AGREED) {
		remember(n);
		let_in(false);
		s_call_at = now + SOON_US;
		become(RADIO_LOOKING);
		return;
	}
	if (n->good)
		esp_bt_gap_remove_bond_device((uint8_t *)n->who);
	if (s_known && is_pc(n->who) && (n->good || !bonded(s_pc.addr)))
		forget();
	if (guest ? radio_pairing() : s_now.state == RADIO_PAIRING) {
		s_now.again = true;
		become(RADIO_PAIRING);
	} else if (!radio_pairing() && !s_known) {
		become(RADIO_ALONE);
	}
}

static void hear(const news_t *n, int64_t now)
{
	switch (n->kind) {
	case NEWS_READY:
		on_ready();
		break;
	case NEWS_LINK:
		if (is_pc(n->who))
			s_near = n->good;
		break;
	case NEWS_OPEN:
		s_fd = n->fd;
		s_handle = n->value;
		s_heard = now;
		if (!radio_pairing())
			become(RADIO_OPEN);
		break;
	case NEWS_CLOSED:
		on_closed(now);
		break;
	case NEWS_NUMBER:
		on_number(n);
		break;
	case NEWS_KEY:
		on_key(n, now);
		break;
	}
}

bool radio_poll(bool wanted, bool hurry)
{
	int64_t now = esp_timer_get_time();
	news_t n;

	while (s_news && xQueueReceive(s_news, &n, 0))
		hear(&n, now);
	if (radio_pairing() && now > s_until)
		radio_cancel();
	if (hurry && s_call_at > now + SOON_US)
		s_call_at = now + SOON_US;
	if (!wanted || radio_pairing() || now - s_heard > SILENT_US)
		hang_up();
	if (wanted && s_busy && (s_fd < 0 || s_leaving) && now - s_since > STUCK_US)
		esp_restart();
	if (wanted && s_known && !s_busy && !radio_pairing() && now >= s_call_at) {
		s_since = now;
		s_busy = esp_spp_connect(SECURITY, ESP_SPP_ROLE_MASTER, CHANNEL, s_pc.addr) == ESP_OK;
		s_call_at = now + LATER_US;
	}
	bool changed = s_changed;
	s_changed = false;
	return changed;
}

const radio_t *radio_status(void)
{
	return &s_now;
}

int radio_read(void *out, size_t n)
{
	int got = s_fd >= 0 ? read(s_fd, out, n) : 0;

	if (got > 0)
		s_heard = esp_timer_get_time();
	return got;
}

void radio_write(const void *data, size_t n)
{
	if (s_fd >= 0 && !s_leaving)
		write(s_fd, data, n);
}

void radio_pair(void)
{
	if (s_now.state == RADIO_OFF)
		return;
	s_until = esp_timer_get_time() + PAIRING_US;
	s_now.again = false;
	let_in(true);
	become(RADIO_PAIRING);
}

void radio_answer(bool yes)
{
	if (s_now.state != RADIO_NUMBER)
		return;
	esp_bt_gap_ssp_confirm_reply(s_guest, yes);
	become(yes ? RADIO_AGREED : RADIO_PAIRING);
}

void radio_cancel(void)
{
	if (!radio_pairing())
		return;
	radio_answer(false);
	let_in(false);
	become(s_known ? RADIO_LOOKING : RADIO_ALONE);
}

void radio_init(void)
{
	esp_bt_controller_config_t controller = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
	esp_bluedroid_config_t host = BT_BLUEDROID_INIT_CONFIG_DEFAULT();
	const esp_spp_cfg_t serial = {.mode = ESP_SPP_MODE_VFS, .tx_buffer_size = SEND_BYTES};
	const esp_bt_cod_t kind = {.major = ESP_BT_COD_MAJOR_DEV_IMAGING, .minor = MINOR_DISPLAY};
	esp_bt_io_cap_t yes_no = ESP_BT_IO_CAP_IO;

	s_news = xQueueCreate(MAX_NEWS, sizeof(news_t));
	if (!s_news ||
		esp_bt_controller_mem_release(ESP_BT_MODE_BLE) != ESP_OK ||
		esp_bt_controller_init(&controller) != ESP_OK ||
		esp_bt_controller_enable(ESP_BT_MODE_CLASSIC_BT) != ESP_OK ||
		esp_bluedroid_init_with_cfg(&host) != ESP_OK ||
		esp_bluedroid_enable() != ESP_OK ||
		esp_bt_gap_register_callback(on_gap) != ESP_OK ||
		esp_spp_register_callback(on_spp) != ESP_OK ||
		esp_bt_gap_set_device_name(NAME) != ESP_OK ||
		esp_bt_gap_set_cod(kind, ESP_BT_SET_COD_MAJOR_MINOR) != ESP_OK ||
		esp_bt_gap_set_security_param(ESP_BT_SP_IOCAP_MODE, &yes_no, sizeof(uint8_t)) != ESP_OK)
		return;
	esp_spp_enhanced_init(&serial);
}
