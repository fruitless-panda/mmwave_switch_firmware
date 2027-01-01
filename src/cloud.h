/*
 * MQTT connection to the backend: reports the device state and carries out commands.
 * The messages are described in docs/INTEGRATION.md.
 */
#ifndef CLOUD_H
#define CLOUD_H

#include "wifi.h"

/* Set and log the device ID. Call after wifi_init() and before cloud_run(). */
void cloud_init(void);

/*
 * Stay connected, reconnecting WiFi and the broker when needed. Never returns.
 * The set_wifi command changes cred.
 */
void cloud_run(struct wifi_credentials *cred);

#endif
