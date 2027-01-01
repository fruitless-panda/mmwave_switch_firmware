# MMWave Switch firmware documentation

For developers who build, change or maintain the firmware. If you only connect to the device over MQTT, read [INTEGRATION.md](INTEGRATION.md) instead.

Applies to firmware **1.5.0**.

## Contents

1. [Overview](#1-overview)
2. [Hardware](#2-hardware)
3. [Build, flash and monitor](#3-build-flash-and-monitor)
4. [Project files](#4-project-files)
5. [How it runs](#5-how-it-runs)
6. [Modules](#6-modules)
7. [Presence detection](#7-presence-detection)
8. [WiFi and setup portal](#8-wifi-and-setup-portal)
9. [MQTT connection](#9-mqtt-connection)
10. [Saved data](#10-saved-data)
11. [Settings](#11-settings)
12. [How to make common changes](#12-how-to-make-common-changes)
13. [Tests](#13-tests)
14. [Log messages and faults](#14-log-messages-and-faults)
15. [Known limits](#15-known-limits)

## 1. Overview

The firmware reads a Waveshare HMMD mmWave radar sensor, decides whether the room is occupied, and switches a relay. It reports its state over MQTT and accepts commands. Detection and relay keep working without WiFi.

It runs on an ESP32-WROOM-32 with Zephyr RTOS and replaces the earlier Arduino firmware.

```text
HMMD sensor --UART--> radar --> calibration --> presence --> relay --> GPIO25
                                                   |           ^
                                                   v           |
                             broker <--MQTT--> cloud --> command
                                                 |
                                 router <--> wifi <--> portal (first setup)
```

## 2. Hardware

| Function | Pin | Notes |
|---|---|---|
| Sensor TX to ESP32 RX | GPIO16 | UART2, 115200 baud |
| Sensor RX to ESP32 TX | GPIO17 | UART2 |
| Relay | GPIO25 | High-level trigger module with the load on its NC contact. "Relay on" means the load is on: the pin is low and the coil is released. With the load on NO, change `GPIO_ACTIVE_LOW` to `GPIO_ACTIVE_HIGH` in `app.overlay` |
| Touch button | GPIO26 | High when touched, with pull-down. Disabled in `app_config.h` |
| Serial log | UART0 | 115200 baud |

Pins are set in `app.overlay`. The UART2 pins come from the Zephyr board files.

The custom board has no automatic reset for flashing. It also carries chip revision 1.1, which Zephyr refuses by default, so `prj.conf` sets `CONFIG_ESP32_USE_UNSUPPORTED_REVISION=y`. The two "unsupported" lines at every start come from this and are expected.

## 3. Build, flash and monitor

Developed with Zephyr 4.5.0-rc1 and Zephyr SDK 1.0.1. All commands run in the `zephyrproject` folder.

Once per terminal:

```bash
source .venv/bin/activate
export ZEPHYR_BASE=$PWD/zephyr
```

Once per workspace, to download Espressif's WiFi libraries:

```bash
west blobs fetch hal_espressif
```

**Build:**

```bash
west build -p -b esp32_devkitc/esp32/procpu apps/mmwave_switch_firmware -d apps/mmwave_switch_firmware/build
```

Add `-- -DEXTRA_CONF_FILE=dev.conf` to log the stack use of every thread once a minute.

**Flash:** close the serial monitor, hold GPIO0 low, pulse EN to enter download mode, then run:

```bash
esptool --chip esp32 --port /dev/ttyUSB0 --baud 115200 --before no-reset --after no-reset \
  write-flash --flash-mode dio --flash-freq 40m --flash-size 4MB \
  0x1000 apps/mmwave_switch_firmware/build/zephyr/zephyr.bin
```

Release GPIO0 and reset the board afterwards. WiFi details, calibration and detection settings are kept.

**Erase all saved data**, also in download mode:

```bash
esptool --chip esp32 --port /dev/ttyUSB0 --baud 115200 --before no-reset --after no-reset \
  erase-region 0x3b0000 0x8000
```

**Monitor** (quit with Ctrl+]):

```bash
python -m serial.tools.miniterm /dev/ttyUSB0 115200
```

## 4. Project files

| Path | Content |
|---|---|
| `src/app_config.h` | **All settings of the application** |
| `src/main.c` | Start-up, and the fallback to the setup portal |
| `src/radar.c` | Sensor UART, radar thread, sensor fault detection |
| `src/radar_frame.c` | Decodes sensor frames |
| `src/calibration.c` | Measures and saves the empty room |
| `src/presence.c` | Presence detection and its settings |
| `src/intrusion.c` | Armed mode: saves it, raises and keeps alerts |
| `src/relay.c` | Relay output and its mode: auto, manual or armed |
| `src/touch.c` | Touch button |
| `src/wifi.c` | WiFi connection, access point, saved WiFi details |
| `src/portal.c` | Setup web page |
| `src/form.c` | Decodes the submitted web form |
| `src/cloud.c` | MQTT connection, reports, carrying out commands |
| `src/command.c` | Reads and checks command messages |
| `prj.conf` | Zephyr options |
| `dev.conf` | Extra options for debugging |
| `app.overlay` | Pins |
| `sections-rom.ld` | Linker section that Zephyr's HTTP server needs |
| `certs/ca.pem` | CA certificate used to check the broker |
| `tests/` | Tests that run on a PC |
| `docs/` | This document, the integration guide and the user guide |

## 5. How it runs

### Start-up (`main.c`)

1. Prepare relay (off), touch button if enabled, and saved settings.
2. Load the calibration, the detection settings, armed mode and an unconfirmed alert.
3. Start the watchdog and the radar. Detection runs from here on, whatever happens with WiFi.
4. Log the device ID, then connect to the saved WiFi, for up to 20 seconds.
5. If that fails or nothing is saved, start the setup portal.
6. If there is no calibration, start one.
7. If online, run the MQTT connection forever. Otherwise retry the saved WiFi every 30 seconds and restart once it works.

If one part fails to start, the firmware logs an error and continues with the rest.

### Threads

| Thread | Work | May wait on the network |
|---|---|---|
| `main` | WiFi connection and MQTT | Yes |
| `radar` | Frames, calibration, presence, relay, intrusion | No |
| HTTP server | Setup portal, only when it is needed | Yes |
| System work queue | Touch button, restart after setup | No |
| Zephyr's own threads | Network, WiFi, events, logging | |

The UART interrupt collects bytes and passes complete frames to the radar thread through a queue.

### Recovery from faults

- **Crash:** the log shows the cause, then the device restarts (`CONFIG_RESET_ON_FATAL_ERROR`).
- **Thread hangs:** the `radar` and `main` threads report to Zephyr's task watchdog. If one is silent for `WATCHDOG_RADAR_MS` or `WATCHDOG_MAIN_MS`, the device restarts.
- **Kernel hangs:** the hardware watchdog restarts the device after about 30 seconds.

Every new wait in the `main` thread must be much shorter than `WATCHDOG_MAIN_MS`, or call `task_wdt_feed()`.

### Shared data

| Data | Protection |
|---|---|
| Relay state and mode | Spinlock in `relay.c` |
| Detection settings | Spinlock in `presence.c`. Readers get a copy |
| Presence, activity, calibration status, sensor status | Atomic variables |
| Calibration values | Only used by the radar thread |
| MQTT client and command history | Only used by the main thread |
| Alerts | Message queue, from the radar thread to the main thread |
| Connecting to WiFi | Mutex in `wifi.c`, because portal and main thread can both ask |

Header files say which functions are safe to call from any thread.

## 6. Modules

| Module | Main functions |
|---|---|
| `radar` | `radar_init()`, `radar_is_ok()` |
| `calibration` | `calibration_load()`, `calibration_forget()`, `calibration_start()`, `calibration_status()`, `calibration_baseline()` |
| `presence` | `presence_load_config()`, `presence_set_config()`, `presence_forget_config()`, `presence_config()`, `presence_update()`, `presence_sensor_lost()`, `presence_state()`, `presence_activity()` |
| `intrusion` | `intrusion_load()`, `intrusion_save_armed()`, `intrusion_forget()`, `intrusion_update()`, `intrusion_peek_alert()`, `intrusion_confirm_alert()` |
| `relay` | `relay_set_from_presence()` (only in auto mode), `relay_set_manual()`, `relay_toggle_manual()`, `relay_set_mode()`, `relay_mode()` |
| `wifi` | `wifi_connect()` (blocks), `wifi_is_connected()`, `wifi_start_ap()`, `wifi_load_credentials()`, `wifi_save_credentials()`, `wifi_forget_credentials()` |
| `portal` | `portal_start()` |
| `cloud` | `cloud_init()` (sets and logs the device ID), `cloud_run()` (never returns) |
| `command` | `command_parse()` |

## 7. Presence detection

### Sensor frames

At start, and whenever data stops, the firmware sends the sensor a command that selects report mode. The sensor then sends about 9 frames per second:

| Bytes | Content |
|---|---|
| 0 to 3 | Header `F4 F3 F2 F1` |
| 4 to 8 | Not used |
| 9 to 40 | Energy of 16 distance gates, 16 bits each, little endian |
| 41 to 44 | Footer `F8 F7 F6 F5` |

After 2 seconds without a valid frame, the sensor counts as faulty. The log tells apart "no data" (power, or the wire to GPIO16) and "data but no valid frame" (baud rate, or the wire to GPIO17). This repeats until data returns. Meanwhile `presence_sensor_lost()` switches the relay off in automatic mode, once the absence timeout has passed since the last detection.

### Calibration

Averages each gate for 5 seconds with the room empty. The averages are the baseline and are saved. If the sensor fails meanwhile, the old baseline stays in use. If there is none, calibration starts again when the sensor returns.

### Decision

For every frame, `activity` is the largest rise above the baseline among gates 2 to 10. Gates 0, 1 and 11 to 15 are ignored.

| Condition, checked in this order | Result |
|---|---|
| `activity` >= moving threshold | `ROOM_MOVING`, restart the absence timer |
| Room is empty | Stays empty |
| `activity` >= stationary threshold | `ROOM_STATIONARY`, restart the absence timer |
| Absence timer is over | `ROOM_EMPTY` |

In automatic mode the relay is on in the moving and stationary states. In manual mode detection runs and is reported, but does not switch the relay. Back in automatic mode, the relay follows the room with the next sensor frame. Without a calibration, detection does not run.

### Intrusion alerts

`presence.c` passes every decision to `intrusion_update()`. In armed mode:

- The first decision that is not `ROOM_EMPTY` after an empty room raises an alert. Then the room must be empty again before the next one. Arming with somebody in the room therefore raises nothing until they have left.
- After a restart it does not wait for an empty room, because somebody may have cut the power to get in.
- Arming switches the relay off. `set_relay` and the touch button switch it, but do not leave armed mode.
- Alerts wait in a queue of 8. `cloud.c` sends the oldest and removes it when the broker confirms it (PUBACK). After a reconnect it is sent again.
- The ID of the newest alert is also saved in flash until it is confirmed. Without WiFi at the start, the device restarts when WiFi returns, and the alert must survive that.

The two thresholds and the absence timeout can be changed over MQTT with `set_config`. `app_config.h` only holds their defaults.

## 8. WiFi and setup portal

- The device uses normal station mode when it has working WiFi details. Otherwise it also opens the network `MMWave_Switch` with a web page on `http://192.168.4.1`.
- Submitted details are tested first and saved only if they work. Then the device restarts.
- While someone is connected to `MMWave_Switch`, the device does not retry the saved WiFi, because that would disturb the setup network.
- One connection attempt runs for up to 20 seconds and includes getting an address.
- After the connection is lost, `cloud_run()` calls `wifi_connect()` until it works again.

The ESP32 driver reports a connection only once DHCP has given an address, but refuses new attempts from the moment it has joined the router. `drop_link()` in `wifi.c` therefore asks the driver for its real state and leaves the router before it tries again. Without this, the device can stay offline after a router restart. `tests/wifi` covers this.

Restart with `wifi_restart_device()`, not `sys_reboot()`. `sys_reboot()` resets little more than the CPU: after the setup network had been open, the device logged `network not found` until its power was cut. `wifi_restart_device()` stops WiFi and lets the RTC watchdog reset the whole chip, so the boot log shows `RTCWDT_RTC_RESET`. This is normal, and `reset_reason` is still `software`.

`WIFI_COUNTRY` sets the allowed channels. Without it, networks on channels 12 and 13 may not be found.

## 9. MQTT connection

The messages are described in [INTEGRATION.md](INTEGRATION.md). This is how `cloud.c` handles them:

- **Device ID:** `DEVICE_ID_PREFIX` plus the MAC address. It is also the client ID and username.
- **Loop:** waits up to 100 ms for incoming data, then checks whether there is something to report.
- **On connect:** subscribes to `command`, then publishes `status`, `info`, `config` and `state`.
- **Reconnecting:** waits 1 second, doubling up to 60 seconds, plus up to 20% at random.
- **Repeated commands:** the last 8 IDs and answers are kept in memory. A known ID gets its old answer again.
- **Alerts:** checked on every loop, before `state`. One at a time.
- **Calibration:** answers `accepted`, and `finish_calibrate_command()` sends the final answer.
- **`reset_wifi`, `restart`, `factory_reset`:** erase what they have to, answer, close the connection so that the broker reports the device offline, and restart.
- **`set_wifi`:** answers `accepted` and ends the session. `switch_wifi()` then joins the new WiFi and saves it only after reaching the broker through it. Otherwise the device goes back to the old WiFi. `finish_wifi_command()` sends the final answer after reconnecting.
- **Log:** a command that contains `pass` is not printed, so that the WiFi password stays out of the log.
- **TLS:** checks the broker's certificate against `certs/ca.pem` and the name in `MQTT_HOST`. Expiry dates are not checked, because the device has no clock.

## 10. Saved data

Saved with Zephyr's settings module in NVS, in 32 KB of flash from `0x3b0000`.

| Key | Content |
|---|---|
| `device/ssid` | WiFi name |
| `device/pass` | WiFi password, **not encrypted** |
| `radar/baseline` | 16 calibration values |
| `presence/config` | Moving threshold, stationary threshold, absence timeout |
| `intrusion/armed` | Only there while armed |
| `intrusion/alert` | ID of the newest alert that the broker has not confirmed |

Settings with the wrong size or values that are not allowed are ignored, and the defaults are used. The relay position and manual mode are not saved.

## 11. Settings

Everything is in `src/app_config.h`. Build and flash again after a change.

| Setting | Default | Meaning |
|---|---|---|
| `DEVICE_ID_PREFIX` | `STD-BLARExSENSE-` | First part of the device ID |
| `FIRMWARE_VERSION` | `1.5.0` | Raise this with every release |
| `HARDWARE_VERSION` | `esp32-r1` | Board type |
| `MQTT_TLS` | `1` | `1` encrypts the connection. **Must be `1` in products** |
| `MQTT_HOST` | `bxsense-mqtt.bigblareinnovations.com` | Broker. With TLS it must match the certificate |
| `MQTT_PORT` | 8883 or 1883 | Follows `MQTT_TLS` |
| `MQTT_PASSWORD` | Empty | Empty connects without a login, which the production broker refuses. Set it before you build for that broker. **Do not commit a real password** |
| `MQTT_KEEPALIVE_S` | 30 | How soon a lost connection is noticed |
| `STATE_INTERVAL_MS` | 60000 | Longest time between two `state` messages |
| `STATE_MIN_INTERVAL_MS` | 1000 | Shortest time between two `state` messages |
| `WATCHDOG_RADAR_MS` | 10000 | The device restarts if the radar thread hangs for so long |
| `WATCHDOG_MAIN_MS` | 300000 | The same for the main thread. Must cover the longest wait for WiFi and the broker |
| `MOVING_THRESHOLD` | 200 | Default, can be changed over MQTT |
| `STATIONARY_THRESHOLD` | 30 | Default, can be changed over MQTT |
| `ABSENCE_TIMEOUT_S` | 3 | Default, can be changed over MQTT |
| `ABSENCE_TIMEOUT_MAX_S` | 3600 | Largest value that `set_config` accepts |
| `CALIBRATION_DURATION_MS` | 5000 | Length of a calibration |
| `TOUCH_ENABLED` | `0` | `1` once a touch sensor is connected |
| `TOUCH_DEBOUNCE_MS` | 50 | How long the button must be stable |
| `WIFI_COUNTRY` | `IN` | Country where the device is used |
| `WIFI_CONNECT_TIMEOUT_MS` | 20000 | Length of one connection attempt. `CONFIG_HTTP_SERVER_CLIENT_INACTIVITY_TIMEOUT` in `prj.conf` must be more than twice as long |
| `PORTAL_RETRY_MS` | 30000 | Pause between retries of the saved WiFi |
| `PORTAL_AP_*` | | Name, channel and address of the setup network |

A device that has received `set_config` keeps its own values, even if new firmware has other defaults.

## 12. How to make common changes

**Connect to the real broker:** set `MQTT_TLS` to `1`, then `MQTT_HOST` and `MQTT_PASSWORD`. Replace `certs/ca.pem` if the certificate does not come from Let's Encrypt. The firmware supports certificates with RSA, P-256 and P-384 keys, signed with SHA-256 or SHA-384. Others need more `CONFIG_PSA_WANT_*` options in `prj.conf`.

**Add a command:**

1. Add an action to `enum command_action` in `command.h`, and its parameters to `struct command`.
2. Read and check the parameters in `command_parse()`.
3. Carry it out in `run_command()` in `cloud.c`, and always send a result.
4. Add good and bad examples to `tests/src/main.c`.
5. Describe it in `INTEGRATION.md`.

**Add a field to `state`:** add it to the payload in `publish_state_if_due()`. If a change must be sent at once, also add it to `struct report` and `same_report()`. Check that the payload buffer is large enough.

**Connect the touch button:** set `TOUCH_ENABLED` to `1`. Without a button the input can pick up noise and switch the relay.

## 13. Tests

They run on a Linux PC, without a board:

```bash
west build -p -b native_sim/native/64 apps/mmwave_switch_firmware/tests -d /tmp/test-app
(cd /tmp && /tmp/test-app/zephyr/zephyr.exe)

west build -p -b native_sim/native/64 apps/mmwave_switch_firmware/tests/wifi -d /tmp/test-wifi
/tmp/test-wifi/zephyr/zephyr.exe
```

| Test | Covers |
|---|---|
| `tests/src/main.c` | Sensor frames, web form, command messages |
| `tests/src/presence.c` | Detection with changed settings, limits, saving, sensor failure. Relay modes. Alerts, also after a restart |
| `tests/wifi` | Reconnecting after the router was off, including a slow or silent DHCP server. Saving and erasing WiFi details |

`cloud.c` has no automatic test. Test it against a local Mosquitto broker: every command, a repeated ID, a broker restart, and unplugging the device. For `set_wifi`, try a working WiFi, a wrong password, and a WiFi without internet: in the last two cases the device must return to the old WiFi. For alerts, disconnect the network before somebody enters, and cut the power while armed.

## 14. Log messages and faults

| Message | Meaning |
|---|---|
| `COMMS ERROR: no data from mmWave sensor` | Check sensor power and the wire to GPIO16 |
| `COMMS ERROR: ... no valid frame` | Check baud rate and the wire to GPIO17 |
| `AWAITING CALIBRATION` | No calibration, or one is running |
| `Sensor failed, relay OFF` | No sensor data for the absence timeout, in automatic mode |
| `... relay ON (manual)` | The mode: `auto`, `manual` or `armed`. Detection runs in all of them |
| `INTRUSION, alert ...` | Somebody entered while armed. The ID is the one in the MQTT message |
| `Still armed after the restart` | Armed mode was saved |
| `WiFi attempt failed: network not found` | Wrong name, out of range, 5 GHz only, or a channel that is not allowed. If it starts after a crash while the setup network was open, cut the power once: a crash does not reset the whole chip |
| `WiFi attempt failed: wrong password` | Password does not match |
| `Cannot connect to ...: -116` | The broker did not answer: address, firewall or network |
| `Cannot connect to ...: -111` | Nothing listens on this port |
| `Broker refused the connection` | Wrong login |
| `Device ID ...` | Printed at every start, also without WiFi |
| `command with a password, not shown` | A command that contains `pass`, normally `set_wifi` |
| `New WiFi not used: ...` | `set_wifi` failed, the device returns to the old WiFi |
| `Restarting, as commanded` | After `restart`, `reset_wifi` or `factory_reset` |
| `The broker connection is NOT encrypted` | `MQTT_TLS` is `0` |
| `Settings not saved to flash` | Flash fault. The old settings stay in use |

After a crash the log shows the cause and the name of the thread. Then the board restarts. If it crashes again at every start, keep the monitor open to see the cause. Look up an address from the crash message with `addr2line`, using `build/zephyr/zephyr.elf` from the same build.

## 15. Known limits

Solve these before selling the product:

| Limit | Effect |
|---|---|
| TLS not tested on the board | Only tested on a PC. About 88% of the main RAM is already used at build time |
| One password for all devices | Whoever reads it from one device can log in as any other |
| No remote firmware update | Every update needs a cable |
| Watchdogs not tested on the board | Only built. Test them by blocking a thread on purpose |
| Intrusion detection is not a certified alarm | Cutting power and internet also stops the alerts. The backend must warn when an armed device is offline |
| Setup network has no password | Someone nearby could read the WiFi password while it is entered |
| Flash is not encrypted | WiFi and broker passwords can be read from the chip |

Behaviour to know about:

- The load is on the NC contact to save power: the coil only draws current while the load is off. So the load is on while the chip resets or the device has no supply of its own. The firmware then starts with the relay off.
