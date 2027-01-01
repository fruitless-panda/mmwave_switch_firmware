/* Presence detection, relay modes and intrusion alerts, with a fake calibration. */
#include <errno.h>
#include <zephyr/drivers/gpio/gpio_emul.h>
#include <zephyr/settings/settings.h>
#include <zephyr/ztest.h>

#include "app_config.h"
#include "calibration.h"
#include "intrusion.h"
#include "presence.h"
#include "relay.h"

static const uint16_t baseline[RADAR_GATES];

const uint16_t *calibration_baseline(void)
{
	return baseline;
}

static enum room_state see(uint16_t energy)
{
	uint16_t gates[RADAR_GATES] = {[5] = energy};

	presence_update(gates);
	return presence_state();
}

static void leave_room(void)
{
	see(0);
	k_sleep(K_MSEC(presence_config().absence_timeout_s * MSEC_PER_SEC + 100));
	zassert_equal(see(0), ROOM_EMPTY);
}

static bool alert_waiting(void)
{
	struct intrusion_alert alert;

	return intrusion_peek_alert(&alert);
}

static void *setup(void)
{
	zassert_ok(settings_subsys_init());
	zassert_ok(relay_init());
	return NULL;
}

/* An empty room in auto mode, default settings, no alerts. */
static void before(void *fixture)
{
	const struct presence_config defaults = {MOVING_THRESHOLD, STATIONARY_THRESHOLD,
						 ABSENCE_TIMEOUT_S};

	zassert_ok(presence_set_config(&defaults));
	zassert_ok(intrusion_forget());
	relay_set_mode(RELAY_AUTO);
	leave_room();
	while (alert_waiting()) {
		intrusion_confirm_alert();
	}
}

ZTEST(presence, test_config)
{
	const struct presence_config wanted = {500, 100, 10};
	const struct presence_config bad[] = {
		{100, 101, 10}, {500, 0, 10}, {500, 100, 0}, {500, 100, ABSENCE_TIMEOUT_MAX_S + 1},
	};
	struct presence_config now;

	zassert_equal(see(200), ROOM_MOVING);
	k_sleep(K_MSEC(3100));
	zassert_equal(see(0), ROOM_EMPTY);

	zassert_ok(presence_set_config(&wanted));
	zassert_equal(see(499), ROOM_EMPTY);
	zassert_equal(see(500), ROOM_MOVING);
	zassert_true(relay_is_on());
	zassert_equal(see(100), ROOM_STATIONARY);
	k_sleep(K_MSEC(9900));
	zassert_equal(see(99), ROOM_STATIONARY);
	k_sleep(K_MSEC(200));
	zassert_equal(see(99), ROOM_EMPTY);
	zassert_false(relay_is_on());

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

	/* Erasing works, also when there is nothing to erase */
	zassert_ok(presence_forget_config());
	zassert_true(settings_load_one("presence/config", &now, sizeof(now)) <= 0);
	zassert_ok(presence_forget_config());
}

/* Manual mode only takes the relay away from detection. */
ZTEST(presence, test_manual_mode)
{
	zassert_equal(see(200), ROOM_MOVING);
	zassert_true(relay_is_on());

	/* Everybody leaves: reported, but the relay stays on */
	relay_set_mode(RELAY_MANUAL);
	zassert_equal(see(50), ROOM_STATIONARY);
	zassert_equal(presence_activity(), 50);
	leave_room();
	zassert_true(relay_is_on());

	/* Back in auto mode the relay follows at once */
	relay_set_mode(RELAY_AUTO);
	zassert_equal(see(0), ROOM_EMPTY);
	zassert_false(relay_is_on());

	/* Somebody enters in manual mode with the relay off */
	relay_set_mode(RELAY_MANUAL);
	zassert_equal(see(200), ROOM_MOVING);
	zassert_false(relay_is_on());
	relay_set_mode(RELAY_AUTO);
	zassert_equal(see(50), ROOM_STATIONARY);
	zassert_true(relay_is_on());
}

ZTEST(presence, test_sensor_lost)
{
	const struct presence_config config = {200, 30, 10};

	zassert_ok(presence_set_config(&config));
	zassert_equal(see(200), ROOM_MOVING);
	k_sleep(K_SECONDS(9));
	presence_sensor_lost();
	zassert_true(relay_is_on(), "too early");

	k_sleep(K_SECONDS(2));
	relay_set_mode(RELAY_MANUAL);
	presence_sensor_lost();
	zassert_true(relay_is_on(), "manual mode must not change");

	relay_set_mode(RELAY_AUTO);
	presence_sensor_lost();
	zassert_false(relay_is_on());
	zassert_equal(presence_state(), ROOM_EMPTY);

	/* Works again when the sensor is back */
	zassert_equal(see(200), ROOM_MOVING);
	zassert_true(relay_is_on());
}

