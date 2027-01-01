/*
 * HMMD mmWave presence switch.
 *
 * Threads:
 *   main             WiFi and the MQTT connection, the only one that waits on them
 *   radar            radar frames -> calibration -> presence -> relay, intrusion
 *   system workqueue touch button
 *   http_server      setup portal
 */
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>
#include <zephyr/task_wdt/task_wdt.h>

#include "app_config.h"
#include "calibration.h"
#include "cloud.h"
#include "intrusion.h"
#include "portal.h"
#include "presence.h"
#include "radar.h"
#include "relay.h"
#include "touch.h"
#include "wifi.h"

LOG_MODULE_REGISTER(app);

static void check(const char *what, int ret)
{
	if (ret) {
		LOG_ERR("%s init failed: %d", what, ret);
	}
}

int main(void)
{
	static struct wifi_credentials cred;
	bool calibrated;
	bool saved;
	bool online;
	int watchdog;

	/* One broken part must not stop the others, so only report errors. */
	check("Relay", relay_init());
	if (TOUCH_ENABLED) {
		check("Touch", touch_init());
	}
	check("Settings", settings_subsys_init());
	calibrated = calibration_load();
	presence_load_config();
	intrusion_load();
	/* Restarts the device when a thread hangs. Each thread adds itself. */
	check("Watchdog", task_wdt_init(DEVICE_DT_GET(DT_ALIAS(watchdog0))));
	check("Radar", radar_init());

	wifi_init();
	cloud_init();
	saved = wifi_load_credentials(&cred);
	online = saved && wifi_connect(&cred) == 0;
	if (!online) {
		check("Portal", portal_start());
	}

	if (!calibrated) {
		calibration_start();
	}

	if (online) {
		cloud_run(&cred);
	}

	/* The portal runs in its own thread and reboots the device when done. */
	watchdog = task_wdt_add(WATCHDOG_MAIN_MS, NULL, NULL);
	while (true) {
		task_wdt_feed(watchdog);
		LOG_WRN("WiFi %s, nothing is sent to the server. "
			"Join \"" PORTAL_AP_SSID "\" and open http://" PORTAL_AP_IP,
			saved ? "not reachable" : "not set up");
		k_sleep(K_MSEC(PORTAL_RETRY_MS));

		/*
		 * The router may only have been slow to start. Retrying takes the radio
		 * off the setup network's channel, so leave it alone while in use.
		 */
		if (saved && !wifi_ap_in_use() && wifi_connect(&cred) == 0) {
			LOG_INF("Saved WiFi is back, restarting to use it");
			k_sleep(K_SECONDS(1)); /* let the log out */
			wifi_restart_device();
		}
	}
}
