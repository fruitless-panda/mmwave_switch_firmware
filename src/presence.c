#include <errno.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>

#include "app_config.h"
#include "calibration.h"
#include "intrusion.h"
#include "presence.h"
#include "relay.h"

LOG_MODULE_REGISTER(presence);

#define FIRST_GATE 2
#define LAST_GATE  10

#define LOG_INTERVAL_MS 1000

#define CONFIG_KEY "presence/config"

static const char *const state_names[] = {"ROOM EMPTY", "HUMAN STATIONARY", "HUMAN MOVING"};

static atomic_t state = ATOMIC_INIT(ROOM_EMPTY);
static atomic_t activity;
static int64_t last_movement; /* radar thread only */

static struct k_spinlock config_lock;
static struct presence_config active = {
	.moving_threshold = MOVING_THRESHOLD,
	.stationary_threshold = STATIONARY_THRESHOLD,
	.absence_timeout_s = ABSENCE_TIMEOUT_S,
};

static bool is_valid(const struct presence_config *config)
{
	return config->stationary_threshold > 0 &&
	       config->stationary_threshold <= config->moving_threshold &&
	       config->absence_timeout_s > 0 &&
	       config->absence_timeout_s <= ABSENCE_TIMEOUT_MAX_S;
}

static void use_config(const struct presence_config *config)
{
	K_SPINLOCK(&config_lock) {
		active = *config;
	}
	LOG_INF("Moving threshold %u, stationary threshold %u, absence timeout %u s",
		config->moving_threshold, config->stationary_threshold,
		config->absence_timeout_s);
}

void presence_load_config(void)
{
	struct presence_config saved;

	if (settings_load_one(CONFIG_KEY, &saved, sizeof(saved)) == sizeof(saved) &&
	    is_valid(&saved)) {
		use_config(&saved);
	}
}

int presence_set_config(const struct presence_config *config)
{
	int ret;

	if (!is_valid(config)) {
		return -EINVAL;
	}

	ret = settings_save_one(CONFIG_KEY, config, sizeof(*config));
	if (ret) {
		LOG_ERR("Settings not saved to flash: %d", ret);
		return ret;
	}
	use_config(config);
	return 0;
}

int presence_forget_config(void)
{
	return settings_delete(CONFIG_KEY);
}

struct presence_config presence_config(void)
{
	struct presence_config copy;

	K_SPINLOCK(&config_lock) {
		copy = active;
	}
	return copy;
}

static void set_state(enum room_state new_state)
{
	atomic_set(&state, new_state);
	relay_set_from_presence(new_state != ROOM_EMPTY);
	intrusion_update(new_state);
}

void presence_update(const uint16_t gates[RADAR_GATES])
{
	const uint16_t *baseline = calibration_baseline();
	const struct presence_config config = presence_config();
	int max_spike = 0;

	if (baseline == NULL) {
		return;
	}

	for (int i = FIRST_GATE; i <= LAST_GATE; i++) {
		max_spike = MAX(max_spike, gates[i] - baseline[i]);
	}
	atomic_set(&activity, max_spike);

	if (max_spike >= config.moving_threshold) {
		last_movement = k_uptime_get();
		set_state(ROOM_MOVING);
	} else if (presence_state() == ROOM_EMPTY) {
		/*
		 * Only real movement can take the room out of empty. Set it again to switch
		 * off a relay that was left on in manual mode.
		 */
		set_state(ROOM_EMPTY);
	} else if (max_spike >= config.stationary_threshold) {
		last_movement = k_uptime_get();
		set_state(ROOM_STATIONARY);
	} else if (k_uptime_get() - last_movement > config.absence_timeout_s * MSEC_PER_SEC) {
		set_state(ROOM_EMPTY);
	}
}

void presence_sensor_lost(void)
{
	const struct presence_config config = presence_config();

	/* Nobody can be seen leaving any more, so do not leave the relay on forever. */
	if (relay_mode() == RELAY_AUTO && relay_is_on() &&
	    k_uptime_get() - last_movement > config.absence_timeout_s * MSEC_PER_SEC) {
		LOG_WRN("Sensor failed, relay OFF");
		set_state(ROOM_EMPTY);
	}
}

void presence_log(void)
{
	static const char *last_text;
	static int64_t last_time;
	const char *text;

	if (calibration_baseline() == NULL) {
		text = "AWAITING CALIBRATION";
	} else {
		text = state_names[atomic_get(&state)];
	}

	if (text == last_text && k_uptime_get() - last_time < LOG_INTERVAL_MS) {
		return;
	}
	last_text = text;
	last_time = k_uptime_get();
	LOG_INF("%s, activity %d, relay %s (%s)", text, presence_activity(),
		relay_is_on() ? "ON" : "OFF", relay_mode_name(relay_mode()));
}

enum room_state presence_state(void)
{
	return atomic_get(&state);
}

int presence_activity(void)
{
	return atomic_get(&activity);
}
