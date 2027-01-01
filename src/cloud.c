#include <errno.h>
#include <string.h>
#include <zephyr/drivers/hwinfo.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/net/mqtt.h>
#include <zephyr/net/socket.h>
#include <zephyr/random/random.h>
#include <zephyr/task_wdt/task_wdt.h>
#include <zephyr/net/tls_credentials.h>

#include "app_config.h"
#include "calibration.h"
#include "cloud.h"
#include "command.h"
#include "intrusion.h"
#include "presence.h"
#include "radar.h"
#include "relay.h"

LOG_MODULE_REGISTER(cloud);

#define TOPIC_PREFIX "v1/devices/"
#define ONLINE       "{\"online\":true}"
#define OFFLINE      "{\"online\":false}"

static char device_id[sizeof(DEVICE_ID_PREFIX) + 12];

static struct mqtt_client client;
static uint8_t rx_buf[256];
static uint8_t tx_buf[512];
static bool connected;

/* ---- Publishing ---- */

static const char *topic(const char *name)
{
	static char buf[sizeof(TOPIC_PREFIX) + sizeof(device_id) + 10];

	snprintk(buf, sizeof(buf), TOPIC_PREFIX "%s/%s", device_id, name);
	return buf;
}

static uint16_t last_message_id;

static uint16_t next_message_id(void)
{
	return ++last_message_id ? last_message_id : ++last_message_id; /* 0 is not allowed */
}

static int publish(const char *name, const char *payload, bool retain)
{
	const char *full_topic = topic(name);
	struct mqtt_publish_param param = {
		.message = {
			.topic = {
				.topic = MQTT_UTF8_LITERAL(""),
				.qos = MQTT_QOS_1_AT_LEAST_ONCE,
			},
			.payload = {.data = (uint8_t *)payload, .len = strlen(payload)},
		},
		.message_id = next_message_id(),
		.retain_flag = retain,
	};
	int ret;

	param.message.topic.topic.utf8 = (const uint8_t *)full_topic;
	param.message.topic.topic.size = strlen(full_topic);

	ret = mqtt_publish(&client, &param);
	LOG_INF("%s %s", name, payload);
	if (ret) {
		LOG_WRN("Publish failed: %d", ret);
	}
	return ret;
}

static const char *reset_reason(void)
{
	uint32_t cause = 0;

	if (hwinfo_get_reset_cause(&cause) != 0) {
		return "unknown";
	}
	if (wifi_restarted_device()) {
		return "software"; /* uses a watchdog, but on purpose */
	}
	if (cause & RESET_BROWNOUT) {
		return "brownout";
	}
	if (cause & RESET_WATCHDOG) {
		return "watchdog";
	}
	if (cause & RESET_SOFTWARE) {
		return "software";
	}
	if (cause & (RESET_POR | RESET_PIN)) {
		return "power_on";
	}
	return "unknown";
}

static int publish_info(void)
{
	char ip[NET_IPV4_ADDR_LEN];
	char payload[160];

	wifi_ip_address(ip);
	snprintk(payload, sizeof(payload),
		 "{\"firmware_version\":\"" FIRMWARE_VERSION "\","
		 "\"hardware\":\"" HARDWARE_VERSION "\","
		 "\"ip_address\":\"%s\",\"reset_reason\":\"%s\"}",
		 ip, reset_reason());
	return publish("info", payload, true);
}

static int publish_config(void)
{
	const struct presence_config config = presence_config();
	char payload[128];

	snprintk(payload, sizeof(payload),
		 "{\"moving_threshold\":%u,\"stationary_threshold\":%u,"
		 "\"absence_timeout_s\":%u}",
		 config.moving_threshold, config.stationary_threshold, config.absence_timeout_s);
	return publish("config", payload, true);
}

static uint16_t alert_message_id; /* waiting for the broker to confirm it, or 0 */

