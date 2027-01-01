/* WiFi station, setup access point and saved credentials. */
#ifndef WIFI_H
#define WIFI_H

#include <stdbool.h>
#include <zephyr/net/net_ip.h>
#include <zephyr/net/wifi.h>

struct wifi_credentials {
	char ssid[WIFI_SSID_MAX_LEN + 1];
	char pass[WIFI_PSK_MAX_LEN + 1];
};

void wifi_init(void);

/* Returns false when nothing is saved. */
bool wifi_load_credentials(struct wifi_credentials *cred);
int wifi_save_credentials(const struct wifi_credentials *cred);
int wifi_forget_credentials(void);

/*
 * Connect and wait for an IP address, retrying for WIFI_CONNECT_TIMEOUT_MS.
 * Blocks.
 */
int wifi_connect(const struct wifi_credentials *cred);
bool wifi_is_connected(void);

int wifi_rssi(void);
void wifi_mac(uint8_t mac[6]);
void wifi_ip_address(char buf[NET_IPV4_ADDR_LEN]);

/* Open the setup network and hand out addresses on it. */
int wifi_start_ap(void);
bool wifi_ap_in_use(void); /* a phone or laptop has joined it */

/* Reset the whole chip, radio included. Use this instead of sys_reboot(). */
void wifi_restart_device(void);
bool wifi_restarted_device(void); /* the last start came from wifi_restart_device() */

#endif
