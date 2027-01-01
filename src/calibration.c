#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>

#include "app_config.h"
#include "calibration.h"

LOG_MODULE_REGISTER(calibration);

#define BASELINE_KEY "radar/baseline"

static uint16_t baseline[RADAR_GATES];
static bool have_baseline;

static atomic_t status = ATOMIC_INIT(CALIBRATION_NONE);
static atomic_t start_requested;
static int64_t start_time;
static uint32_t sums[RADAR_GATES];
static uint32_t samples;

bool calibration_load(void)
{
	have_baseline = settings_load_one(BASELINE_KEY, baseline, sizeof(baseline)) ==
			sizeof(baseline);
	atomic_set(&status, have_baseline ? CALIBRATION_OK : CALIBRATION_NONE);
	LOG_INF("%s", have_baseline ? "Calibration loaded from flash"
				    : "No valid calibration found");
	return have_baseline;
}

int calibration_forget(void)
{
	return settings_delete(BASELINE_KEY);
}

void calibration_start(void)
{
	if (calibration_status() != CALIBRATION_RUNNING) {
		atomic_set(&start_requested, 1);
		atomic_set(&status, CALIBRATION_RUNNING);
	}
}

enum calibration_status calibration_status(void)
{
	return atomic_get(&status);
}

void calibration_sensor_lost(void)
{
	if (calibration_status() != CALIBRATION_RUNNING) {
		return;
	}

	if (have_baseline) {
		LOG_WRN("Calibration cancelled, keeping the previous one");
		atomic_clear(&start_requested);
		atomic_set(&status, CALIBRATION_OK);
	} else {
		/* Nothing to go back to: start again when the sensor returns. */
		atomic_set(&start_requested, 1);
	}
}

void calibration_update(const uint16_t gates[RADAR_GATES])
{
	int ret;

	if (atomic_clear(&start_requested)) {
		start_time = k_uptime_get();
		samples = 0;
		memset(sums, 0, sizeof(sums));
		LOG_INF("Calibration started");
	}

	if (calibration_status() != CALIBRATION_RUNNING) {
		return;
	}

	for (int i = 0; i < RADAR_GATES; i++) {
		sums[i] += gates[i];
	}
	samples++;

	if (k_uptime_get() - start_time <= CALIBRATION_DURATION_MS) {
		return;
	}

	for (int i = 0; i < RADAR_GATES; i++) {
		/* Rounding up gives the same spikes as the Arduino (int)(energy - float average). */
		baseline[i] = DIV_ROUND_UP(sums[i], samples);
	}
	have_baseline = true;
	atomic_set(&status, CALIBRATION_OK);

	ret = settings_save_one(BASELINE_KEY, baseline, sizeof(baseline));
	if (ret) {
		LOG_ERR("Calibration not saved to flash: %d", ret);
	}
	LOG_INF("Calibration complete");
}

const uint16_t *calibration_baseline(void)
{
	return calibration_status() == CALIBRATION_OK ? baseline : NULL;
}
