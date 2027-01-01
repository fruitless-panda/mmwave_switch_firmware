/* Application constants. Detection values are the same as in the Arduino firmware. */
#ifndef APP_CONFIG_H
#define APP_CONFIG_H

#define DEVICE_ID_PREFIX "STD-BLARExSENSE-" /* followed by the MAC address */
#define FIRMWARE_VERSION "1.5.0"
#define HARDWARE_VERSION "esp32-r1"

/*
 * MQTT broker.
 * MQTT_TLS 1: encrypted, the broker's certificate is checked against certs/ca.pem and
 *             must be issued for MQTT_HOST. Always use this in products.
 * MQTT_TLS 0: not encrypted, only for tests on your own network. Uses the test broker.
 */
#define MQTT_TLS      1

#if MQTT_TLS
#define MQTT_HOST     "bxsense-mqtt.bigblareinnovations.com"
#define MQTT_PASSWORD "" /* the user name is the device ID; "" connects without a login */
#define MQTT_PORT     8883
#else
#define MQTT_HOST     "192.168.29.158" /* the laptop with the test broker */
#define MQTT_PASSWORD ""
#define MQTT_PORT     1883
#endif

#define CA_CERT_TAG             1
#define MQTT_KEEPALIVE_S        30
#define MQTT_CONNACK_TIMEOUT_MS 5000
#define MQTT_BACKOFF_MIN_MS     1000
#define MQTT_BACKOFF_MAX_MS     60000

#define STATE_INTERVAL_MS     60000 /* report at least this often */
#define STATE_MIN_INTERVAL_MS 1000  /* and at most this often */
#define CLOUD_POLL_MS         100   /* how fast a change is noticed */

/* A thread that is stuck for so long restarts the device. Both wait much shorter normally. */
#define WATCHDOG_RADAR_MS 10000
#define WATCHDOG_MAIN_MS  300000 /* must cover the longest wait for WiFi and the broker */

/* Defaults, until changed with the set_config command. */
#define MOVING_THRESHOLD        200
#define STATIONARY_THRESHOLD    30
#define ABSENCE_TIMEOUT_S       3

#define ABSENCE_TIMEOUT_MAX_S   3600
#define CALIBRATION_DURATION_MS 5000

#define TOUCH_ENABLED     0 /* set to 1 once the touch sensor is connected */
#define TOUCH_DEBOUNCE_MS 50

/* Where the device is used. Without it, channels 12 and 13 are often not found. */
#define WIFI_COUNTRY            "IN"
#define WIFI_CONNECT_TIMEOUT_MS 20000 /* includes getting an address */
#define PORTAL_RETRY_MS         30000 /* how often to retry the saved WiFi */
#define PORTAL_AP_SSID          "MMWave_Switch"
#define PORTAL_AP_CHANNEL       1
#define PORTAL_AP_IP            "192.168.4.1"
#define PORTAL_AP_NETMASK       "255.255.255.0"

#endif
