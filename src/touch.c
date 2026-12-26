#include <errno.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include "app_config.h"
#include "relay.h"
#include "touch.h"

LOG_MODULE_REGISTER(touch);

static const struct gpio_dt_spec touch = GPIO_DT_SPEC_GET(DT_PATH(zephyr_user), touch_gpios);
static struct gpio_callback touch_cb;

/* Runs once the pin has been quiet for TOUCH_DEBOUNCE_MS. */
static void debounced(struct k_work *work)
{
	static bool stable;
	bool pressed = gpio_pin_get_dt(&touch) == 1;

	if (pressed == stable) {
		return;
	}
	stable = pressed;

	if (pressed) {
		relay_toggle_manual();
		LOG_INF("Touch: manual mode, relay %s", relay_is_on() ? "ON" : "OFF");
	}
}
static K_WORK_DELAYABLE_DEFINE(debounce_work, debounced);

static void touch_isr(const struct device *port, struct gpio_callback *cb, uint32_t pins)
{
	k_work_reschedule(&debounce_work, K_MSEC(TOUCH_DEBOUNCE_MS));
}

int touch_init(void)
{
	int ret;

	if (!gpio_is_ready_dt(&touch)) {
		return -ENODEV;
	}

	ret = gpio_pin_configure_dt(&touch, GPIO_INPUT);
	if (ret) {
		return ret;
	}

	gpio_init_callback(&touch_cb, touch_isr, BIT(touch.pin));
	ret = gpio_add_callback_dt(&touch, &touch_cb);
	if (ret) {
		return ret;
	}

	return gpio_pin_interrupt_configure_dt(&touch, GPIO_INT_EDGE_BOTH);
}
