#include <errno.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>

#include "relay.h"

static const struct gpio_dt_spec relay = GPIO_DT_SPEC_GET(DT_PATH(zephyr_user), relay_gpios);

/* The mode check and the pin write must be one step: a touch could land in between. */
static struct k_spinlock lock;
static volatile bool is_on;
static volatile enum relay_mode current_mode = RELAY_AUTO;

static void set_locked(bool on)
{
	is_on = on;
	gpio_pin_set_dt(&relay, on);
}

/* An intruder who presses the button must not disarm the device. */
static void leave_auto_locked(void)
{
	if (current_mode == RELAY_AUTO) {
		current_mode = RELAY_MANUAL;
	}
}

int relay_init(void)
{
	if (!gpio_is_ready_dt(&relay)) {
		return -ENODEV;
	}

	return gpio_pin_configure_dt(&relay, GPIO_OUTPUT_INACTIVE);
}

bool relay_is_on(void)
{
	return is_on;
}

enum relay_mode relay_mode(void)
{
	return current_mode;
}

const char *relay_mode_name(enum relay_mode mode)
{
	static const char *const names[] = {
		[RELAY_AUTO] = "auto",
		[RELAY_MANUAL] = "manual",
		[RELAY_ARMED] = "armed",
	};

	return names[mode];
}

void relay_set_mode(enum relay_mode mode)
{
	K_SPINLOCK(&lock) {
		if (mode == RELAY_ARMED && current_mode != RELAY_ARMED) {
			set_locked(false);
		}
		current_mode = mode;
	}
}

void relay_toggle_manual(void)
{
	K_SPINLOCK(&lock) {
		leave_auto_locked();
		set_locked(!is_on);
	}
}

void relay_set_from_presence(bool on)
{
	K_SPINLOCK(&lock) {
		if (current_mode == RELAY_AUTO) {
			set_locked(on);
		}
	}
}

void relay_set_manual(bool on)
{
	K_SPINLOCK(&lock) {
		leave_auto_locked();
		set_locked(on);
	}
}
