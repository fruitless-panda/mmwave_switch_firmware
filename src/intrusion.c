#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/random/random.h>
#include <zephyr/settings/settings.h>

#include "intrusion.h"
#include "relay.h"

LOG_MODULE_REGISTER(intrusion);

#define ARMED_KEY "intrusion/armed"
#define ALERT_KEY "intrusion/alert"

/*
 * Kept here while there is no connection, and the ID of the newest one in flash: without
 * WiFi at the start, the device restarts when it comes back.
 */
K_MSGQ_DEFINE(alerts, sizeof(struct intrusion_alert), 8, 8);
static atomic_t saved_id;

/* The room has been empty since arming or since the last alert. Radar thread only. */
static bool watching;

void intrusion_load(void)
{
	struct intrusion_alert alert = {.time = k_uptime_get()};
	uint8_t armed = 0;

	if (settings_load_one(ALERT_KEY, &alert.id, sizeof(alert.id)) == sizeof(alert.id)) {
		atomic_set(&saved_id, alert.id);
		(void)k_msgq_put(&alerts, &alert, K_NO_WAIT);
	}

	if (settings_load_one(ARMED_KEY, &armed, sizeof(armed)) == sizeof(armed) && armed) {
		relay_set_mode(RELAY_ARMED);
		/* Somebody may have cut the power to get in, so do not wait for an empty room. */
		watching = true;
		LOG_INF("Still armed after the restart");
	}
}

int intrusion_save_armed(bool armed)
{
	const uint8_t value = 1;

	return armed ? settings_save_one(ARMED_KEY, &value, sizeof(value))
		     : settings_delete(ARMED_KEY);
}

int intrusion_forget(void)
{
	int ret = settings_delete(ALERT_KEY);

	return ret ? ret : settings_delete(ARMED_KEY);
}

void intrusion_update(enum room_state state)
{
	struct intrusion_alert alert;

	if (relay_mode() != RELAY_ARMED) {
		watching = false;
		return;
	}
	if (state == ROOM_EMPTY) {
		watching = true;
		return;
	}
	if (!watching) {
		return;
	}

	watching = false;
	alert.time = k_uptime_get();
	alert.id = sys_rand32_get();
	LOG_WRN("INTRUSION, alert %08x", alert.id);
	if (k_msgq_put(&alerts, &alert, K_NO_WAIT) != 0) {
		LOG_WRN("Too many unsent alerts, this one is dropped");
		return;
	}
	atomic_set(&saved_id, alert.id);
	if (settings_save_one(ALERT_KEY, &alert.id, sizeof(alert.id)) != 0) {
		LOG_ERR("Alert not saved to flash");
	}
}

bool intrusion_peek_alert(struct intrusion_alert *alert)
{
	return k_msgq_peek(&alerts, alert) == 0;
}

void intrusion_confirm_alert(void)
{
	struct intrusion_alert alert;

	if (k_msgq_get(&alerts, &alert, K_NO_WAIT) == 0 &&
	    alert.id == (uint32_t)atomic_get(&saved_id)) {
		(void)settings_delete(ALERT_KEY);
	}
}