/* One at a time. The same alert is sent again after reconnecting until it is confirmed. */
static int publish_alert_if_any(void)
{
	struct intrusion_alert alert;
	char payload[80];
	int ret;

	if (alert_message_id != 0 || !intrusion_peek_alert(&alert)) {
		return 0;
	}
	snprintk(payload, sizeof(payload),
		 "{\"id\":\"%08x\",\"type\":\"intrusion\",\"age_s\":%u}", alert.id,
		 (uint32_t)((k_uptime_get() - alert.time) / MSEC_PER_SEC));
	ret = publish("alert", payload, false);
	if (ret == 0) {
		alert_message_id = last_message_id;
	}
	return ret;
}

/* The fields that are reported as soon as they change. */
struct report {
	const char *presence;
	const char *calibration;
	bool relay;
	enum relay_mode mode;
	bool sensor_ok;
};

static struct report current_report(void)
{
	static const char *const presence_names[] = {
		[ROOM_EMPTY] = "empty",
		[ROOM_STATIONARY] = "stationary",
		[ROOM_MOVING] = "moving",
	};
	static const char *const calibration_names[] = {
		[CALIBRATION_NONE] = "none",
		[CALIBRATION_RUNNING] = "running",
		[CALIBRATION_OK] = "ok",
	};
	enum calibration_status calibration = calibration_status();
	struct report r = {
		.calibration = calibration_names[calibration],
		.relay = relay_is_on(),
		.mode = relay_mode(),
		.sensor_ok = radar_is_ok(),
	};
	bool detecting = r.sensor_ok && calibration == CALIBRATION_OK;

	r.presence = detecting ? presence_names[presence_state()] : "unknown";
	return r;
}

static bool same_report(const struct report *a, const struct report *b)
{
	return strcmp(a->presence, b->presence) == 0 &&
	       strcmp(a->calibration, b->calibration) == 0 && a->relay == b->relay &&
	       a->mode == b->mode && a->sensor_ok == b->sensor_ok;
}

/* On change but at most once a second, and once a minute. */
static int publish_state_if_due(bool force)
{
	static struct report sent;
	static int64_t sent_time;
	struct report now = current_report();
	int64_t age = k_uptime_get() - sent_time;
	char payload[256];

	if (!force && age < STATE_INTERVAL_MS &&
	    (age < STATE_MIN_INTERVAL_MS || same_report(&now, &sent))) {
		return 0;
	}
	sent = now;
	sent_time = k_uptime_get();

	snprintk(payload, sizeof(payload),
		 "{\"presence\":\"%s\",\"activity\":%d,\"relay\":%s,\"relay_mode\":\"%s\","
		 "\"calibration\":\"%s\",\"sensor_ok\":%s,\"wifi_rssi\":%d,\"uptime_s\":%u}",
		 now.presence, presence_activity(), now.relay ? "true" : "false",
		 relay_mode_name(now.mode), now.calibration,
		 now.sensor_ok ? "true" : "false", wifi_rssi(), k_uptime_seconds());
	return publish("state", payload, true);
}

/* ---- Commands ---- */

struct result {
	char id[COMMAND_ID_MAX + 1];
	const char *status;
	const char *error;
};

/* The broker may deliver a command twice, so remember the last ones. */
static struct result history[8];
static struct result *calibrate_result; /* accepted but not finished */
static bool restart_wanted;

/* set_wifi is carried out by cloud_run() and answered after reconnecting. */
static struct wifi_credentials new_wifi;
static struct result *wifi_result; /* accepted but not finished */
static const char *wifi_error;
static bool switch_wanted;

static void send_result(struct result *res, const char *status, const char *error)
{
	char payload[128];

	res->status = status;
	res->error = error;
	if (error != NULL) {
		snprintk(payload, sizeof(payload),
			 "{\"id\":\"%s\",\"status\":\"%s\",\"error\":\"%s\"}", res->id, status,
			 error);
	} else {
		snprintk(payload, sizeof(payload), "{\"id\":\"%s\",\"status\":\"%s\"}", res->id,
			 status);
	}
	publish("result", payload, false);
}

static struct result *new_result(const char *id)
{
	static size_t next;
	struct result *res;

	do {
		res = &history[next];
		next = (next + 1) % ARRAY_SIZE(history);
	} while (res == calibrate_result || res == wifi_result);

	strcpy(res->id, id);
	return res;
}

