#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/net/dhcpv4_server.h>
#include <zephyr/net/net_event.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/net_mgmt.h>
#include <zephyr/net/wifi_mgmt.h>
#include <zephyr/settings/settings.h>
#ifdef CONFIG_WIFI_ESP32
#include <esp_rom_sys.h>
#include <esp_wifi.h>
#include <hal/wdt_hal.h>
#include <soc/reset_reasons.h>
#include <soc/rtc.h>
#endif

#include "app_config.h"
#include "wifi.h"

LOG_MODULE_REGISTER(app_wifi);

#define SSID_KEY "device/ssid"
#define PASS_KEY "device/pass"

#define EV_IP   BIT(0) /* joined the router and has an address */
#define EV_FAIL BIT(1) /* connect attempt failed, or link lost */

#define RETRY_DELAY K_MSEC(500)

static K_EVENT_DEFINE(events);
static struct net_mgmt_event_callback wifi_cb;
static struct net_mgmt_event_callback ipv4_cb;
static struct net_if *sta;
static atomic_t ap_clients;

/* The portal and the main thread can both ask to connect. */
static K_MUTEX_DEFINE(connect_lock);

static const char *failure_text(enum wifi_conn_status status)
{
	switch (status) {
	case WIFI_STATUS_CONN_WRONG_PASSWORD:
		return "wrong password";
	case WIFI_STATUS_CONN_TIMEOUT:
		return "no answer from the router";
	case WIFI_STATUS_CONN_AP_NOT_FOUND:
		return "network not found";
	default:
		return "refused";
	}
}

static void wifi_event(struct net_mgmt_event_callback *cb, uint64_t event, struct net_if *iface)
{
	const struct wifi_status *status = cb->info;

	if (event == NET_EVENT_WIFI_CONNECT_RESULT) {
		if (status->status != 0) {
			LOG_WRN("WiFi attempt failed: %s", failure_text(status->conn_status));
			k_event_post(&events, EV_FAIL);
		}
	} else if (event == NET_EVENT_WIFI_DISCONNECT_RESULT) {
		LOG_WRN("WiFi link lost");
		k_event_clear(&events, EV_IP);
		k_event_post(&events, EV_FAIL);
	} else if (event == NET_EVENT_WIFI_AP_ENABLE_RESULT) {
		LOG_INF("Access point \"" PORTAL_AP_SSID "\" %s",
			status->status == 0 ? "is on air" : "FAILED to start");
	} else if (event == NET_EVENT_WIFI_AP_STA_CONNECTED) {
		atomic_inc(&ap_clients);
		LOG_INF("A device joined the setup network");
	} else if (event == NET_EVENT_WIFI_AP_STA_DISCONNECTED) {
		atomic_dec(&ap_clients);
		LOG_INF("A device left the setup network");
	}
}

static void ipv4_event(struct net_mgmt_event_callback *cb, uint64_t event, struct net_if *iface)
{
	if (event == NET_EVENT_IPV4_DHCP_BOUND && iface == sta) {
		k_event_post(&events, EV_IP);
	}
}

void wifi_init(void)
{
	struct wifi_reg_domain country = {.oper = WIFI_MGMT_SET, .country_code = WIFI_COUNTRY};
	int ret;

	sta = net_if_get_wifi_sta();
	net_if_set_default(sta);

	ret = net_mgmt(NET_REQUEST_WIFI_REG_DOMAIN, sta, &country, sizeof(country));
	if (ret) {
		LOG_ERR("WiFi country not set: %d", ret);
	}

	net_mgmt_init_event_callback(&wifi_cb, wifi_event,
				     NET_EVENT_WIFI_CONNECT_RESULT |
				     NET_EVENT_WIFI_DISCONNECT_RESULT |
				     NET_EVENT_WIFI_AP_ENABLE_RESULT |
				     NET_EVENT_WIFI_AP_STA_CONNECTED |
				     NET_EVENT_WIFI_AP_STA_DISCONNECTED);
	net_mgmt_add_event_callback(&wifi_cb);

	net_mgmt_init_event_callback(&ipv4_cb, ipv4_event, NET_EVENT_IPV4_DHCP_BOUND);
	net_mgmt_add_event_callback(&ipv4_cb);
}

bool wifi_load_credentials(struct wifi_credentials *cred)
{
	memset(cred, 0, sizeof(*cred));

	/* An open network has no saved password. */
	(void)settings_load_one(PASS_KEY, cred->pass, sizeof(cred->pass) - 1);
	return settings_load_one(SSID_KEY, cred->ssid, sizeof(cred->ssid) - 1) > 0;
}

int wifi_save_credentials(const struct wifi_credentials *cred)
{
	int ret = settings_save_one(PASS_KEY, cred->pass, strlen(cred->pass));

	if (ret) {
		return ret;
	}
	return settings_save_one(SSID_KEY, cred->ssid, strlen(cred->ssid));
}

int wifi_forget_credentials(void)
{
	/* Without a name, the password is never used. */
	int ret = settings_delete(SSID_KEY);

	return ret ? ret : settings_delete(PASS_KEY);
}

static struct wifi_iface_status station_status(void)
{
	struct wifi_iface_status status = {0};

	(void)net_mgmt(NET_REQUEST_WIFI_IFACE_STATUS, sta, &status, sizeof(status));
	return status;
}

/*
 * Ask the driver: it reports a connection only once there is an address, but refuses
 * new attempts from the moment it has joined the router.
 */
