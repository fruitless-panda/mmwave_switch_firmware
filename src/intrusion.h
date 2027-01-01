/* Armed mode: remembers it over a restart and raises an alert when somebody enters. */
#ifndef INTRUSION_H
#define INTRUSION_H

#include <stdbool.h>
#include <stdint.h>

#include "presence.h"

struct intrusion_alert {
	int64_t time; /* k_uptime_get() */
	uint32_t id;  /* random, so that it is also new after a restart */
};

/*
 * Go back to armed mode if it was saved, and queue an alert that was not confirmed before
 * the restart. Call after relay_init(), before radar_init().
 */
void intrusion_load(void);
/* Erase both. Takes effect after a restart. */
int intrusion_forget(void);

/* Only saves it, relay_set_mode() changes the mode. Returns 0 or an error. */
int intrusion_save_armed(bool armed);

/* Radar thread only, for every decision about the room. */
void intrusion_update(enum room_state state);

/* The oldest alert that is not confirmed yet. Returns false if there is none. */
bool intrusion_peek_alert(struct intrusion_alert *alert);
void intrusion_confirm_alert(void);

#endif
