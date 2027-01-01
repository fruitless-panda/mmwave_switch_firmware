#include <errno.h>
#include <string.h>
#include <zephyr/ztest.h>

#include "command.h"
#include "form.h"
#include "radar_frame.h"

ZTEST_SUITE(parsers, NULL, NULL, NULL, NULL, NULL);

static void make_frame(uint8_t f[RADAR_FRAME_LEN])
{
	memset(f, 0, RADAR_FRAME_LEN);
	memcpy(f, "\xF4\xF3\xF2\xF1", 4);
	memcpy(f + 41, "\xF8\xF7\xF6\xF5", 4);
	for (int i = 0; i < RADAR_GATES; i++) {
		f[9 + 2 * i] = i;
		f[10 + 2 * i] = 0x10;
	}
}

static int feed(struct radar_parser *p, const uint8_t *data, size_t len, uint16_t *gates)
{
	int frames = 0;

	while (len--) {
		frames += radar_parse_byte(p, *data++, gates);
	}
	return frames;
}

ZTEST(parsers, test_radar_frame)
{
	struct radar_parser p = {0};
	uint16_t gates[RADAR_GATES];
	uint8_t frame[RADAR_FRAME_LEN];

	make_frame(frame);

	/* Noise and a half header before the real one */
	zassert_equal(feed(&p, "ON\r\n\xF4\xF3\xF4", 7, gates), 0);
	p.len = 0;
	zassert_equal(feed(&p, "\xF4\xF3\xF4\xF3\xF2\xF1", 6, gates), 0);
	zassert_equal(feed(&p, frame + 4, RADAR_FRAME_LEN - 4, gates), 1);
	zassert_equal(gates[0], 0x1000);
	zassert_equal(gates[15], 0x100F);

	/* A bad footer is dropped and the next frame still parses */
	frame[44] = 0;
	zassert_equal(feed(&p, frame, RADAR_FRAME_LEN, gates), 0);
	frame[44] = 0xF5;
	zassert_equal(feed(&p, frame, RADAR_FRAME_LEN, gates), 1);
}

ZTEST(parsers, test_form)
{
	char out[9];

	zassert_equal(form_get("ssid=My+Net&pass=a%26b%3D%25", "ssid", out, sizeof(out)), 6);
	zassert_str_equal(out, "My Net");
	zassert_equal(form_get("ssid=My+Net&pass=a%26b%3D%25", "pass", out, sizeof(out)), 5);
	zassert_str_equal(out, "a&b=%");
	zassert_equal(form_get("ssid=&pass=", "ssid", out, sizeof(out)), 0);
	zassert_equal(form_get("xssid=a", "ssid", out, sizeof(out)), -ENOENT);
	zassert_equal(form_get("ssid=12345678", "ssid", out, sizeof(out)), 8);
	zassert_equal(form_get("ssid=123456789", "ssid", out, sizeof(out)), -ENOSPC);
	zassert_equal(form_get("ssid=a%4", "ssid", out, sizeof(out)), -EINVAL);
	zassert_equal(form_get("ssid=a%", "ssid", out, sizeof(out)), -EINVAL);
	zassert_equal(form_get("ssid=a%zz", "ssid", out, sizeof(out)), -EINVAL);
	zassert_equal(form_get("ssid=a%00b", "ssid", out, sizeof(out)), -EINVAL);
}

static int parse(const char *json, struct command *cmd)
{
	static char buf[256];

	memset(cmd, 0, sizeof(*cmd));
	strcpy(buf, json);
	return command_parse(buf, strlen(buf), cmd);
}

