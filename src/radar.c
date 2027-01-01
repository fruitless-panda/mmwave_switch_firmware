#include <errno.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/task_wdt/task_wdt.h>

#include "app_config.h"
#include "calibration.h"
#include "presence.h"
#include "radar.h"
#include "radar_frame.h"

LOG_MODULE_REGISTER(radar);

#define NO_FRAME_TIMEOUT K_SECONDS(2)

static const struct device *const uart = DEVICE_DT_GET(DT_NODELABEL(uart2));

static const uint8_t report_mode_cmd[] = {
	0xFD, 0xFC, 0xFB, 0xFA, 0x08, 0x00, 0x12, 0x00, 0x00,
	0x00, 0x04, 0x00, 0x00, 0x00, 0x04, 0x03, 0x02, 0x01,
};

K_MSGQ_DEFINE(frames, sizeof(uint16_t[RADAR_GATES]), 4, 2);

static K_THREAD_STACK_DEFINE(radar_stack, 3072);
static struct k_thread radar_thread_data;

/* Bytes received since the last valid frame, tells a dead line from a garbled one. */
static atomic_t rx_bytes;
static atomic_t frames_ok;

static void uart_isr(const struct device *dev, void *user_data)
{
	static struct radar_parser parser;
	uint16_t gates[RADAR_GATES];
	uint8_t byte;

	uart_irq_update(dev);
	while (uart_irq_rx_ready(dev) && uart_fifo_read(dev, &byte, 1) == 1) {
		atomic_inc(&rx_bytes);
		if (radar_parse_byte(&parser, byte, gates)) {
			k_msgq_put(&frames, gates, K_NO_WAIT);
		}
	}
}

static void send_report_mode(void)
{
	for (size_t i = 0; i < sizeof(report_mode_cmd); i++) {
		uart_poll_out(uart, report_mode_cmd[i]);
	}
}

static void radar_thread(void *p1, void *p2, void *p3)
{
	const int watchdog = task_wdt_add(WATCHDOG_RADAR_MS, NULL, NULL);
	uint16_t gates[RADAR_GATES];

	while (true) {
		task_wdt_feed(watchdog);
		if (k_msgq_get(&frames, gates, NO_FRAME_TIMEOUT) != 0) {
			int received = atomic_clear(&rx_bytes);

			if (received == 0) {
				LOG_ERR("COMMS ERROR: no data from mmWave sensor, "
					"check its power and TX -> GPIO16");
			} else {
				LOG_ERR("COMMS ERROR: %d bytes from mmWave sensor but no valid "
					"frame, check baud rate and RX -> GPIO17", received);
			}
			atomic_set(&frames_ok, 0);
			calibration_sensor_lost();
			presence_sensor_lost();
			/* The sensor may have booted after us, or lost power. */
			send_report_mode();
			continue;
		}

		atomic_clear(&rx_bytes);
		atomic_set(&frames_ok, 1);
		calibration_update(gates);
		presence_update(gates);
		presence_log();
	}
}

bool radar_is_ok(void)
{
	return atomic_get(&frames_ok) != 0;
}

int radar_init(void)
{
	int ret;

	if (!device_is_ready(uart)) {
		return -ENODEV;
	}

	ret = uart_irq_callback_user_data_set(uart, uart_isr, NULL);
	if (ret) {
		return ret;
	}
	uart_irq_rx_enable(uart);
	send_report_mode();

	k_thread_create(&radar_thread_data, radar_stack, K_THREAD_STACK_SIZEOF(radar_stack),
			radar_thread, NULL, NULL, NULL, K_PRIO_PREEMPT(5), 0, K_NO_WAIT);
	k_thread_name_set(&radar_thread_data, "radar");
	return 0;
}
