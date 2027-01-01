#include <ctype.h>
#include <errno.h>
#include <string.h>
#include <zephyr/data/json.h>

#include "command.h"

/*
 * Zephyr's JSON parser fails on null, which a client may send for an unset field.
 * Turn each null into 0, which is not a valid value for any field here.
 */
static void replace_nulls(char *json, size_t len)
{
	bool in_string = false;

	for (size_t i = 0; i < len; i++) {
		if (in_string && json[i] == '\\') {
			i++; /* skip the escaped character */
		} else if (json[i] == '"') {
			in_string = !in_string;
		} else if (!in_string && len - i >= 4 && memcmp(&json[i], "null", 4) == 0) {
			memcpy(&json[i], "0   ", 4);
		}
	}
}

/*
 * json_obj_parse() is not used: a field of an unexpected type fails the whole message,
 * and then there is no id to answer with.
 */

static bool key_is(const struct json_obj_key_value *kv, const char *name)
{
	return kv->key_len == strlen(name) && memcmp(kv->key, name, kv->key_len) == 0;
}

static bool value_is(const struct json_token *value, const char *text)
{
	size_t len = value->end - value->start;

	return value->type == JSON_TOK_STRING && len == strlen(text) &&
	       memcmp(value->start, text, len) == 0;
}

/* Plain characters only: the id is copied into the result without escaping. */
static bool copy_id(const struct json_token *value, char *id)
{
	size_t len = value->end - value->start;

	if (value->type != JSON_TOK_STRING || len == 0 || len > COMMAND_ID_MAX) {
		return false;
	}
	for (size_t i = 0; i < len; i++) {
		char c = value->start[i];

		if (!isalnum((unsigned char)c) && c != '-' && c != '_') {
			return false;
		}
	}
	memcpy(id, value->start, len);
	id[len] = '\0';
	return true;
}

/* Finds one member of an object. value->type stays JSON_TOK_NONE when it is missing. */
static int find_member(char *json, size_t len, const char *name, struct json_token *value)
{
	struct json_obj obj;
	struct json_obj_key_value kv;

	value->type = JSON_TOK_NONE;
	if (json_obj_separate_parse_init(&obj, json, len) < 0) {
		return -EINVAL;
	}

	while (true) {
		if (json_obj_next_key_value(&obj, &kv) < 0) {
			return -EINVAL;
		}
		if (kv.key == NULL) {
			return 0;
		}
		if (key_is(&kv, name)) {
			*value = kv.value;
		}
	}
}

/* Reads a whole number from 1 to 65535. A missing member leaves *out alone. */
static int get_number(const struct json_token *params, const char *name, uint16_t *out)
{
	struct json_token value;
	uint32_t number = 0;

	if (find_member(params->start, params->end - params->start, name, &value) != 0) {
		return -EINVAL;
	}
	if (value.type == JSON_TOK_NONE) {
		return 0;
	}
	if (value.type != JSON_TOK_NUMBER) {
		return -EINVAL;
	}
	for (const char *c = value.start; c < value.end; c++) {
		if (!isdigit((unsigned char)*c)) {
			return -EINVAL;
		}
		number = number * 10 + (*c - '0');
		if (number > UINT16_MAX) {
			return -EINVAL;
		}
	}
	if (number == 0) {
		return -EINVAL;
	}
	*out = number;
	return 0;
}

static int get_config(const struct json_token *params, struct presence_config *config)
{
	*config = (struct presence_config){0};
	if (params->type != JSON_TOK_OBJECT_START ||
	    get_number(params, "moving_threshold", &config->moving_threshold) != 0 ||
	    get_number(params, "stationary_threshold", &config->stationary_threshold) != 0 ||
	    get_number(params, "absence_timeout_s", &config->absence_timeout_s) != 0) {
		return -EINVAL;
	}
	/* Nothing given, most likely a misspelled name. */
	return config->moving_threshold || config->stationary_threshold ||
	       config->absence_timeout_s ? 0 : -EINVAL;
}

