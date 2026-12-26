/* Relay output and its auto/manual mode. Safe to call from any thread. */
#ifndef RELAY_H
#define RELAY_H

#include <stdbool.h>

int relay_init(void);

bool relay_is_on(void);
bool relay_is_auto(void);
void relay_set_auto(bool enable);

/* Touch button: go to manual mode and flip the relay. */
void relay_toggle_manual(void);

/* Presence request, ignored in manual mode. */
void relay_set_from_presence(bool on);

/* Remote request: go to manual mode and set the relay. */
void relay_set_manual(bool on);

#endif
