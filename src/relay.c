#include <errno.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>

#include "relay.h"

static const struct gpio_dt_spec relay = GPIO_DT_SPEC_GET(DT_PATH(zephyr_user), relay_gpios);

/* The mode check and the pin write must be one step: a touch could land in between. */
static struct k_spinlock lock;
static volatile bool is_on;
static volatile bool is_auto = true;

static void set_locked(bool on)
{
	is_on = on;
	gpio_pin_set_dt(&relay, on);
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

bool relay_is_auto(void)
{
	return is_auto;
}

void relay_set_auto(bool enable)
{
	K_SPINLOCK(&lock) {
		is_auto = enable;
	}
}

void relay_toggle_manual(void)
{
	K_SPINLOCK(&lock) {
		is_auto = false;
		set_locked(!is_on);
	}
}

void relay_set_from_presence(bool on)
{
	K_SPINLOCK(&lock) {
		if (is_auto) {
			set_locked(on);
		}
	}
}

void relay_set_manual(bool on)
{
	K_SPINLOCK(&lock) {
		is_auto = false;
		set_locked(on);
	}
}
