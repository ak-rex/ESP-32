#include <stdatomic.h>
#include <string.h>
#include "driver/gpio.h"
#include "esp_hosted.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "radio.h"
#include "store.h"

#define NAME "CrowPanel Sys Monitor"
#define PIN_CHIP CONFIG_ESP_HOSTED_SDIO_GPIO_RESET_SLAVE
#define PSM 0xCD
#define SCREEN 0x0140
#define FULL_KEY 16
#define SDU_BYTES 512
#define SDU_COUNT 4
#define ROOM_BYTES (SDU_BYTES + 64)
#define PIECE_BYTES 240
#define PATIENCE_MS 4000
#define IN_BYTES 8192
#define OUT_BYTES 2048
#define START_BYTES 6144
#define START_PRIORITY 5
#define MAX_NEWS 24
#define MAX_LINKS MYNEWT_VAL(BLE_MAX_CONNECTIONS)
#define MAX_BONDS MYNEWT_VAL(BLE_STORE_MAX_BONDS)
#define MAX_TRIES 3
#define SECOND 1000000LL
#define RETRY_US (30 * SECOND)
#define START_US (20 * SECOND)
#define LOST_US (10 * SECOND)
#define STUCK_US (60 * SECOND)
#define ANSWER_US (15 * SECOND)
#define SERVE_US (8 * SECOND)
#define SILENT_US (10 * SECOND)
#define PAIRING_US (180 * SECOND)

typedef enum {
	NEWS_READY,
	NEWS_DEAD,
	NEWS_LOST,
	NEWS_LINK,
	NEWS_GONE,
	NEWS_NUMBER,
	NEWS_KEY,
	NEWS_NAME,
	NEWS_OPEN,
	NEWS_SHUT,
} news_kind_t;

typedef struct {
	news_kind_t kind;
	bool good;
	uint16_t link;
	uint32_t value;
	ble_addr_t who;
	char name[RADIO_NAME];
} news_t;

typedef struct {
	ble_addr_t addr;
	char name[RADIO_NAME];
} pc_t;

typedef struct {
	uint16_t handle;
	ble_addr_t who;
	bool leaving;
	int64_t since;
} link_t;

typedef enum {
	CHIP_OFF,
	CHIP_STARTING,
	CHIP_ON,
	CHIP_LOST,
} chip_t;

typedef enum {
	CALL_NOBODY,
	CALL_PC,
	CALL_ANYONE,
} call_t;

int __real_esp_hosted_init(void);
void ble_store_config_init(void);

static const struct ble_gap_upd_params s_pace = {
	.itvl_min = BLE_GAP_INITIAL_CONN_ITVL_MIN,
	.itvl_max = BLE_GAP_INITIAL_CONN_ITVL_MAX,
	.supervision_timeout = PATIENCE_MS / 10,
};
static const ble_uuid128_t s_uuid = BLE_UUID128_INIT(0x3b, 0x88, 0x52, 0x01, 0xc8, 0x5c, 0x3b, 0xb9, 0x0c, 0x48, 0x2c, 0x74, 0x18, 0xa3, 0x3c, 0xb4);
static const ble_uuid128_t s_psm_uuid = BLE_UUID128_INIT(0x3b, 0x88, 0x52, 0x01, 0xc8, 0x5c, 0x3b, 0xb9, 0x0c, 0x48, 0x2c, 0x74, 0x19, 0xa3, 0x3c, 0xb4);
static const ble_uuid16_t s_name_uuid = BLE_UUID16_INIT(BLE_SVC_GAP_CHR_UUID16_DEVICE_NAME);

static int on_psm(uint16_t link, uint16_t handle, struct ble_gatt_access_ctxt *ask, void *arg)
{
	const uint8_t psm[] = {PSM & 0xFF, PSM >> 8};

	(void)link;
	(void)handle;
	(void)arg;
	return os_mbuf_append(ask->om, psm, sizeof(psm)) ? BLE_ATT_ERR_INSUFFICIENT_RES : 0;
}

static const struct ble_gatt_chr_def s_values[] = {
	{.uuid = &s_psm_uuid.u, .access_cb = on_psm, .flags = BLE_GATT_CHR_F_READ},
	{0},
};
static const struct ble_gatt_svc_def s_services[] = {
	{.type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = &s_uuid.u, .characteristics = s_values},
	{0},
};