/*
 * Copies a string member without its escapes. Returns its length or -EINVAL.
 * shortcut: \uXXXX and control characters are refused, add them if a client cannot send
 * plain UTF-8.
 */
static int get_string(const struct json_token *params, const char *name, char *out,
		      size_t out_size)
{
	struct json_token value;
	size_t len = 0;

	if (find_member(params->start, params->end - params->start, name, &value) != 0 ||
	    value.type != JSON_TOK_STRING) {
		return -EINVAL;
	}
	for (const char *c = value.start; c < value.end; c++) {
		if (*c == '\\') {
			c++; /* the parser has checked that a character follows */
			if (*c != '"' && *c != '\\' && *c != '/') {
				return -EINVAL;
			}
		} else if ((unsigned char)*c < ' ') {
			return -EINVAL;
		}
		if (len + 1 >= out_size) {
			return -EINVAL;
		}
		out[len++] = *c;
	}
	out[len] = '\0';
	return len;
}

/* An open network needs an empty password, so that a misspelled name is noticed. */
static int get_wifi(const struct json_token *params, struct wifi_credentials *wifi)
{
	int pass_len;

	if (params->type != JSON_TOK_OBJECT_START ||
	    get_string(params, "ssid", wifi->ssid, sizeof(wifi->ssid)) <= 0) {
		return -EINVAL;
	}
	pass_len = get_string(params, "password", wifi->pass, sizeof(wifi->pass));
	return pass_len == 0 || pass_len >= WIFI_PSK_MIN_LEN ? 0 : -EINVAL;
}

int command_parse(char *json, size_t len, struct command *cmd)
{
	struct json_token id;
	struct json_token action;
	struct json_token params;
	struct json_token value = {.type = JSON_TOK_NONE};
	const char *param_name;

	replace_nulls(json, len);
	if (find_member(json, len, "id", &id) != 0 || !copy_id(&id, cmd->id)) {
		return -ENOENT;
	}
	if (find_member(json, len, "action", &action) != 0 ||
	    find_member(json, len, "params", &params) != 0 || action.type != JSON_TOK_STRING) {
		return -EINVAL;
	}

	if (value_is(&action, "calibrate")) {
		cmd->action = COMMAND_CALIBRATE;
		return 0;
	} else if (value_is(&action, "reset_wifi")) {
		cmd->action = COMMAND_RESET_WIFI;
		return 0;
	} else if (value_is(&action, "restart")) {
		cmd->action = COMMAND_RESTART;
		return 0;
	} else if (value_is(&action, "factory_reset")) {
		cmd->action = COMMAND_FACTORY_RESET;
		return 0;
	} else if (value_is(&action, "set_wifi")) {
		cmd->action = COMMAND_SET_WIFI;
		return get_wifi(&params, &cmd->wifi);
	} else if (value_is(&action, "set_config")) {
		cmd->action = COMMAND_SET_CONFIG;
		return get_config(&params, &cmd->config);
	} else if (value_is(&action, "set_relay")) {
		cmd->action = COMMAND_SET_RELAY;
		param_name = "on";
	} else if (value_is(&action, "set_mode")) {
		cmd->action = COMMAND_SET_MODE;
		param_name = "mode";
	} else {
		return -ENOTSUP;
	}

	if (params.type != JSON_TOK_OBJECT_START ||
	    find_member(params.start, params.end - params.start, param_name, &value) != 0) {
		return -EINVAL;
	}

	if (cmd->action == COMMAND_SET_RELAY) {
		cmd->relay_on = value.type == JSON_TOK_TRUE;
		return cmd->relay_on || value.type == JSON_TOK_FALSE ? 0 : -EINVAL;
	}
	for (int mode = RELAY_AUTO; mode <= RELAY_ARMED; mode++) {
		if (value_is(&value, relay_mode_name(mode))) {
			cmd->mode = mode;
			return 0;
		}
	}
	return -EINVAL;
}