ZTEST(parsers, test_command)
{
	struct command cmd;

	/* Examples from docs/INTEGRATION.md */
	zassert_ok(parse("{\"id\": \"c-7f3a91\", \"action\": \"set_relay\", \"params\": "
			 "{\"on\": true}}", &cmd));
	zassert_equal(cmd.action, COMMAND_SET_RELAY);
	zassert_true(cmd.relay_on);
	zassert_str_equal(cmd.id, "c-7f3a91");

	zassert_ok(parse("{\"params\":{\"on\":false},\"action\":\"set_relay\",\"id\":\"1\"}", &cmd));
	zassert_false(cmd.relay_on);

	zassert_ok(parse("{\"id\":\"a\",\"action\":\"set_mode\",\"params\":{\"mode\":\"auto\"}}",
			 &cmd));
	zassert_equal(cmd.action, COMMAND_SET_MODE);
	zassert_equal(cmd.mode, RELAY_AUTO);
	zassert_ok(parse("{\"id\":\"a\",\"action\":\"set_mode\",\"params\":{\"mode\":\"manual\"}}",
			 &cmd));
	zassert_equal(cmd.mode, RELAY_MANUAL);
	zassert_ok(parse("{\"id\":\"a\",\"action\":\"set_mode\",\"params\":{\"mode\":\"armed\"}}",
			 &cmd));
	zassert_equal(cmd.mode, RELAY_ARMED);

	/* Unknown and null fields are ignored, a UUID fits */
	zassert_ok(parse("{\"id\":\"123e4567-e89b-12d3-a456-426614174000\",\"x\":{\"y\":[1,null]},"
			 "\"action\":\"calibrate\",\"params\":null}", &cmd));
	zassert_equal(cmd.action, COMMAND_CALIBRATE);
	zassert_equal(strlen(cmd.id), COMMAND_ID_MAX);
}

ZTEST(parsers, test_reset_wifi_command)
{
	struct command cmd;

	zassert_ok(parse("{\"id\":\"a\",\"action\":\"reset_wifi\"}", &cmd));
	zassert_equal(cmd.action, COMMAND_RESET_WIFI);
}

ZTEST(parsers, test_restart_and_factory_reset_commands)
{
	struct command cmd;

	zassert_ok(parse("{\"id\":\"a\",\"action\":\"restart\"}", &cmd));
	zassert_equal(cmd.action, COMMAND_RESTART);
	zassert_ok(parse("{\"id\":\"a\",\"action\":\"factory_reset\"}", &cmd));
	zassert_equal(cmd.action, COMMAND_FACTORY_RESET);
}

#define SSID_32 "12345678901234567890123456789012"

ZTEST(parsers, test_set_wifi_command)
{
	struct command cmd;

	zassert_ok(parse("{\"id\":\"a\",\"action\":\"set_wifi\",\"params\":{"
			 "\"ssid\":\"Caf\xC3\xA9 null\",\"password\":\"a\\\"b\\\\c\\/d}{\"}}", &cmd));
	zassert_equal(cmd.action, COMMAND_SET_WIFI);
	zassert_str_equal(cmd.wifi.ssid, "Caf\xC3\xA9 null");
	zassert_str_equal(cmd.wifi.pass, "a\"b\\c/d}{");

	/* Longest name, open network */
	zassert_ok(parse("{\"id\":\"a\",\"action\":\"set_wifi\",\"params\":{"
			 "\"ssid\":\"" SSID_32 "\",\"password\":\"\"}}", &cmd));
	zassert_str_equal(cmd.wifi.ssid, SSID_32);
	zassert_str_equal(cmd.wifi.pass, "");

	static const char *const bad[] = {
		"null", "{}", "{\"ssid\":\"home\"}", "{\"password\":\"12345678\"}",
		"{\"ssid\":\"\",\"password\":\"12345678\"}",
		"{\"ssid\":\"home\",\"password\":null}",
		"{\"ssid\":\"home\",\"password\":12345678}",
		"{\"ssid\":\"home\",\"password\":\"1234567\"}",
		"{\"ssid\":\"" SSID_32 "3\",\"password\":\"12345678\"}",
		"{\"ssid\":\"home\",\"password\":\"" SSID_32 SSID_32 "5\"}",
		"{\"ssid\":\"caf\\u00e9\",\"password\":\"12345678\"}",
		"{\"ssid\":\"a\\nb\",\"password\":\"12345678\"}",
	};
	ARRAY_FOR_EACH(bad, i) {
		char json[192];

		snprintk(json, sizeof(json),
			 "{\"id\":\"a\",\"action\":\"set_wifi\",\"params\":%s}", bad[i]);
		zassert_equal(parse(json, &cmd), -EINVAL, "%s", bad[i]);
	}
}

