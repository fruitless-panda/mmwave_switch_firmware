/* Reconnecting after the router was off, with a fake of the ESP32 WiFi driver. */
#include <zephyr/net/net_if.h>
#include <zephyr/net/net_mgmt.h>
#include <zephyr/net/wifi_mgmt.h>
#include <zephyr/ztest.h>

static int fake_net_mgmt(uint64_t request, void *data);

#undef net_mgmt
#define net_mgmt(request, iface, data, len) fake_net_mgmt(request, data)
#include "../../../src/wifi.c"

#define ASSOCIATION_TIME K_SECONDS(2)

static enum wifi_iface_state driver = WIFI_STATE_DISCONNECTED;
static bool router_on;
static int silent_dhcp; /* so many joins get no address */
static k_timeout_t dhcp_time;

static void send_event(uint64_t event, int status)
{
	struct wifi_status info = {.status = status};
	struct net_mgmt_event_callback cb = {.info = &info};

	if (event == NET_EVENT_IPV4_DHCP_BOUND) {
		ipv4_event(&cb, event, sta);
	} else {
		wifi_event(&cb, event, sta);
	}
}

/* Like the driver: "connected" is only reported once DHCP is done. */
static void dhcp_done(struct k_work *work)
{
	send_event(NET_EVENT_WIFI_CONNECT_RESULT, 0);
	send_event(NET_EVENT_IPV4_DHCP_BOUND, 0);
}
static K_WORK_DELAYABLE_DEFINE(dhcp_work, dhcp_done);

static void association_done(struct k_work *work)
{
	if (!router_on) {
		driver = WIFI_STATE_DISCONNECTED;
		send_event(NET_EVENT_WIFI_CONNECT_RESULT, 1);
		return;
	}
	driver = WIFI_STATE_COMPLETED;
	if (silent_dhcp > 0) {
		silent_dhcp--;
	} else {
		k_work_schedule(&dhcp_work, dhcp_time);
	}
}
static K_WORK_DELAYABLE_DEFINE(association_work, association_done);

static void lose_link(void)
{
	k_work_cancel_delayable(&dhcp_work);
	driver = WIFI_STATE_DISCONNECTED;
	send_event(NET_EVENT_WIFI_DISCONNECT_RESULT, 0);
}

static int fake_net_mgmt(uint64_t request, void *data)
{
	if (request == NET_REQUEST_WIFI_CONNECT) {
		if (driver != WIFI_STATE_DISCONNECTED) {
			send_event(NET_EVENT_WIFI_CONNECT_RESULT, 1);
			return -EALREADY;
		}
		driver = WIFI_STATE_SCANNING;
		k_work_schedule(&association_work, ASSOCIATION_TIME);
	} else if (request == NET_REQUEST_WIFI_DISCONNECT) {
		lose_link();
	} else if (request == NET_REQUEST_WIFI_IFACE_STATUS) {
		((struct wifi_iface_status *)data)->state = driver;
	}
	return 0;
}

static void lose_and_restore_router(void)
{
	static const struct wifi_credentials cred = {.ssid = "home", .pass = "12345678"};

	/* Leave nothing over from the previous test. */
	k_work_cancel_delayable(&association_work);
	lose_link();

	router_on = true;
	silent_dhcp = 0;
	zassert_ok(wifi_connect(&cred));

	router_on = false;
	lose_link();
	zassert_false(wifi_is_connected());
	zassert_not_ok(wifi_connect(&cred), "connected without a router");

	router_on = true;
}

static void expect_reconnect(int minutes)
{
	static const struct wifi_credentials cred = {.ssid = "home", .pass = "12345678"};
	k_timepoint_t end = sys_timepoint_calc(K_MINUTES(minutes));

	/* The same loop as in cloud_run(). */
	while (!wifi_is_connected() && wifi_connect(&cred) != 0) {
		zassert_false(sys_timepoint_expired(end), "still not reconnected");
	}

	k_sleep(K_MINUTES(1));
	zassert_true(wifi_is_connected(), "did not stay connected");
}

ZTEST(wifi, test_router_back)
{
	dhcp_time = K_SECONDS(3);
	lose_and_restore_router();
	expect_reconnect(1);
}

/* The router accepts devices before its DHCP server runs. */
ZTEST(wifi, test_router_back_without_dhcp_at_first)
{
	dhcp_time = K_SECONDS(3);
	lose_and_restore_router();
	silent_dhcp = 2;
	expect_reconnect(3);
}

/* The DHCP client waits up to 10 s before it even asks. */
ZTEST(wifi, test_slow_dhcp)
{
	dhcp_time = K_SECONDS(3);
	lose_and_restore_router();
	dhcp_time = K_SECONDS(11);
	expect_reconnect(3);
}

ZTEST(wifi, test_forget_credentials)
{
	const struct wifi_credentials cred = {.ssid = "home", .pass = "12345678"};
	struct wifi_credentials loaded;

	zassert_ok(settings_subsys_init());
	zassert_ok(wifi_save_credentials(&cred));
	zassert_true(wifi_load_credentials(&loaded));
	zassert_str_equal(loaded.ssid, "home");
	zassert_str_equal(loaded.pass, "12345678");

	zassert_ok(wifi_forget_credentials());
	zassert_false(wifi_load_credentials(&loaded));
	zassert_str_equal(loaded.pass, "");

	/* Can be set up again */
	zassert_ok(wifi_save_credentials(&cred));
	zassert_true(wifi_load_credentials(&loaded));
}

ZTEST_SUITE(wifi, NULL, NULL, NULL, NULL, NULL);
