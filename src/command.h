/* Parses a command message, see docs/INTEGRATION.md. */
#ifndef COMMAND_H
#define COMMAND_H

#include <stdbool.h>
#include <stddef.h>

#include "presence.h"

#define COMMAND_ID_MAX   36
#define COMMAND_JSON_MAX 512

enum command_action {
	COMMAND_SET_RELAY,
	COMMAND_SET_MODE,
	COMMAND_CALIBRATE,
	COMMAND_SET_CONFIG,
	COMMAND_RESET_WIFI,
};

struct command {
	char id[COMMAND_ID_MAX + 1];
	enum command_action action;
	bool relay_on;  /* COMMAND_SET_RELAY */
	bool mode_auto; /* COMMAND_SET_MODE */
	struct presence_config config; /* COMMAND_SET_CONFIG, 0 where not given */
};

/*
 * Modifies json. Returns 0, -ENOENT (no usable id, so it cannot be answered),
 * -ENOTSUP (unknown action) or -EINVAL. cmd->id is valid unless -ENOENT is returned.
 */
int command_parse(char *json, size_t len, struct command *cmd);

#endif