static void drop_link(void)
{
	if (station_status().state == WIFI_STATE_COMPLETED) {
		net_mgmt(NET_REQUEST_WIFI_DISCONNECT, sta, NULL, 0);
		k_sleep(RETRY_DELAY);
	}
}

static int connect_locked(const struct wifi_credentials *cred)
{
	k_timepoint_t end = sys_timepoint_calc(K_MSEC(WIFI_CONNECT_TIMEOUT_MS));
	struct wifi_connect_req_params params = {
		.ssid = (const uint8_t *)cred->ssid,
		.ssid_length = strlen(cred->ssid),
		.psk = (const uint8_t *)cred->pass,
		.psk_length = strlen(cred->pass),
		.security = cred->pass[0] ? WIFI_SECURITY_TYPE_PSK : WIFI_SECURITY_TYPE_NONE,
		.channel = WIFI_CHANNEL_ANY,
		.band = WIFI_FREQ_BAND_2_4_GHZ,
	};

	LOG_INF("Connecting to %s", cred->ssid);

	while (!sys_timepoint_expired(end)) {
		/*
		 * An earlier attempt cannot be cancelled: the driver refuses a new one until
		 * it ends, and it may still succeed late. Drop that link, then try again.
		 */
		drop_link();

		k_event_clear(&events, EV_IP | EV_FAIL);
		if (net_mgmt(NET_REQUEST_WIFI_CONNECT, sta, &params, sizeof(params)) == 0 &&
		    k_event_wait(&events, EV_IP | EV_FAIL, false,
				 sys_timepoint_timeout(end)) == EV_IP) {
			LOG_INF("WiFi connected");
			return 0;
		}
		k_sleep(RETRY_DELAY);
	}

	drop_link();
	LOG_WRN("WiFi connection failed");
	return -ETIMEDOUT;
}

int wifi_connect(const struct wifi_credentials *cred)
{
	int ret;

	k_mutex_lock(&connect_lock, K_FOREVER);
	ret = connect_locked(cred);
	k_mutex_unlock(&connect_lock);
	return ret;
}

bool wifi_ap_in_use(void)
{
	return atomic_get(&ap_clients) > 0;
}

bool wifi_is_connected(void)
{
	return k_event_test(&events, EV_IP) != 0;
}

int wifi_rssi(void)
{
	return station_status().rssi;
}

void wifi_mac(uint8_t mac[6])
{
	memcpy(mac, net_if_get_link_addr(sta)->addr, 6);
}

void wifi_ip_address(char buf[NET_IPV4_ADDR_LEN])
{
	struct net_in_addr *addr = net_if_ipv4_get_global_addr(sta, NET_ADDR_PREFERRED);

	if (addr == NULL || net_addr_ntop(NET_AF_INET, addr, buf, NET_IPV4_ADDR_LEN) == NULL) {
		strcpy(buf, "0.0.0.0");
	}
}

int wifi_start_ap(void)
{
	struct net_if *ap = net_if_get_wifi_sap();
	struct wifi_connect_req_params params = {
		.ssid = (const uint8_t *)PORTAL_AP_SSID,
		.ssid_length = sizeof(PORTAL_AP_SSID) - 1,
		.security = WIFI_SECURITY_TYPE_NONE,
		.channel = PORTAL_AP_CHANNEL,
		.band = WIFI_FREQ_BAND_2_4_GHZ,
	};
	struct net_in_addr addr;
	struct net_in_addr netmask;
	int ret;

	net_addr_pton(NET_AF_INET, PORTAL_AP_IP, &addr);
	net_addr_pton(NET_AF_INET, PORTAL_AP_NETMASK, &netmask);

	net_if_ipv4_set_gw(ap, &addr);
	if (net_if_ipv4_addr_add(ap, &addr, NET_ADDR_MANUAL, 0) == NULL) {
		return -ENOMEM;
	}
	net_if_ipv4_set_netmask_by_addr(ap, &addr, &netmask);

	addr.s4_addr[3] += 10; /* first address handed out */
	ret = net_dhcpv4_server_start(ap, &addr);
	if (ret) {
		return ret;
	}

	return net_mgmt(NET_REQUEST_WIFI_AP_ENABLE, ap, &params, sizeof(params));
}

#ifdef CONFIG_WIFI_ESP32 /* not in the tests */
void wifi_restart_device(void)
{
	wdt_hal_context_t rtc_wdt = RWDT_HAL_CONTEXT_DEFAULT();

	(void)esp_wifi_stop(); /* leaves the router properly */

	/*
	 * sys_reboot() resets little more than the CPU. After the setup network had been
	 * open, the radio then found no router until the power was cut. The RTC watchdog
	 * resets the whole chip.
	 */
	wdt_hal_init(&rtc_wdt, WDT_RWDT, 0, false);
	wdt_hal_write_protect_disable(&rtc_wdt);
	wdt_hal_config_stage(&rtc_wdt, WDT_STAGE0, rtc_clk_slow_freq_get_hz() / 10, /* 100 ms */
			     WDT_STAGE_ACTION_RESET_RTC);
	wdt_hal_enable(&rtc_wdt);
	wdt_hal_write_protect_enable(&rtc_wdt);
	k_sleep(K_FOREVER);
}

bool wifi_restarted_device(void)
{
	return esp_rom_get_reset_reason(0) == RESET_REASON_SYS_RTC_WDT;
}
#endif
