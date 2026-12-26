#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/net/http/server.h>
#include <zephyr/net/http/service.h>
#include <zephyr/sys/reboot.h>

#include "app_config.h"
#include "form.h"
#include "portal.h"
#include "wifi.h"

LOG_MODULE_REGISTER(portal);

static const char setup_page[] =
	"<!DOCTYPE html>"
	"<html>"
	"<head><title>MMWave Setup</title></head>"
	"<body>"
	"<h2>WiFi Setup</h2>"
	"<form action=\"/save\" method=\"POST\">"
	"SSID:<br>"
	"<input type=\"text\" name=\"ssid\"><br>"
	"Password:<br>"
	"<input type=\"password\" name=\"pass\"><br><br>"
	"<input type=\"submit\" value=\"Connect\">"
	"</form>"
	"</body>"
	"</html>";

static void reboot(struct k_work *work)
{
	sys_reboot(SYS_REBOOT_COLD);
}
static K_WORK_DELAYABLE_DEFINE(reboot_work, reboot);

/* Try the submitted credentials and save them only if they work. Returns the reply page. */
static const char *handle_save(const char *body)
{
	struct wifi_credentials cred;
	int ssid_len = form_get(body, "ssid", cred.ssid, sizeof(cred.ssid));
	int pass_len = form_get(body, "pass", cred.pass, sizeof(cred.pass));

	if (ssid_len == 0 || ssid_len == -ENOENT) {
		return "<h3>SSID cannot be empty</h3><a href='/'>Go Back</a>";
	}
	if (ssid_len < 0 || pass_len < 0) {
		return "<h3>Invalid SSID or Password</h3><a href='/'>Go Back</a>";
	}
	if (wifi_connect(&cred) != 0) {
		return "<h3>Connection Failed</h3>"
		       "<p>Incorrect SSID or Password</p>"
		       "<a href='/'>Try Again</a>";
	}
	if (wifi_save_credentials(&cred) != 0) {
		LOG_ERR("Could not save WiFi credentials");
		return "<h3>Connected, but saving failed</h3><a href='/'>Try Again</a>";
	}

	k_work_schedule(&reboot_work, K_SECONDS(1)); /* let the reply go out first */
	LOG_INF("WiFi saved, restarting to switch from the setup network to %s", cred.ssid);
	return "<h3>Connected successfully. Rebooting...</h3>"
	       "<p>The device now uses your WiFi, so the " PORTAL_AP_SSID
	       " network will disappear. You can rejoin your own WiFi.</p>";
}

static int save_cb(struct http_client_ctx *client, enum http_transaction_status status,
		   const struct http_request_ctx *req, struct http_response_ctx *resp,
		   void *user_data)
{
	/* Fits both field names plus an SSID and password with every byte %-encoded. */
	static char body[3 * (WIFI_SSID_MAX_LEN + WIFI_PSK_MAX_LEN) + 16];
	static size_t len;

	if (status == HTTP_SERVER_TRANSACTION_ABORTED ||
	    status == HTTP_SERVER_TRANSACTION_COMPLETE) {
		len = 0;
		return 0;
	}

	/* The body can arrive in several pieces. */
	if (len + req->data_len >= sizeof(body)) {
		len = 0;
		return -ENOMEM;
	}
	memcpy(&body[len], req->data, req->data_len);
	len += req->data_len;

	if (status == HTTP_SERVER_REQUEST_DATA_FINAL) {
		body[len] = '\0';
		len = 0;
		resp->body = (const uint8_t *)handle_save(body);
		resp->body_len = strlen((const char *)resp->body);
		resp->final_chunk = true;
	}
	return 0;
}

static struct http_resource_detail_static setup_detail = {
	.common = {
		.type = HTTP_RESOURCE_TYPE_STATIC,
		.bitmask_of_supported_http_methods = BIT(HTTP_GET),
		.content_type = "text/html",
	},
	.static_data = setup_page,
	.static_data_len = sizeof(setup_page) - 1,
};

static struct http_resource_detail_dynamic save_detail = {
	.common = {
		.type = HTTP_RESOURCE_TYPE_DYNAMIC,
		.bitmask_of_supported_http_methods = BIT(HTTP_POST),
		.content_type = "text/html",
	},
	.cb = save_cb,
};

static uint16_t port = 80;

HTTP_SERVICE_DEFINE(portal_service, NULL, &port, CONFIG_HTTP_SERVER_MAX_CLIENTS, 10, NULL, NULL,
		    NULL);
HTTP_RESOURCE_DEFINE(setup_resource, portal_service, "/", &setup_detail);
HTTP_RESOURCE_DEFINE(save_resource, portal_service, "/save", &save_detail);

int portal_start(void)
{
	int ret = wifi_start_ap();

	if (ret) {
		return ret;
	}

	LOG_INF("Setup portal: join \"%s\", open http://%s", PORTAL_AP_SSID, PORTAL_AP_IP);
	return http_server_start();
}
