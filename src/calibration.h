/* Empty-room noise floor of each radar gate, saved in flash. */
#ifndef CALIBRATION_H
#define CALIBRATION_H

#include <stdbool.h>
#include <stdint.h>

#include "radar_frame.h"

/* Load the saved baseline. Call before radar_init(). Returns false if there is none. */
bool calibration_load(void);
/* Erase the saved baseline. Takes effect after a restart. */
int calibration_forget(void);

enum calibration_status {
	CALIBRATION_NONE,
	CALIBRATION_RUNNING,
	CALIBRATION_OK,
};

/* Safe from any thread. Starting is ignored while a calibration is running. */
void calibration_start(void);
enum calibration_status calibration_status(void);

/* Radar thread only. */
void calibration_update(const uint16_t gates[RADAR_GATES]);
void calibration_sensor_lost(void);
const uint16_t *calibration_baseline(void); /* NULL when not calibrated */

#endif