static QueueHandle_t s_news;
static StreamBufferHandle_t s_in;
static StreamBufferHandle_t s_out;
static struct ble_npl_event s_send;
static struct os_mempool s_rooms;
static struct os_mbuf_pool s_sdus;
static os_membuf_t s_memory[OS_MEMPOOL_SIZE(SDU_COUNT, ROOM_BYTES)];
static struct ble_l2cap_chan *s_channel;
static bool s_full;
static atomic_bool s_welcome;
static atomic_bool s_inviting;

static radio_t s_now = {.name = NAME};
static bool s_changed;
static pc_t s_pc;
static bool s_known;
static chip_t s_chip;
static bool s_trouble;
static uint8_t s_tries;
static int64_t s_try_at;
static int64_t s_chip_at;
static link_t s_link[MAX_LINKS];
static int s_nlinks;
static bool s_open;
static call_t s_calling;
static int64_t s_call_at;
static uint16_t s_guest;
static int64_t s_since;
static int64_t s_heard;
static int64_t s_until;

int __wrap_esp_hosted_init(void)
{
	return ESP_OK;
}

static void plain(char *out, const char *name)
{
	int n = 0;

	for (; *name && n < RADIO_NAME - 1; name++)
		if ((*name & 0xC0) != 0x80)
			out[n++] = *name >= ' ' && *name <= '~' ? *name : '?';
	out[n] = 0;
}

static bool is_pc(const ble_addr_t *who)
{
	return s_known && !ble_addr_cmp(who, &s_pc.addr);
}

static bool strong(uint16_t link, ble_addr_t *who)
{
	struct ble_gap_conn_desc d;

	if (ble_gap_conn_find(link, &d))
		return false;
	*who = d.peer_id_addr;
	return d.sec_state.encrypted && d.sec_state.authenticated && d.sec_state.bonded && d.sec_state.key_size == FULL_KEY;
}

static int make_room(struct ble_l2cap_chan *channel)
{
	struct os_mbuf *room = os_mbuf_get_pkthdr(&s_sdus, 0);
	int err = room ? ble_l2cap_recv_ready(channel, room) : BLE_HS_ENOMEM;

	if (err == BLE_HS_EBUSY)
		os_mbuf_free_chain(room);
	return err;
}

static void send_more(struct ble_npl_event *e)
{
	static uint8_t piece[PIECE_BYTES];
	size_t n;

	while (s_channel && !s_full && (n = xStreamBufferReceive(s_out, piece, sizeof(piece), 0))) {
		struct os_mbuf *m = ble_hs_mbuf_from_flat(piece, n);
		int err = m ? ble_l2cap_send(s_channel, m) : BLE_HS_ENOMEM;
		if (err == BLE_HS_ESTALLED)
			s_full = true;
		else if (err == BLE_HS_EBUSY || err == BLE_HS_EBADDATA)
			os_mbuf_free_chain(m);
	}
}

static int on_channel(struct ble_l2cap_event *e, void *arg)
{
	news_t n = {0};

	switch (e->type) {
	case BLE_L2CAP_EVENT_COC_ACCEPT:
		if (s_channel || !s_welcome || !strong(e->accept.conn_handle, &n.who) || !is_pc(&n.who))
			return BLE_HS_EAUTHOR;
		return make_room(e->accept.chan);
	case BLE_L2CAP_EVENT_COC_CONNECTED:
		if (e->connect.status)
			return 0;
		s_channel = e->connect.chan;
		s_full = false;
		n.kind = NEWS_OPEN;
		break;
	case BLE_L2CAP_EVENT_COC_DISCONNECTED:
		if (e->disconnect.chan != s_channel)
			return 0;
		s_channel = NULL;
		n.kind = NEWS_SHUT;
		break;
	case BLE_L2CAP_EVENT_COC_DATA_RECEIVED:
		for (struct os_mbuf *m = e->receive.sdu_rx; m; m = SLIST_NEXT(m, om_next))
			xStreamBufferSend(s_in, m->om_data, m->om_len, 0);
		os_mbuf_free_chain(e->receive.sdu_rx);
		make_room(e->receive.chan);
		return 0;
	case BLE_L2CAP_EVENT_COC_TX_UNSTALLED:
		s_full = false;
		send_more(NULL);
		return 0;
	default:
		return 0;
	}
	xQueueSend(s_news, &n, 0);
	return 0;
}

