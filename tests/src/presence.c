/* Presence detection and its settings, with a fake relay and calibration. */
#include <errno.h>
#include <zephyr/settings/settings.h>
#include <zephyr/ztest.h>

#include "app_config.h"
#include "calibration.h"
#include "presence.h"
#include "relay.h"

static const uint16_t baseline[RADAR_GATES];
static bool relay_on;
static bool relay_auto = true;

const uint16_t *calibration_baseline(void)
{
	return baseline;
}

bool relay_is_auto(void)
{
	return relay_auto;
}

bool relay_is_on(void)
{
	return relay_on;
}

void relay_set_from_presence(bool on)
{
	relay_on = relay_auto ? on : relay_on;
}

static enum room_state see(uint16_t energy)
{
	uint16_t gates[RADAR_GATES] = {[5] = energy};

	presence_update(gates);
	return presence_state();
}

static void *setup(void)
{
	zassert_ok(settings_subsys_init());
	return NULL;
}

ZTEST(presence, test_config)
{
	const struct presence_config wanted = {500, 100, 10};
	const struct presence_config defaults = {MOVING_THRESHOLD, STATIONARY_THRESHOLD,
						 ABSENCE_TIMEOUT_S};
	const struct presence_config bad[] = {
		{100, 101, 10}, {500, 0, 10}, {500, 100, 0}, {500, 100, ABSENCE_TIMEOUT_MAX_S + 1},
	};
	struct presence_config now;

	zassert_ok(presence_set_config(&defaults));
	zassert_equal(see(200), ROOM_MOVING);
	k_sleep(K_MSEC(3100));
	zassert_equal(see(0), ROOM_EMPTY);

	zassert_ok(presence_set_config(&wanted));
	zassert_equal(see(499), ROOM_EMPTY);
	zassert_equal(see(500), ROOM_MOVING);
	zassert_true(relay_on);
	zassert_equal(see(100), ROOM_STATIONARY);
	k_sleep(K_MSEC(9900));
	zassert_equal(see(99), ROOM_STATIONARY);
	k_sleep(K_MSEC(200));
	zassert_equal(see(99), ROOM_EMPTY);
	zassert_false(relay_on);

	ARRAY_FOR_EACH(bad, i) {
		zassert_equal(presence_set_config(&bad[i]), -EINVAL);
	}
	now = presence_config();
	zassert_mem_equal(&now, &wanted, sizeof(now));

	/* Saved, not only in memory */
	zassert_equal(settings_load_one("presence/config", &now, sizeof(now)), sizeof(now));
	zassert_mem_equal(&now, &wanted, sizeof(now));

	/* A damaged entry is not used */
	zassert_ok(settings_save_one("presence/config", &bad[0], sizeof(bad[0])));
	presence_load_config();
	now = presence_config();
	zassert_mem_equal(&now, &wanted, sizeof(now));
}

ZTEST(presence, test_sensor_lost)
{
	const struct presence_config config = {200, 30, 10};

	zassert_ok(presence_set_config(&config));
	zassert_equal(see(200), ROOM_MOVING);
	k_sleep(K_SECONDS(9));
	presence_sensor_lost();
	zassert_true(relay_on, "too early");

	k_sleep(K_SECONDS(2));
	relay_auto = false;
	presence_sensor_lost();
	zassert_true(relay_on, "manual mode must not change");

	relay_auto = true;
	presence_sensor_lost();
	zassert_false(relay_on);
	zassert_equal(presence_state(), ROOM_EMPTY);

	/* Works again when the sensor is back */
	zassert_equal(see(200), ROOM_MOVING);
	zassert_true(relay_on);
}

ZTEST_SUITE(presence, NULL, setup, NULL, NULL, NULL);