ZTEST(presence, test_relay_modes)
{
	const struct device *gpio = DEVICE_DT_GET(DT_NODELABEL(gpio0));

	relay_set_manual(true);
	zassert_equal(relay_mode(), RELAY_MANUAL);
	zassert_equal(gpio_emul_output_get(gpio, 25), 0, "active low");

	relay_set_mode(RELAY_ARMED);
	zassert_false(relay_is_on(), "arming must switch off");
	zassert_equal(gpio_emul_output_get(gpio, 25), 1);

	/* Light for the camera: neither a command nor the button may disarm */
	relay_set_manual(true);
	zassert_true(relay_is_on());
	zassert_equal(relay_mode(), RELAY_ARMED);
	relay_toggle_manual();
	zassert_false(relay_is_on());
	zassert_equal(relay_mode(), RELAY_ARMED);

	/* Arming again must not switch it off */
	relay_set_manual(true);
	relay_set_mode(RELAY_ARMED);
	zassert_true(relay_is_on());

	relay_set_mode(RELAY_AUTO);
	relay_toggle_manual();
	zassert_equal(relay_mode(), RELAY_MANUAL);
}

ZTEST(presence, test_alert)
{
	struct intrusion_alert first;
	struct intrusion_alert second;

	/* Not armed */
	zassert_equal(see(200), ROOM_MOVING);
	zassert_false(alert_waiting());

	/* Armed with somebody still in the room: wait until they have left */
	relay_set_mode(RELAY_ARMED);
	zassert_equal(see(200), ROOM_MOVING);
	zassert_equal(see(50), ROOM_STATIONARY);
	zassert_false(alert_waiting());
	leave_room();
	zassert_false(alert_waiting());

	/* One alert for each entry, and the light stays off */
	see(200);
	zassert_true(intrusion_peek_alert(&first));
	zassert_false(relay_is_on());
	see(50);
	see(200);
	leave_room();
	k_sleep(K_SECONDS(5));
	see(200);

	/* The oldest stays first until it is confirmed */
	zassert_true(intrusion_peek_alert(&second));
	zassert_equal(first.id, second.id);
	intrusion_confirm_alert();
	zassert_true(intrusion_peek_alert(&second));
	zassert_not_equal(first.id, second.id);
	zassert_true(second.time - first.time >= 5000);
	intrusion_confirm_alert();
	zassert_false(alert_waiting());

	/* Disarmed */
	leave_room();
	relay_set_mode(RELAY_AUTO);
	see(200);
	zassert_false(alert_waiting());
}

ZTEST(presence, test_armed_after_restart)
{
	struct intrusion_alert alert;
	uint32_t id;

	/* Nothing saved */
	intrusion_load();
	zassert_equal(relay_mode(), RELAY_AUTO);
	zassert_false(alert_waiting());

	/* Somebody is already moving when the power comes back */
	see(200);
	zassert_ok(intrusion_save_armed(true));
	intrusion_load();
	zassert_equal(relay_mode(), RELAY_ARMED);
	see(200);
	zassert_true(intrusion_peek_alert(&alert));
	id = alert.id;

	/* Restart before the broker confirmed it: same alert again */
	zassert_true(settings_load_one("intrusion/alert", &alert.id, sizeof(alert.id)) ==
		     sizeof(alert.id));
	zassert_equal(alert.id, id);

	intrusion_confirm_alert();
	zassert_false(alert_waiting());
	zassert_ok(intrusion_save_armed(false));
	relay_set_mode(RELAY_AUTO);
	intrusion_load();
	zassert_equal(relay_mode(), RELAY_AUTO);
	zassert_false(alert_waiting(), "a confirmed alert came back");

	id = 42;
	zassert_ok(settings_save_one("intrusion/alert", &id, sizeof(id)));
	intrusion_load();
	zassert_true(intrusion_peek_alert(&alert));
	zassert_equal(alert.id, 42);
}

ZTEST(presence, test_many_alerts)
{
	relay_set_mode(RELAY_ARMED);
	for (int i = 0; i < 12; i++) {
		leave_room();
		see(200);
	}
	for (int i = 0; i < 8; i++) {
		zassert_true(alert_waiting());
		intrusion_confirm_alert();
	}
	zassert_false(alert_waiting());
}

ZTEST_SUITE(presence, NULL, setup, before, NULL, NULL);