static int on_name(uint16_t link, const struct ble_gatt_error *error, struct ble_gatt_attr *attr, void *arg)
{
	news_t n = {.kind = NEWS_NAME, .link = link};
	char name[4 * RADIO_NAME] = "";

	if (error->status || !attr)
		return 0;
	os_mbuf_copydata(attr->om, 0, OS_MBUF_PKTLEN(attr->om) < sizeof(name) - 1 ? OS_MBUF_PKTLEN(attr->om) : sizeof(name) - 1, name);
	plain(n.name, name);
	strong(link, &n.who);
	xQueueSend(s_news, &n, 0);
	return 0;
}

static int on_gap(struct ble_gap_event *e, void *arg)
{
	news_t n = {0};

	switch (e->type) {
	case BLE_GAP_EVENT_CONNECT:
		if (e->connect.status)
			return 0;
		n.kind = NEWS_LINK;
		n.link = e->connect.conn_handle;
		strong(n.link, &n.who);
		break;
	case BLE_GAP_EVENT_DISCONNECT:
		n.kind = NEWS_GONE;
		n.link = e->disconnect.conn.conn_handle;
		break;
	case BLE_GAP_EVENT_PASSKEY_ACTION:
		n.kind = NEWS_NUMBER;
		n.link = e->passkey.conn_handle;
		n.value = e->passkey.params.numcmp;
		if (e->passkey.params.action == BLE_SM_IOACT_DISP) {
			struct ble_sm_io io = {.action = BLE_SM_IOACT_DISP, .passkey = esp_random() % 1000000};
			n.value = io.passkey;
			n.good = !ble_sm_inject_io(n.link, &io);
		}
		break;
	case BLE_GAP_EVENT_ENC_CHANGE:
		n.kind = NEWS_KEY;
		n.link = e->enc_change.conn_handle;
		n.value = e->enc_change.status;
		n.good = strong(n.link, &n.who) && !n.value;
		break;
	case BLE_GAP_EVENT_REPEAT_PAIRING:
		if (!s_inviting)
			return BLE_GAP_REPEAT_PAIRING_IGNORE;
		strong(e->repeat_pairing.conn_handle, &n.who);
		ble_store_util_delete_peer(&n.who);
		return BLE_GAP_REPEAT_PAIRING_RETRY;
	default:
		return 0;
	}
	xQueueSend(s_news, &n, 0);
	return 0;
}

static void on_sync(void)
{
	news_t n = {.kind = NEWS_READY};

	xQueueSend(s_news, &n, 0);
}

static void on_reset(int reason)
{
	news_t n = {.kind = NEWS_LOST};

	xQueueSend(s_news, &n, 0);
}

static void run_host(void *arg)
{
	nimble_port_run();
	nimble_port_freertos_deinit();
}

static bool set_up_host(void)
{
	ble_hs_cfg.sync_cb = on_sync;
	ble_hs_cfg.reset_cb = on_reset;
	ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
	ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_DISP_YES_NO;
	ble_hs_cfg.sm_bonding = 1;
	ble_hs_cfg.sm_mitm = 1;
	ble_hs_cfg.sm_sc = 1;
	ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
	ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
	ble_svc_gap_init();
	ble_svc_gatt_init();
	ble_npl_event_init(&s_send, send_more, NULL);
	ble_store_config_init();
	return !ble_gatts_count_cfg(s_services) &&
		!ble_gatts_add_svcs(s_services) &&
		!ble_svc_gap_device_name_set(NAME) &&
		!ble_svc_gap_device_appearance_set(SCREEN) &&
		!os_mempool_init(&s_rooms, SDU_COUNT, ROOM_BYTES, s_memory, "sdus") &&
		!os_mbuf_pool_init(&s_sdus, &s_rooms, ROOM_BYTES, SDU_COUNT) &&
		!ble_l2cap_create_server(PSM, SDU_BYTES, on_channel, NULL);
}

static bool start_chip(void)
{
	if (__real_esp_hosted_init() != ESP_OK || esp_hosted_connect_to_slave() != ESP_OK)
		return false;
	esp_hosted_bt_controller_init();
	esp_hosted_bt_controller_enable();
	if (nimble_port_init() != ESP_OK)
		return false;
	if (set_up_host() && esp_nimble_enable(run_host) == ESP_OK)
		return true;
	nimble_port_deinit();
	return false;
}