/* Changes only the values that were given. */
static void set_config(const struct presence_config *given, struct result *res)
{
	struct presence_config config = presence_config();
	int ret;

	if (given->moving_threshold) {
		config.moving_threshold = given->moving_threshold;
	}
	if (given->stationary_threshold) {
		config.stationary_threshold = given->stationary_threshold;
	}
	if (given->absence_timeout_s) {
		config.absence_timeout_s = given->absence_timeout_s;
	}

	ret = presence_set_config(&config);
	if (ret == 0) {
		send_result(res, "done", NULL);
		publish_config();
	} else {
		send_result(res, "failed", ret == -EINVAL ? "invalid" : "save_failed");
	}
}

/* WiFi last: if erasing fails, the device can still be reached to try again. */
static int erase_all(void)
{
	int ret = calibration_forget();

	if (ret == 0) {
		ret = presence_forget_config();
	}
	if (ret == 0) {
		ret = intrusion_forget();
	}
	return ret ? ret : wifi_forget_credentials();
}

/* Returns NULL, or the error for the answer. */
static const char *set_mode(enum relay_mode mode)
{
	enum calibration_status calibration = calibration_status();

	/* Never let the user believe that a blind device is on guard. */
	if (mode == RELAY_ARMED && !radar_is_ok()) {
		return "sensor_fault";
	}
	if (mode == RELAY_ARMED && calibration != CALIBRATION_OK) {
		return calibration == CALIBRATION_RUNNING ? "busy" : "not_calibrated";
	}
	if (intrusion_save_armed(mode == RELAY_ARMED) != 0) {
		return "save_failed";
	}
	relay_set_mode(mode);
	return NULL;
}

static void run_command(char *json, size_t len)
{
	static struct command cmd; /* large for the stack */
	struct result *res;
	const char *error;
	int ret = command_parse(json, len, &cmd);

	if (ret == -ENOENT) {
		LOG_WRN("Command without a usable id ignored");
		return;
	}

	ARRAY_FOR_EACH_PTR(history, old) {
		if (strcmp(old->id, cmd.id) == 0) {
			LOG_INF("Command %s already handled", cmd.id);
			send_result(old, old->status, old->error);
			return;
		}
	}

	res = new_result(cmd.id);
	if (ret == -ENOTSUP) {
		send_result(res, "failed", "unsupported");
		return;
	}
	if (ret) {
		send_result(res, "failed", "invalid");
		return;
	}

	switch (cmd.action) {
	case COMMAND_SET_RELAY:
		relay_set_manual(cmd.relay_on);
		send_result(res, "done", NULL);
		break;
	case COMMAND_SET_MODE:
		error = set_mode(cmd.mode);
		send_result(res, error == NULL ? "done" : "failed", error);
		break;
	case COMMAND_SET_CONFIG:
		set_config(&cmd.config, res);
		break;
	case COMMAND_RESET_WIFI:
		if (wifi_forget_credentials() != 0) {
			send_result(res, "failed", "save_failed");
			break;
		}
		send_result(res, "done", NULL);
		restart_wanted = true;
		break;
	case COMMAND_RESTART:
		send_result(res, "done", NULL);
		restart_wanted = true;
		break;
	case COMMAND_FACTORY_RESET:
		if (calibration_status() == CALIBRATION_RUNNING) {
			/* It would be saved after the erase. */
			send_result(res, "failed", "busy");
			break;
		}
		if (erase_all() != 0) {
			send_result(res, "failed", "save_failed");
			break;
		}
		send_result(res, "done", NULL);
		restart_wanted = true;
		break;
	case COMMAND_SET_WIFI:
		if (wifi_result != NULL) {
			send_result(res, "failed", "busy");
			break;
		}
		new_wifi = cmd.wifi;
		wifi_result = res;
		switch_wanted = true;
		send_result(res, "accepted", NULL);
		break;
	case COMMAND_CALIBRATE:
		if (!radar_is_ok()) {
			send_result(res, "failed", "sensor_fault");
		} else if (relay_mode() == RELAY_ARMED) {
			/* It would stop detection, and learn an intruder as background. */
			send_result(res, "failed", "armed");
		} else if (calibration_status() == CALIBRATION_RUNNING) {
			send_result(res, "failed", "busy");
		} else {
			calibration_start();
			calibrate_result = res;
			send_result(res, "accepted", NULL);
		}
		break;
	}
}

