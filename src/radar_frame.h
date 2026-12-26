/*
 * HMMD report frame, 45 bytes:
 *   0..3   header F4 F3 F2 F1
 *   9..40  16 gate energies, uint16 little endian
 *   41..44 footer F8 F7 F6 F5
 */
#ifndef RADAR_FRAME_H
#define RADAR_FRAME_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define RADAR_GATES     16
#define RADAR_FRAME_LEN 45

struct radar_parser {
	uint8_t buf[RADAR_FRAME_LEN];
	size_t len;
};

/* Feed one byte. Returns true when it completes a valid frame, with gates filled in. */
bool radar_parse_byte(struct radar_parser *p, uint8_t byte, uint16_t gates[RADAR_GATES]);

#endif