static void start(void *arg)
{
	news_t n = {.kind = NEWS_DEAD};

	if (!start_chip())
		xQueueSend(s_news, &n, portMAX_DELAY);
	vTaskDelete(NULL);
}

static void become(radio_state_t state)
{
	if (state != s_now.state)
		s_changed = true;
	s_now.state = state;
}

bool radio_pairing(void)
{
	return s_now.state >= RADIO_PAIRING;
}

static void count_tries(int n)
{
	if (n == s_tries)
		return;
	s_tries = n;
	store_set("tries", &s_tries, sizeof(s_tries));
}

static bool bonded(const ble_addr_t *who)
{
	ble_addr_t bond[MAX_BONDS];
	int n = 0;

	ble_store_util_bonded_peers(bond, &n, MAX_BONDS);
	for (int i = 0; i < n; i++)
		if (!ble_addr_cmp(&bond[i], who))
			return true;
	return false;
}

static void drop_others(void)
{
	ble_addr_t bond[MAX_BONDS];
	int n = 0;

	ble_store_util_bonded_peers(bond, &n, MAX_BONDS);
	for (int i = 0; i < n; i++)
		if (!is_pc(&bond[i]))
			ble_gap_unpair(&bond[i]);
}

static void forget(void)
{
	s_known = false;
	memset(&s_pc, 0, sizeof(s_pc));
	store_set("pc", &s_pc, sizeof(s_pc));
}

static void call_it(const char *name)
{
	strcpy(s_pc.name, name[0] ? name : "your PC");
	strcpy(s_now.pc, s_pc.name);
	store_set("pc", &s_pc, sizeof(s_pc));
	s_changed = true;
}

static link_t *find_link(uint16_t handle)
{
	for (int i = 0; i < s_nlinks; i++)
		if (s_link[i].handle == handle)
			return &s_link[i];
	return NULL;
}

static bool linked(void)
{
	for (int i = 0; i < s_nlinks; i++)
		if (is_pc(&s_link[i].who))
			return true;
	return false;
}

static void leave(bool again)
{
	s_now.again = again;
	s_changed = true;
	become(again ? RADIO_PAIRING : s_known ? RADIO_LOOKING : RADIO_ALONE);
}

static void on_ready(void)
{
	s_chip = CHIP_ON;
	s_trouble = false;
	s_nlinks = 0;
	s_open = false;
	count_tries(0);
	if (s_known && !bonded(&s_pc.addr))
		forget();
	drop_others();
}

static void on_dead(int64_t now)
{
	s_chip = CHIP_OFF;
	s_trouble = true;
	s_try_at = now + RETRY_US;
	count_tries(0);
}

static void on_link(const news_t *n, int64_t now)
{
	link_t *l = find_link(n->link);

	if (!l && s_nlinks < MAX_LINKS)
		l = &s_link[s_nlinks++];
	if (!l)
		return;
	*l = (link_t){.handle = n->link, .who = n->who, .since = now};
	if (is_pc(&n->who))
		s_since = now;
}

static void on_gone(const news_t *n, int64_t now)
{
	link_t *l = find_link(n->link);

	if (!l)
		return;
	if (is_pc(&l->who)) {
		s_since = now;
		s_open = false;
	}
	*l = s_link[--s_nlinks];
	if (n->link == s_guest && s_now.state > RADIO_PAIRING)
		leave(true);
}

static void on_number(const news_t *n)
{
	struct ble_sm_io no = {.action = BLE_SM_IOACT_NUMCMP};

	if (s_now.state != RADIO_PAIRING) {
		if (n->good)
			ble_gap_terminate(n->link, BLE_ERR_REM_USER_CONN_TERM);
		else
			ble_sm_inject_io(n->link, &no);
		return;
	}
	s_guest = n->link;
	s_now.number = n->value;
	become(n->good ? RADIO_AGREED : RADIO_NUMBER);
}