ZTEST(parsers, test_set_config_command)
{
	struct command cmd;

	zassert_ok(parse("{\"id\":\"a\",\"action\":\"set_config\",\"params\":{"
			 "\"moving_threshold\":65535,\"stationary_threshold\":1,"
			 "\"absence_timeout_s\": 60 }}", &cmd));
	zassert_equal(cmd.action, COMMAND_SET_CONFIG);
	zassert_equal(cmd.config.moving_threshold, 65535);
	zassert_equal(cmd.config.stationary_threshold, 1);
	zassert_equal(cmd.config.absence_timeout_s, 60);

	zassert_ok(parse("{\"id\":\"a\",\"action\":\"set_config\",\"params\":{"
			 "\"absence_timeout_s\":5}}", &cmd));
	zassert_equal(cmd.config.moving_threshold, 0);
	zassert_equal(cmd.config.absence_timeout_s, 5);

	static const char *const bad[] = {
		"{}", "null", "{\"moving\":5}", "{\"moving_threshold\":0}",
		"{\"moving_threshold\":null}", "{\"moving_threshold\":-5}",
		"{\"moving_threshold\":65536}", "{\"moving_threshold\":99999999999}",
		"{\"moving_threshold\":2.5}", "{\"moving_threshold\":\"200\"}",
		"{\"moving_threshold\":200,\"absence_timeout_s\":true}",
	};
	ARRAY_FOR_EACH(bad, i) {
		char json[128];

		snprintk(json, sizeof(json),
			 "{\"id\":\"a\",\"action\":\"set_config\",\"params\":%s}", bad[i]);
		zassert_equal(parse(json, &cmd), -EINVAL, "%s", bad[i]);
	}
	zassert_equal(parse("{\"id\":\"a\",\"action\":\"set_config\"}", &cmd), -EINVAL);
}

ZTEST(parsers, test_bad_command)
{
	struct command cmd;

	/* Can be answered, because there is an id */
	zassert_equal(parse("{\"id\":\"a\",\"action\":\"fly\"}", &cmd), -ENOTSUP);
	zassert_str_equal(cmd.id, "a");
	zassert_equal(parse("{\"id\":\"a\"}", &cmd), -EINVAL);
	zassert_equal(parse("{\"id\":\"a\",\"action\":\"set_relay\"}", &cmd), -EINVAL);
	zassert_equal(parse("{\"id\":\"a\",\"action\":\"set_relay\",\"params\":{}}", &cmd), -EINVAL);
	zassert_equal(parse("{\"id\":\"a\",\"action\":\"set_relay\",\"params\":{\"on\":1}}", &cmd),
		      -EINVAL);
	zassert_equal(parse("{\"id\":\"a\",\"action\":\"set_relay\",\"params\":{\"on\":null}}", &cmd),
		      -EINVAL);
	zassert_equal(parse("{\"id\":\"a\",\"action\":\"set_mode\",\"params\":{\"mode\":\"x\"}}",
			    &cmd), -EINVAL);

	/* Cannot be answered */
	zassert_equal(parse("{\"action\":\"calibrate\"}", &cmd), -ENOENT);
	zassert_equal(parse("{\"id\":7,\"action\":\"calibrate\"}", &cmd), -ENOENT);
	zassert_equal(parse("{\"id\":\"a\\\"b\",\"action\":\"calibrate\"}", &cmd), -ENOENT);
	zassert_equal(parse("{\"id\":\"1234567890123456789012345678901234567\","
			    "\"action\":\"calibrate\"}", &cmd), -ENOENT);
	zassert_equal(parse("hello", &cmd), -ENOENT);
	zassert_equal(parse("", &cmd), -ENOENT);
}
