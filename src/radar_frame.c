#include <string.h>
#include <zephyr/sys/byteorder.h>

#include "radar_frame.h"

#define GATES_OFFSET  9
#define FOOTER_OFFSET 41

static const uint8_t header[] = {0xF4, 0xF3, 0xF2, 0xF1};
static const uint8_t footer[] = {0xF8, 0xF7, 0xF6, 0xF5};

bool radar_parse_byte(struct radar_parser *p, uint8_t byte, uint16_t gates[RADAR_GATES])
{
	if (p->len < sizeof(header) && byte != header[p->len]) {
		p->len = 0;
		/* This byte may itself start a header. */
		if (byte != header[0]) {
			return false;
		}
	}

	p->buf[p->len++] = byte;
	if (p->len < RADAR_FRAME_LEN) {
		return false;
	}

	p->len = 0;
	if (memcmp(&p->buf[FOOTER_OFFSET], footer, sizeof(footer)) != 0) {
		return false;
	}

	for (int i = 0; i < RADAR_GATES; i++) {
		gates[i] = sys_get_le16(&p->buf[GATES_OFFSET + 2 * i]);
	}
	return true;
}
