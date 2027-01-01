/* Decides if the room is occupied and drives the relay in auto mode. */
#ifndef PRESENCE_H
#define PRESENCE_H

#include <stdint.h>

#include "radar_frame.h"

enum room_state {
	ROOM_EMPTY,
	ROOM_STATIONARY,
	ROOM_MOVING,
};

struct presence_config {
	uint16_t moving_threshold;
	uint16_t stationary_threshold;
	uint16_t absence_timeout_s;
};

/* Load the saved settings, or keep the defaults. Call before radar_init(). */
void presence_load_config(void);

/* Safe from any thread. Returns -EINVAL for bad values, or an error when saving fails. */
int presence_set_config(const struct presence_config *config);
struct presence_config presence_config(void);
/* Erase the saved settings. The defaults return after a restart. */
int presence_forget_config(void);

/* Radar thread only. */
void presence_update(const uint16_t gates[RADAR_GATES]);
void presence_sensor_lost(void); /* call repeatedly while there are no frames */
void presence_log(void); /* on every change, and once a second */

/* Safe from any thread. */
enum room_state presence_state(void);
int presence_activity(void);

#endif