static void on_key(const news_t *n, int64_t now)
{
	link_t *l = find_link(n->link);
	bool guest = n->link == s_guest && s_now.state > RADIO_PAIRING;

	if (l)
		*l = (link_t){.handle = n->link, .who = n->who, .leaving = l->leaving, .since = now};
	if (n->good) {
		s_since = now;
		ble_gap_update_params(n->link, &s_pace);
	}
	if (n->good && guest && s_now.state == RADIO_AGREED) {
		s_pc.addr = n->who;
		s_known = true;
		call_it("");
		drop_others();
		ble_gattc_read_by_uuid(n->link, 1, UINT16_MAX, &s_name_uuid.u, on_name, NULL);
		leave(false);
		return;
	}
	if (n->good && is_pc(&n->who))
		return;
	if (!n->value) {
		ble_store_util_delete_peer(&n->who);
		ble_gap_terminate(n->link, BLE_ERR_REM_USER_CONN_TERM);
	}
	if (s_known && !bonded(&s_pc.addr))
		forget();
	if (guest || s_now.state == RADIO_PAIRING)
		leave(true);
}

static void hear(const news_t *n, int64_t now)
{
	switch (n->kind) {
	case NEWS_READY:
		on_ready();
		break;
	case NEWS_DEAD:
		on_dead(now);
		break;
	case NEWS_LOST:
		if (s_chip == CHIP_ON) {
			s_chip = CHIP_LOST;
			s_chip_at = now;
		}
		break;
	case NEWS_LINK:
		on_link(n, now);
		break;
	case NEWS_GONE:
		on_gone(n, now);
		break;
	case NEWS_NUMBER:
		on_number(n);
		break;
	case NEWS_KEY:
		on_key(n, now);
		break;
	case NEWS_NAME:
		if (is_pc(&n->who))
			call_it(n->name);
		break;
	case NEWS_OPEN:
		s_open = true;
		s_heard = now;
		break;
	case NEWS_SHUT:
		s_open = false;
		s_since = now;
		break;
	}
}

static void check_chip(int64_t now, bool wanted)
{
	int64_t t = now - s_chip_at;

	if (s_chip == CHIP_OFF && now >= s_try_at) {
		if (s_tries >= MAX_TRIES) {
			s_trouble = true;
			return;
		}
		count_tries(s_tries + 1);
		s_chip_at = now;
		s_chip = CHIP_STARTING;
		if (xTaskCreate(start, "radio", START_BYTES, NULL, START_PRIORITY, NULL) != pdPASS)
			on_dead(now);
	} else if (s_chip == CHIP_STARTING ? t > START_US : s_chip == CHIP_LOST && t > LOST_US) {
		s_trouble = true;
		if (wanted && t > STUCK_US)
			esp_restart();
	}
}

static bool wrong(const link_t *l, int64_t now, bool call)
{
	ble_addr_t who;

	if (radio_pairing())
		return s_open && is_pc(&l->who);
	if (!is_pc(&l->who))
		return true;
	if (call && s_open)
		return now - s_heard > SILENT_US;
	return now - l->since > SERVE_US && !(call && strong(l->handle, &who));
}

static void check_links(int64_t now, bool call)
{
	for (int i = 0; i < s_nlinks; i++) {
		link_t *l = &s_link[i];
		if (l->leaving || !wrong(l, now, call))
			continue;
		l->leaving = true;
		ble_gap_terminate(l->handle, BLE_ERR_REM_USER_CONN_TERM);
	}
}

static bool advertise(bool anyone)
{
	const struct ble_hs_adv_fields first = {
		.flags = BLE_HS_ADV_F_BREDR_UNSUP | (anyone ? BLE_HS_ADV_F_DISC_GEN : 0),
		.uuids128 = &s_uuid,
		.num_uuids128 = anyone,
		.uuids128_is_complete = anyone,
		.appearance = SCREEN,
		.appearance_is_present = anyone,
	};
	const struct ble_hs_adv_fields more = {
		.name = (const uint8_t *)NAME,
		.name_len = anyone ? strlen(NAME) : 0,
		.name_is_complete = anyone,
	};
	const struct ble_gap_adv_params how = {
		.conn_mode = BLE_GAP_CONN_MODE_UND,
		.disc_mode = anyone ? BLE_GAP_DISC_MODE_GEN : BLE_GAP_DISC_MODE_NON,
		.itvl_min = BLE_GAP_ADV_FAST_INTERVAL1_MIN,
		.itvl_max = BLE_GAP_ADV_FAST_INTERVAL1_MAX,
		.filter_policy = anyone ? BLE_HCI_ADV_FILT_NONE : BLE_HCI_ADV_FILT_BOTH,
	};

	return (anyone || !ble_gap_wl_set(&s_pc.addr, 1)) &&
		!ble_gap_adv_set_fields(&first) &&
		!ble_gap_adv_rsp_set_fields(&more) &&
		!ble_gap_adv_start(BLE_OWN_ADDR_PUBLIC, NULL, BLE_HS_FOREVER, &how, on_gap, NULL);
}