static void finish_calibrate_command(void)
{
	/* Read before the sensor state: losing the sensor also ends a calibration. */
	enum calibration_status status = calibration_status();
	struct result *res = calibrate_result;

	if (res == NULL) {
		return;
	}
	if (!radar_is_ok()) {
		calibrate_result = NULL;
		send_result(res, "failed", "sensor_fault");
	} else if (status == CALIBRATION_OK) {
		calibrate_result = NULL;
		send_result(res, "done", NULL);
	}
}

static void finish_wifi_command(void)
{
	struct result *res = wifi_result;

	if (res == NULL || switch_wanted) {
		return;
	}
	wifi_result = NULL;
	send_result(res, wifi_error == NULL ? "done" : "failed", wifi_error);
}

/* ---- Connection ---- */

static int handle_publish(const struct mqtt_publish_param *param)
{
	static char payload[COMMAND_JSON_MAX + 1];
	size_t left = param->message.payload.len;
	bool usable = left <= COMMAND_JSON_MAX && !param->retain_flag;
	size_t len = 0;

	/* Always read all of it, or the rest would be taken for the next packet. */
	while (left > 0) {
		int ret = mqtt_read_publish_payload_blocking(&client, &payload[len],
							     MIN(left, COMMAND_JSON_MAX));

		if (ret <= 0) {
			return ret < 0 ? ret : -EIO;
		}
		left -= ret;
		len = usable ? len + ret : 0;
	}

	if (param->message.topic.qos == MQTT_QOS_1_AT_LEAST_ONCE) {
		const struct mqtt_puback_param ack = {.message_id = param->message_id};

		mqtt_publish_qos1_ack(&client, &ack);
	}

	if (!usable) {
		/* A retained command would run again on every reconnect. */
		LOG_WRN("Command ignored: %s", param->retain_flag ? "retained" : "too long");
		return 0;
	}
	payload[len] = '\0';
	/* Also catches a misspelled set_wifi: the WiFi password must not reach the log. */
	LOG_INF("command %s", strstr(payload, "pass") ? "with a password, not shown" : payload);
	run_command(payload, len);
	return 0;
}

static void on_event(struct mqtt_client *c, const struct mqtt_evt *evt)
{
	switch (evt->type) {
	case MQTT_EVT_CONNACK:
		connected = evt->result == 0;
		if (!connected) {
			LOG_ERR("Broker refused the connection: %d", evt->result);
		}
		break;
	case MQTT_EVT_DISCONNECT:
		connected = false;
		break;
	case MQTT_EVT_SUBACK:
		if (evt->result != 0) {
			LOG_ERR("Broker refused the command subscription");
		}
		break;
	case MQTT_EVT_PUBACK:
		if (alert_message_id != 0 && evt->param.puback.message_id == alert_message_id) {
			alert_message_id = 0;
			intrusion_confirm_alert();
		}
		break;
	case MQTT_EVT_PUBLISH:
		if (handle_publish(&evt->param.publish) != 0) {
			connected = false;
		}
		break;
	default:
		break;
	}
}

static int client_socket(void)
{
	return MQTT_TLS ? client.transport.tls.sock : client.transport.tcp.sock;
}

/* Wait for data and process it. */
static int poll_client(int timeout_ms)
{
	struct zsock_pollfd fd = {.fd = client_socket(), .events = ZSOCK_POLLIN};
	int ret = zsock_poll(&fd, 1, timeout_ms);

	if (ret < 0) {
		return -errno;
	}
	return ret > 0 ? mqtt_input(&client) : 0;
}

