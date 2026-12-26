/*
 * MQTT connection to the backend: reports the device state and carries out commands.
 * The messages are described in docs/INTEGRATION.md.
 */
#ifndef CLOUD_H
#define CLOUD_H

#include "wifi.h"

/* Stay connected, reconnecting WiFi and the broker when needed. Never returns. */
void cloud_run(const struct wifi_credentials *cred);

#endif
