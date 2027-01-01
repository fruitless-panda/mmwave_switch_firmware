/* Relay output and its mode. Safe to call from any thread. */
#ifndef RELAY_H
#define RELAY_H

#include <stdbool.h>

enum relay_mode {
	RELAY_AUTO,   /* follows presence */
	RELAY_MANUAL, /* only commands and the touch button */
	RELAY_ARMED,  /* like manual, and presence raises an alert */
};

int relay_init(void);

bool relay_is_on(void);
enum relay_mode relay_mode(void);
const char *relay_mode_name(enum relay_mode mode); /* as in the MQTT messages */

/* Arming switches the relay off. */
void relay_set_mode(enum relay_mode mode);

/* Touch button: flip the relay and go to manual mode. Armed stays armed. */
void relay_toggle_manual(void);

/* Presence request, ignored unless in auto mode. */
void relay_set_from_presence(bool on);

/* Remote request: set the relay and go to manual mode. Armed stays armed. */
void relay_set_manual(bool on);

#endif
