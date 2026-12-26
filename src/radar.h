/* HMMD mmWave sensor on UART2. */
#ifndef RADAR_H
#define RADAR_H

#include <stdbool.h>

/* Switch the sensor to report mode and start processing its frames. */
int radar_init(void);

/* Valid frames are arriving. Safe from any thread. */
bool radar_is_ok(void);

#endif