static int open_connection(void)
{
	static struct net_sockaddr_storage broker;
	static char will_topic_name[sizeof(TOPIC_PREFIX) + sizeof(device_id) + 10];
	static struct mqtt_topic will_topic = {.qos = MQTT_QOS_1_AT_LEAST_ONCE};
	static struct mqtt_utf8 will_message = MQTT_UTF8_LITERAL(OFFLINE);
	static struct mqtt_utf8 password = MQTT_UTF8_LITERAL(MQTT_PASSWORD);
	static struct mqtt_utf8 id;
	struct zsock_addrinfo hints = {.ai_family = NET_AF_INET, .ai_socktype = NET_SOCK_STREAM};
	struct zsock_addrinfo *found;
	struct zsock_timeval timeout = {.tv_sec = 10};
	int ret;

	ret = zsock_getaddrinfo(MQTT_HOST, STRINGIFY(MQTT_PORT), &hints,
				&found);
	if (ret) {
		LOG_ERR("Cannot find " MQTT_HOST ": %d", ret);
		return -EHOSTUNREACH;
	}
	memcpy(&broker, found->ai_addr, found->ai_addrlen);
	zsock_freeaddrinfo(found);

	id.utf8 = (const uint8_t *)device_id;
	id.size = strlen(device_id);
	strcpy(will_topic_name, topic("status"));
	will_topic.topic.utf8 = (const uint8_t *)will_topic_name;
	will_topic.topic.size = strlen(will_topic_name);

	mqtt_client_init(&client);
	client.broker = &broker;
	client.evt_cb = on_event;
	client.client_id = id;
	if (password.size > 0) {
		client.user_name = &id;
		client.password = &password;
	}
	client.will_topic = &will_topic;
	client.will_message = &will_message;
	client.will_retain = 1;
	client.clean_session = 1; /* commands sent while offline must not arrive later */
	client.keepalive = MQTT_KEEPALIVE_S;
	client.protocol_version = MQTT_VERSION_3_1_1;
	client.rx_buf = rx_buf;
	client.rx_buf_size = sizeof(rx_buf);
	client.tx_buf = tx_buf;
	client.tx_buf_size = sizeof(tx_buf);

	if (MQTT_TLS) {
		static const sec_tag_t tags[] = {CA_CERT_TAG};
		struct mqtt_sec_config *tls = &client.transport.tls.config;

		client.transport.type = MQTT_TRANSPORT_SECURE;
		tls->peer_verify = ZSOCK_TLS_PEER_VERIFY_REQUIRED;
		tls->sec_tag_list = tags;
		tls->sec_tag_count = ARRAY_SIZE(tags);
		tls->hostname = MQTT_HOST;
	} else {
		client.transport.type = MQTT_TRANSPORT_NON_SECURE;
	}

	connected = false;
	ret = mqtt_connect(&client);
	if (ret) {
		return ret;
	}

	/* A dead link must not block this thread forever. */
	zsock_setsockopt(client_socket(), ZSOCK_SOL_SOCKET, ZSOCK_SO_SNDTIMEO, &timeout,
			 sizeof(timeout));
	zsock_setsockopt(client_socket(), ZSOCK_SOL_SOCKET, ZSOCK_SO_RCVTIMEO, &timeout,
			 sizeof(timeout));

	ret = poll_client(MQTT_CONNACK_TIMEOUT_MS);
	if (ret == 0 && !connected) {
		ret = -ECONNREFUSED;
	}
	if (ret) {
		mqtt_abort(&client);
	}
	return ret;
}

static int subscribe(void)
{
	const char *name = topic("command");
	struct mqtt_topic command_topic = {
		.topic = {.utf8 = (const uint8_t *)name, .size = strlen(name)},
		.qos = MQTT_QOS_1_AT_LEAST_ONCE,
	};
	const struct mqtt_subscription_list list = {
		.list = &command_topic,
		.list_count = 1,
		.message_id = next_message_id(),
	};

	return mqtt_subscribe(&client, &list);
}

