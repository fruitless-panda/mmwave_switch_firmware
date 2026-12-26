#include <errno.h>
#include <string.h>
#include <zephyr/sys/util.h>

#include "form.h"

int form_get(const char *body, const char *name, char *out, size_t out_size)
{
	size_t name_len = strlen(name);
	size_t len = 0;

	while (strncmp(body, name, name_len) != 0 || body[name_len] != '=') {
		body = strchr(body, '&');
		if (body == NULL) {
			return -ENOENT;
		}
		body++;
	}

	for (body += name_len + 1; *body != '\0' && *body != '&'; body++) {
		char c = *body;

		if (c == '+') {
			c = ' ';
		} else if (c == '%') {
			uint8_t byte;

			/* A NUL would silently cut the value short. */
			if (body[1] == '\0' || hex2bin(body + 1, 2, &byte, 1) != 1 || byte == 0) {
				return -EINVAL;
			}
			c = byte;
			body += 2;
		}

		if (len + 1 >= out_size) {
			return -ENOSPC;
		}
		out[len++] = c;
	}

	out[len] = '\0';
	return len;
}
