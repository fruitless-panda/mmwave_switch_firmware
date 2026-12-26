# MMWave Switch integration guide

This guide describes how the MMWave Switch behaves over MQTT and what it needs from the broker. You do not need the firmware source code.

Applies to firmware **1.3.0** and API version **1**.

The device detects people in a room with a radar sensor and switches a relay. It reports what it sees over MQTT and accepts commands over MQTT. It has no HTTP interface, apart from the WiFi setup page.

## Contents

1. [Quick start](#1-quick-start)
2. [Connection](#2-connection)
3. [Topics](#3-topics)
4. [Messages from the device](#4-messages-from-the-device)
5. [Commands](#5-commands)
6. [Detection settings](#6-detection-settings)
7. [Delivery behaviour](#7-delivery-behaviour)
8. [Setting up a device](#8-setting-up-a-device)
9. [Troubleshooting](#9-troubleshooting)

## 1. Quick start

You need the broker address, a login, and the device ID. The examples use `mosquitto_pub` and `mosquitto_sub` from the package `mosquitto-clients`.

```bash
BROKER="-h mqtt.example.com -p 8883 --cafile ca.pem -u USER -P PASSWORD"
DEVICE_ID=STD-BLARExSENSE-A1B2C3D4E5F6
```

For a test broker without encryption or login, use `BROKER="-h 192.168.1.50 -p 1883"`.

Watch everything all devices send:

```bash
mosquitto_sub $BROKER -q 1 -v -t 'v1/devices/#'
```

Turn the relay on:

```bash
mosquitto_pub $BROKER -q 1 -t "v1/devices/$DEVICE_ID/command" \
  -m '{"id":"test-1","action":"set_relay","params":{"on":true}}'
```

The device answers on `v1/devices/{device_id}/result`:

```json
{"id":"test-1","status":"done"}
```

Use a new `id` for every command. A repeated `id` is answered, but not carried out again.

### Command list

| What you want | Send | Final answer |
|---|---|---|
| Relay on | `{"id":"1","action":"set_relay","params":{"on":true}}` | `done` |
| Relay off | `{"id":"2","action":"set_relay","params":{"on":false}}` | `done` |
| Presence controls the relay | `{"id":"3","action":"set_mode","params":{"mode":"auto"}}` | `done` |
| Only commands control the relay | `{"id":"4","action":"set_mode","params":{"mode":"manual"}}` | `done` |
| Change detection settings | `{"id":"5","action":"set_config","params":{"moving_threshold":200,"stationary_threshold":30,"absence_timeout_s":3}}` | `done` |
| Calibrate the empty room | `{"id":"6","action":"calibrate"}` | `accepted`, then `done` after about 5 seconds |
| Erase the WiFi details | `{"id":"7","action":"reset_wifi"}` | `done`, then the device goes offline |

## 2. Connection

The device is an MQTT client. It connects to one broker, and any system that has access to that broker can receive its messages and send it commands.

### What the broker must support

- MQTT 3.1.1, QoS 1, retained messages and last will.
- TLS 1.2 with `ECDHE-RSA-AES128-GCM-SHA256` or `ECDHE-ECDSA-AES128-GCM-SHA256`.
- A certificate issued for the broker's domain name, with a chain smaller than 8 KB.
- Username and password login.

Mosquitto 2.0 is tested. Other brokers that meet these points should work.

### How the device connects

| Setting | Value |
|---|---|
| Port | 8883 with TLS, 1883 without. Without TLS is only for tests |
| Client ID | The device ID |
| Username | The device ID |
| Password | Set in the firmware when it is built |
| Clean session | Yes |
| Keep-alive | 30 seconds |
| Last will | `{"online": false}` on `status`, retained |

**Device ID:** `STD-BLARExSENSE-` followed by the 12 hex digits of the device's MAC address, in capitals. The ID is not secret, so never accept it as proof of identity.

**What the firmware team needs from you:**

| Item | Notes |
|---|---|
| Domain name and port of the broker | Must match the name in the certificate |
| Device password | See the warning below |
| CA certificate (public, PEM format) | The firmware already contains ISRG Root X1, used by Let's Encrypt. Never send the private key |

These values are built into the firmware. Changing them later means updating the firmware on every device, so choose a domain name you will keep.

> **Security:** firmware 1.3.0 uses the same password in every device. Anyone who extracts it from one device can log in as any other. Each device needs its own password before products are sold.

### Access rules

The device only uses topics under its own ID, so its login needs no other access. For Mosquitto:

```text
pattern readwrite v1/devices/%u/#
```

## 3. Topics

Every topic starts with `v1/devices/{device_id}/`.

| Topic | Direction | Retained | Sent |
|---|---|---|---|
| `status` | From the device | Yes | On connect, and by the broker when the device is lost |
| `info` | From the device | Yes | On every connect |
| `config` | From the device | Yes | On every connect, and after `set_config` |
| `state` | From the device | Yes | On change, and every 60 seconds |
| `result` | From the device | No | In answer to a command |
| `command` | To the device | **Never** | When you want something done |

Everything uses QoS 1. Payloads are UTF-8 JSON. Commands may be at most 512 bytes.

To receive all devices, subscribe to `v1/devices/+/status`, `v1/devices/+/state` and so on.

## 4. Messages from the device

Messages carry no time, because the device has no clock. New fields may be added at any time, so ignore fields you do not know.

### 4.1 `status`

```json
{"online": true}
```

When the device disappears, the broker publishes `{"online": false}`, normally within 45 seconds.

### 4.2 `info`

```json
{"firmware_version": "1.3.0", "hardware": "esp32-r1", "ip_address": "192.168.1.105", "reset_reason": "power_on"}
```

| Field | Values |
|---|---|
| `firmware_version` | Version of the firmware |
| `hardware` | Board type |
| `ip_address` | Address on the local network, for support |
| `reset_reason` | Why the device last started: `power_on`, `software`, `watchdog`, `brownout` or `unknown` |

### 4.3 `config`

```json
{"moving_threshold": 200, "stationary_threshold": 30, "absence_timeout_s": 3}
```

The detection settings in use. See [section 6](#6-detection-settings).

### 4.4 `state`

```json
{
  "presence": "moving",
  "activity": 245,
  "relay": true,
  "relay_mode": "auto",
  "calibration": "ok",
  "sensor_ok": true,
  "wifi_rssi": -62,
  "uptime_s": 3420
}
```

| Field | Type | Values |
|---|---|---|
| `presence` | String | `empty`, `stationary`, `moving` or `unknown` |
| `activity` | Integer | Strength of the radar signal above the empty room, 0 to 65535. Not updated in manual mode |
| `relay` | Boolean | `true` when the relay is on |
| `relay_mode` | String | `auto`: presence controls the relay. `manual`: only commands or the touch button do |
| `calibration` | String | `none`, `running` or `ok` |
| `sensor_ok` | Boolean | `false` when the radar sensor has sent no valid data for 2 seconds |
| `wifi_rssi` | Integer | WiFi signal in dBm. Below about -75 is weak |
| `uptime_s` | Integer | Seconds since the device started |

- A new `state` is sent when `presence`, `relay`, `relay_mode`, `calibration` or `sensor_ok` changes, at most once per second. Changes to the other fields alone do not trigger a message.
- `presence` is `unknown` in manual mode, without a calibration, and when the sensor is faulty. It does not mean that the room is empty.
- If the sensor fails in `auto` mode, the relay switches off once nobody has been detected for `absence_timeout_s`. In `manual` mode it does not change.
- After a restart the device is in `auto` mode with the relay off. It does not remember the earlier mode or relay position.

## 5. Commands

Publish to `v1/devices/{device_id}/command` with QoS 1, **not retained**.

```json
{"id": "c-7f3a91", "action": "set_relay", "params": {"on": true}}
```

| Field | Description |
|---|---|
| `id` | Different for each command. 1 to 36 characters: letters, digits, `-` and `_`. A UUID fits |
| `action` | See below |
| `params` | Depends on the action |

### 5.1 `set_relay`

`params`: `{"on": true}` or `{"on": false}`

Switches the relay and always changes to manual mode. Send `set_mode` with `auto` to give control back to presence detection.

### 5.2 `set_mode`

`params`: `{"mode": "auto"}` or `{"mode": "manual"}`

The relay keeps its position until something changes it. If you switch the relay on and then select `auto` in an empty room, the relay **stays on** until someone enters and leaves. To avoid that, send `set_relay` off first.

### 5.3 `set_config`

`params`: one or more of `moving_threshold`, `stationary_threshold` and `absence_timeout_s`. Values that you leave out do not change.

```json
{"id": "c-41d0aa", "action": "set_config", "params": {"absence_timeout_s": 60}}
```

The new values apply immediately and are kept after a restart. The device answers `done` and publishes `config`. If any value is not allowed, nothing changes and the error is `invalid`. See [section 6](#6-detection-settings).

### 5.4 `calibrate`

No `params`. The device measures the empty room for 5 seconds and saves the result. **Nobody may be in the room**, and presence detection pauses meanwhile. It answers `accepted`, then `done`.

Calibrate after installing or moving the device, or after moving large furniture.

### 5.5 `reset_wifi`

No `params`. The device erases its WiFi name and password, answers `done`, goes offline and opens its setup network `MMWave_Switch`. Calibration and detection settings are kept.

> **The device cannot be reached over MQTT afterwards**, until someone near it enters new WiFi details. See [section 8](#8-setting-up-a-device). Send this command only when someone is there to do that.

### 5.6 Answers

```json
{"id": "c-81bc02", "status": "failed", "error": "sensor_fault"}
```

| `status` | Meaning |
|---|---|
| `accepted` | Started. A second answer follows |
| `done` | Finished |
| `failed` | Not carried out, see `error` |

| `error` | Meaning |
|---|---|
| `invalid` | A parameter is missing, misspelled or not allowed |
| `unsupported` | This firmware version does not know the action |
| `busy` | A calibration is already running |
| `sensor_fault` | Calibration needs a working radar sensor |
| `save_failed` | The device could not write to its memory. After `set_config`, the old settings stay in use |

There is **no answer** when a command is not valid JSON, has no usable `id`, is longer than 512 bytes or was published as retained.

## 6. Detection settings

| Setting | Meaning | Allowed | Default |
|---|---|---|---|
| `moving_threshold` | `activity` at or above this value means `moving` | 1 to 65535 | 200 |
| `stationary_threshold` | `activity` at or above this value keeps an occupied room occupied, as `stationary` | 1 to `moving_threshold` | 30 |
| `absence_timeout_s` | How many seconds `activity` must stay below `stationary_threshold` before the room is `empty` | 1 to 3600 | 3 |

Only whole numbers are accepted, without quotes.

How they work together:

```text
  empty ------- activity >= moving_threshold --------------------> moving
  moving ------ activity between the two thresholds -------------> stationary
  moving or stationary -- below stationary_threshold
                          for longer than absence_timeout_s -----> empty
```

An empty room only becomes occupied through `moving_threshold`. A person who is already sitting still when the device starts is not detected until they move.

| Problem | Change |
|---|---|
| Relay switches off while someone sits still | Raise `absence_timeout_s`, for example to 30 or 60. If that is not enough, lower `stationary_threshold` |
| Relay switches on in an empty room | Calibrate first. Then raise `moving_threshold` |
| People entering are noticed too late | Lower `moving_threshold` |
| Room never becomes empty | Calibrate first. Then raise `stationary_threshold` |

To choose thresholds, compare `activity` with the room empty, with someone sitting still and with someone walking.

## 7. Delivery behaviour

- **Answer time:** the device normally answers a command within a second. The second answer to `calibrate` follows about 5 seconds later.
- **Offline devices miss commands.** The device uses a clean session, so commands sent while it is offline are not delivered later.
- **Retained commands are ignored.** Otherwise they would run again on every reconnect.
- **Repeated commands run once.** QoS 1 can deliver a message twice. The device remembers the last 8 IDs since it started and repeats the old answer.
- **Device messages can also arrive twice**, for the same reason.
- **Retained messages can be old.** On subscribing, the broker sends the last known `status`, `info`, `config` and `state`. While `status` is offline, the others are the last values before the connection was lost.
- **Reconnecting:** the device tries again after 1 second, then waits longer each time, up to about 70 seconds. After connecting it sends `status`, `info`, `config` and `state` again.

## 8. Setting up a device

1. Power the device. If it has no working WiFi, it opens the network `MMWave_Switch` after up to 20 seconds. This network has no password.
2. Join it with a phone or laptop and open `http://192.168.4.1`. The phone may warn that there is no internet. Stay connected.
3. Enter the WiFi name and password. The WiFi must be 2.4 GHz, WPA2 or open.
4. The device tests the details, saves them and restarts. `MMWave_Switch` disappears.
5. The device appears on the broker as `{"online": true}`.
6. Send `calibrate` with nobody in the room.

When WiFi is lost, the device reconnects by itself. Presence detection and the relay keep working without WiFi or broker. If WiFi is missing when the device starts, `MMWave_Switch` opens again, and the device still retries the saved WiFi every 30 seconds.

## 9. Troubleshooting

| Problem | Check |
|---|---|
| Device never appears on the broker | Is `MMWave_Switch` visible? Then it has no WiFi. Otherwise check the broker address, firewall, login and certificate |
| Device cannot find the WiFi | Is it 2.4 GHz? Try channel 1, 6 or 11 on the router |
| No answer to a command | Is the device online? Is the `id` valid and new? Is the message retained? Is the topic exact, including capitals? |
| `failed` with `invalid` | Numbers without quotes, `true` without quotes, spelling of the parameter |
| `presence` stays `unknown` | `relay_mode` must be `auto`, `calibration` must be `ok` and `sensor_ok` must be `true` |
| Relay does not follow presence | `relay_mode` is `manual`. Send `set_mode` with `auto` |
| Device keeps going offline | Look at `wifi_rssi`, `uptime_s` and `reset_reason`. Two clients with the same client ID also disconnect each other |