static void check_call(int64_t now, bool call)
{
	call_t want = s_nlinks == MAX_LINKS ? CALL_NOBODY : s_now.state == RADIO_PAIRING ? CALL_ANYONE : call && !s_nlinks ? CALL_PC : CALL_NOBODY;
	bool on = ble_gap_adv_active();

	if (on && s_calling != want) {
		ble_gap_adv_stop();
		on = false;
	}
	if (on || !want || now < s_call_at)
		return;
	s_calling = want;
	if (!advertise(want == CALL_ANYONE))
		s_call_at = now + SECOND;
}

static radio_state_t mood(int64_t now)
{
	int64_t t = now - s_since;

	if (s_trouble)
		return RADIO_BROKEN;
	if (!s_known)
		return RADIO_ALONE;
	if (s_open)
		return RADIO_OPEN;
	if (linked())
		return t > SERVE_US ? RADIO_REFUSED : RADIO_LOOKING;
	return t > ANSWER_US ? RADIO_UNANSWERED : RADIO_LOOKING;
}

bool radio_poll(bool wanted, bool hurry)
{
	int64_t now = esp_timer_get_time();
	news_t n;

	if (!s_news)
		return false;
	while (xQueueReceive(s_news, &n, 0))
		hear(&n, now);
	if (radio_pairing() && now > s_until)
		radio_cancel();
	if (!wanted)
		s_since = now;
	if ((wanted && s_known) || radio_pairing())
		check_chip(now, wanted);
	if (radio_pairing() && s_trouble)
		leave(false);
	bool call = wanted && s_known && !radio_pairing();
	s_welcome = call;
	s_inviting = radio_pairing();
	if (s_chip == CHIP_ON) {
		check_links(now, call);
		check_call(now, call);
	}
	if (!radio_pairing())
		become(mood(now));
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
	int got = s_in ? xStreamBufferReceive(s_in, out, n, 0) : 0;

	if (got > 0)
		s_heard = esp_timer_get_time();
	return got;
}

void radio_write(const void *data, size_t n)
{
	if (!s_open || xStreamBufferSpacesAvailable(s_out) < n)
		return;
	xStreamBufferSend(s_out, data, n, 0);
	ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &s_send);
}

void radio_pair(void)
{
	if (s_now.state == RADIO_OFF)
		return;
	s_until = esp_timer_get_time() + PAIRING_US;
	s_try_at = 0;
	s_trouble = false;
	count_tries(0);
	s_now.again = false;
	become(RADIO_PAIRING);
}

void radio_answer(bool yes)
{
	struct ble_sm_io io = {.action = BLE_SM_IOACT_NUMCMP, .numcmp_accept = yes};

	if (s_now.state != RADIO_NUMBER)
		return;
	ble_sm_inject_io(s_guest, &io);
	become(yes ? RADIO_AGREED : RADIO_PAIRING);
}

void radio_cancel(void)
{
	if (!radio_pairing())
		return;
	radio_answer(false);
	leave(false);
}

void radio_init(void)
{
	gpio_reset_pin(PIN_CHIP);
	gpio_set_level(PIN_CHIP, 0);
	gpio_set_direction(PIN_CHIP, GPIO_MODE_OUTPUT);
	s_news = xQueueCreate(MAX_NEWS, sizeof(news_t));
	s_in = xStreamBufferCreate(IN_BYTES, 1);
	s_out = xStreamBufferCreate(OUT_BYTES, 1);
	if (!s_news || !s_in || !s_out) {
		s_news = NULL;
		return;
	}
	store_get("tries", &s_tries, sizeof(s_tries));
	s_known = store_get("pc", &s_pc, sizeof(s_pc)) && s_pc.name[0];
	s_pc.name[RADIO_NAME - 1] = 0;
	strcpy(s_now.pc, s_pc.name);
	become(s_known ? RADIO_LOOKING : RADIO_ALONE);
}