/* Runs until the connection is lost. */
static void run_session(int watchdog)
{
	bool ok;

	alert_message_id = 0;
	ok = subscribe() == 0 && publish("status", ONLINE, true) == 0 &&
		  publish_info() == 0 && publish_config() == 0 &&
		  publish_state_if_due(true) == 0;

	if (ok) {
		finish_wifi_command();
	}

	while (ok && connected && !restart_wanted && !switch_wanted && wifi_is_connected()) {
		int ret = poll_client(CLOUD_POLL_MS);

		task_wdt_feed(watchdog);
		if (ret == 0 && connected) {
			ret = mqtt_live(&client);
		}
		if ((ret != 0 && ret != -EAGAIN) || client.unacked_ping > 1) {
			LOG_WRN("Connection problem: %d", ret);
			break;
		}
		if (connected) {
			finish_calibrate_command();
			ok = publish_alert_if_any() == 0 && publish_state_if_due(false) == 0;
		}
	}

	if (connected) {
		mqtt_abort(&client);
	}
	connected = false;
}

/*
 * Saves the new WiFi only after reaching the broker through it, so that a mistake cannot
 * cut the device off. Returns NULL, or the error for the answer.
 */
static const char *switch_wifi(struct wifi_credentials *cred, int watchdog)
{
	int ret = -ENOTCONN;

	if (wifi_connect(&new_wifi) != 0) {
		return "wifi_failed";
	}
	for (int i = 0; i < 3 && ret != 0; i++) {
		k_sleep(K_SECONDS(i));
		task_wdt_feed(watchdog);
		ret = open_connection();
	}
	task_wdt_feed(watchdog);
	if (ret) {
		LOG_WRN("Broker not reachable through the new WiFi: %d", ret);
		return "broker_unreachable";
	}
	mqtt_disconnect(&client, NULL);

	if (wifi_save_credentials(&new_wifi) != 0) {
		(void)wifi_save_credentials(cred); /* only one of the two may have changed */
		return "save_failed";
	}
	*cred = new_wifi;
	return NULL;
}

void cloud_init(void)
{
	uint8_t mac[6];

	wifi_mac(mac);
	snprintk(device_id, sizeof(device_id), DEVICE_ID_PREFIX "%02X%02X%02X%02X%02X%02X", mac[0],
		 mac[1], mac[2], mac[3], mac[4], mac[5]);
	LOG_INF("Device ID %s", device_id);
}

void cloud_run(struct wifi_credentials *cred)
{
	uint32_t backoff_ms = MQTT_BACKOFF_MIN_MS;
	const int watchdog = task_wdt_add(WATCHDOG_MAIN_MS, NULL, NULL);

	if (MQTT_TLS) {
		static const char ca_cert[] = {
#include "ca.pem.inc"
			'\0', /* PEM must be terminated */
		};
		int ret = tls_credential_add(CA_CERT_TAG, TLS_CREDENTIAL_CA_CERTIFICATE, ca_cert,
					     sizeof(ca_cert));

		if (ret) {
			LOG_ERR("CA certificate not accepted: %d", ret);
		}
	} else {
		LOG_WRN("The broker connection is NOT encrypted, see MQTT_TLS in app_config.h");
	}

	while (true) {
		int err;

		task_wdt_feed(watchdog);
		if (!wifi_is_connected() && wifi_connect(cred) != 0) {
			continue;
		}

		err = open_connection();
		if (err == 0) {
			LOG_INF("Connected to the broker");
			backoff_ms = MQTT_BACKOFF_MIN_MS;
			run_session(watchdog);
			if (restart_wanted) {
				LOG_INF("Restarting, as commanded");
				k_sleep(K_SECONDS(1)); /* let the answer and the log out */
				wifi_restart_device();
			}
			if (switch_wanted) {
				k_sleep(K_SECONDS(1)); /* let the answer out */
				switch_wanted = false;
				wifi_error = switch_wifi(cred, watchdog);
				if (wifi_error != NULL) {
					LOG_WRN("New WiFi not used: %s", wifi_error);
					(void)wifi_connect(cred); /* tried again above */
				}
				continue;
			}
			LOG_WRN("Disconnected from the broker");
		} else {
			LOG_WRN("Cannot connect to " MQTT_HOST ":"
				STRINGIFY(MQTT_PORT) ": %d", err);
		}

		/* Plus up to 20%, so that devices do not all come back at the same moment. */
		k_sleep(K_MSEC(backoff_ms + sys_rand32_get() % (backoff_ms / 5)));
		backoff_ms = MIN(backoff_ms * 2, MQTT_BACKOFF_MAX_MS);
	}
}
