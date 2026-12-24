#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define RADIO_NAME 32

typedef enum {
	RADIO_OFF,
	RADIO_BROKEN,
	RADIO_ALONE,
	RADIO_LOOKING,
	RADIO_UNANSWERED,
	RADIO_REFUSED,
	RADIO_OPEN,
	RADIO_PAIRING,
	RADIO_NUMBER,
	RADIO_AGREED,
} radio_state_t;

typedef struct {
	radio_state_t state;
	bool again;
	uint32_t number;
	const char *name;
	char pc[RADIO_NAME];
} radio_t;

void radio_init(void);
bool radio_poll(bool wanted, bool hurry);
const radio_t *radio_status(void);
bool radio_pairing(void);
int radio_read(void *out, size_t n);
void radio_write(const void *data, size_t n);
void radio_pair(void);
void radio_answer(bool yes);
void radio_cancel(void);
