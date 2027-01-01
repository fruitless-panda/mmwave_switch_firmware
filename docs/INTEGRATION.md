# MMWave Switch integration guide

This guide describes how the MMWave Switch behaves over MQTT and what it needs from the broker. You do not need the firmware source code.

Applies to firmware **1.5.0** and API version **1**.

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
10. [Automations: schedules and intrusion detection](#10-automations-schedules-and-intrusion-detection)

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
| Guard the room, see [section 10.4](#104-intrusion-detection) | `{"id":"11","action":"set_mode","params":{"mode":"armed"}}` | `done` |
| Change detection settings | `{"id":"5","action":"set_config","params":{"moving_threshold":200,"stationary_threshold":30,"absence_timeout_s":3}}` | `done` |
| Calibrate the empty room | `{"id":"6","action":"calibrate"}` | `accepted`, then `done` after about 5 seconds |
| Erase the WiFi details | `{"id":"7","action":"reset_wifi"}` | `done`, then the device goes offline |
| Move to another WiFi | `{"id":"8","action":"set_wifi","params":{"ssid":"NAME","password":"PASSWORD"}}` | `accepted`, then `done` once it is back online |
| Restart | `{"id":"9","action":"restart"}` | `done`, then the device restarts |
| Erase everything | `{"id":"10","action":"factory_reset"}` | `done`, then the device goes offline |

## 2. Connection

The device is an MQTT client. It connects to one broker, and any system that has access to that broker can receive its messages and send it commands.

### What the broker must support

- MQTT 3.1.1, QoS 1, retained messages and last will.
- TLS 1.2 with `ECDHE-RSA-AES128-GCM-SHA256` or `ECDHE-ECDSA-AES128-GCM-SHA256`.
- A certificate issued for the broker's domain name, with a chain smaller than 8 KB. RSA, P-256 and P-384 keys work.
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

> **Security:** firmware 1.5.0 uses the same password in every device. Anyone who extracts it from one device can log in as any other. Each device needs its own password before products are sold.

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
| `alert` | From the device | No | When somebody enters while the device is armed |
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
{"firmware_version": "1.5.0", "hardware": "esp32-r1", "ip_address": "192.168.1.105", "reset_reason": "power_on"}
```

| Field | Values |
|---|---|
| `firmware_version` | Version of the firmware |
| `hardware` | Board type |
| `ip_address` | Address on the local network, for support |
| `reset_reason` | Why the device last started: `power_on`, `software`, `watchdog`, `brownout` or `unknown`. `software` is a restart by command, or after a fault in the firmware |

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
| `activity` | Integer | Strength of the radar signal above the empty room, 0 to 65535 |
| `relay` | Boolean | `true` when the relay is on |
| `relay_mode` | String | `auto`: presence controls the relay. `manual`: only commands or the touch button do. `armed`: like `manual`, and the device sends an `alert` when somebody enters |
| `calibration` | String | `none`, `running` or `ok` |
| `sensor_ok` | Boolean | `false` when the radar sensor has sent no valid data for 2 seconds |
| `wifi_rssi` | Integer | WiFi signal in dBm. Below about -75 is weak |
| `uptime_s` | Integer | Seconds since the device started |

- A new `state` is sent when `presence`, `relay`, `relay_mode`, `calibration` or `sensor_ok` changes, at most once per second. Changes to the other fields alone do not trigger a message.
- `presence` and `activity` are reported in every mode. Only in `auto` mode do they switch the relay.
- `presence` is `unknown` without a calibration and when the sensor is faulty. It does not mean that the room is empty.
- If the sensor fails in `auto` mode, the relay switches off once nobody has been detected for `absence_timeout_s`. In the other modes it does not change.
- After a restart the relay is off, and the device is in `armed` mode if it was armed before, otherwise in `auto` mode. It does not remember `manual` mode or the relay position.

### 4.5 `alert`

```json
{"id": "9f31c07a", "type": "intrusion", "age_s": 0}
```

Sent when somebody enters the room while the device is armed. See [section 10.4](#104-intrusion-detection).

| Field | Values |
|---|---|
| `id` | Different for each alert, 8 characters. A repeated alert has the same `id` |
| `type` | `intrusion`. Other types may follow, so ignore types you do not know |
| `age_s` | How many seconds ago it happened. 0 normally, more if the device was offline. If the device restarted in between, it only counts from the restart |

- The device sends an alert again after reconnecting, until the broker has confirmed it. It may therefore arrive twice.
- While offline, it keeps up to 8 alerts. Over a restart it keeps the newest one.
- The message is not retained. If your backend is not connected, the broker only keeps it for a persistent session.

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

Switches the relay and changes to manual mode. Send `set_mode` with `auto` to give control back to presence detection. An armed device stays armed, and only the relay changes.

### 5.2 `set_mode`

`params`: `{"mode": "auto"}`, `{"mode": "manual"}` or `{"mode": "armed"}`

- `auto`: the relay follows presence at once. It switches off if the room is empty and on if it is occupied. If `presence` is `unknown`, the relay keeps its position at first.
- `manual`: the relay keeps its position until a command or the touch button changes it. The device still detects people and reports `presence`.
- `armed`: the relay switches off and does not react to people. When somebody enters, the device sends an [`alert`](#45-alert). The mode is kept after a restart. Arming fails with `sensor_fault`, `not_calibrated` or `busy` if the device cannot detect people. Sending `armed` again changes nothing.

Only this command leaves `armed` mode. The details are in [section 10.4](#104-intrusion-detection).

### 5.3 `set_config`

`params`: one or more of `moving_threshold`, `stationary_threshold` and `absence_timeout_s`. Values that you leave out do not change.

```json
{"id": "c-41d0aa", "action": "set_config", "params": {"absence_timeout_s": 60}}
```

The new values apply immediately and are kept after a restart. The device answers `done` and publishes `config`. If any value is not allowed, nothing changes and the error is `invalid`. See [section 6](#6-detection-settings).

### 5.4 `calibrate`

No `params`. The device measures the empty room for 5 seconds and saves the result. **Nobody may be in the room**, and presence detection pauses meanwhile. It answers `accepted`, then `done`. An armed device refuses with `armed`.

Calibrate after installing or moving the device, or after moving large furniture.

### 5.5 `reset_wifi`

No `params`. The device erases its WiFi name and password, answers `done`, goes offline and opens its setup network `MMWave_Switch`. Calibration and detection settings are kept.

> **The device cannot be reached over MQTT afterwards**, until someone near it enters new WiFi details. See [section 8](#8-setting-up-a-device). Send this command only when someone is there to do that.

### 5.6 `set_wifi`

`params`: `{"ssid": "Office", "password": "secret-password"}`

Moves the device to another WiFi without a visit. The new WiFi must already be working, 2.4 GHz, and WPA2 or open.

1. The device answers `accepted` and goes offline.
2. It joins the new WiFi and connects to the broker through it.
3. If that works, it saves the new details, comes back online and answers `done`.
4. If not, it returns to the old WiFi and answers `failed`. Nothing is saved.

The final answer normally follows within a minute, but can take a few minutes. If the old WiFi is gone as well, no answer follows until it is back.

- `ssid` is 1 to 32 bytes. `password` is 8 to 64 characters, or `""` for an open network. Both are required.
- Send special characters as plain UTF-8. Of the JSON escapes, only `\"`, `\\` and `\/` are accepted. In Python, use `json.dumps(..., ensure_ascii=False)`.

> **Security:** everyone who can read the device's `command` topic sees the WiFi password. Send this command only over TLS, and never retained.

### 5.7 `restart`

No `params`. The device answers `done` and restarts. It is normally back within a minute. Afterwards the relay is off, and the device is in `auto` mode, or still armed.

### 5.8 `factory_reset`

No `params`. The device erases its WiFi details, calibration, detection settings and armed mode, answers `done`, and restarts with its setup network `MMWave_Switch` open. Use it when a device changes owner.

> **The device cannot be reached over MQTT afterwards**, as with `reset_wifi`. It also calibrates as soon as it starts, so send `calibrate` again once the room is empty.

If it answers `save_failed`, the calibration or settings may already be erased, which takes effect at the next restart. Send the command again with a new `id`.

### 5.9 Answers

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
| `busy` | A calibration or a change of WiFi is already running |
| `sensor_fault` | Calibrating and arming need a working radar sensor |
| `not_calibrated` | Arming needs a calibration |
| `armed` | Not possible while armed. Disarm first |
| `save_failed` | The device could not write to its memory. After `set_config`, `set_mode` and `set_wifi`, the old values stay in use |
| `wifi_failed` | After `set_wifi`: the new WiFi could not be joined. Wrong name or password, out of range, or 5 GHz only |
| `broker_unreachable` | After `set_wifi`: the new WiFi works, but the broker cannot be reached through it |

There is **no answer** when a command is not valid JSON, has no usable `id`, is longer than 512 bytes or is a retained copy from before the device connected.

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

- **Answer time:** the device normally answers a command within a second. The second answer to `calibrate` follows about 5 seconds later, the one to `set_wifi` normally within a minute.
- **Offline devices miss commands.** The device uses a clean session, so commands sent while it is offline are not delivered later.
- **Never publish commands as retained.** A device that is connected carries the command out once, because the broker does not mark it as retained then. The stored copy is ignored, otherwise it would run again on every reconnect.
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
| `presence` stays `unknown` | `calibration` must be `ok` and `sensor_ok` must be `true` |
| Relay does not follow presence | `relay_mode` is `manual` or `armed`. Send `set_mode` with `auto` |
| No `alert` although somebody is there | Is `relay_mode` `armed`? Has `presence` been `empty` since arming or since the last alert? Are you subscribed to `alert`? |
| Alerts in an empty room | Fans, curtains, pets. Calibrate again, then raise `moving_threshold` |
| Device keeps going offline | Look at `wifi_rssi`, `uptime_s` and `reset_reason`. Two clients with the same client ID also disconnect each other |

## 10. Automations: schedules and intrusion detection

The device detects, reports and obeys. It has **no clock and no schedules**, so your backend decides when something happens. This section describes what the backend must do so that it works reliably.

### 10.1 Who does what

| Task | Device | Backend |
|---|---|---|
| Detect people and report it | Yes | |
| Switch the light in `auto` mode | Yes | |
| Stay armed after a power cut | Yes | |
| Raise an alert, and repeat it until the broker has it | Yes | |
| Keep schedules and time zones, send commands on time | | Yes |
| Remember what each device should be doing | | Yes |
| Notify the user, entry and exit delays | | Yes |
| Notice that an armed device is offline or blind | | Yes |

### 10.2 Rules for every command

1. **Subscribe first.** Listen to `status`, `state`, `result` and `alert` of a device before you send it commands. Use QoS 1. Use a persistent session (fixed client ID, clean session off), so that the broker keeps alerts for you while your backend restarts.
2. **Wait for the answer.** A command has only worked when `result` says `done`. That the broker accepted your message does not mean that the device has it.
3. **No answer within 10 seconds:** send the command again with the **same** `id`. If the device already carried it out, it only repeats its answer. Give up after 3 attempts and treat the device as offline. `set_wifi` needs several minutes instead.
4. **`failed`:** do not repeat blindly. Look at `error`, and use a **new** `id` for the next attempt, because a known `id` only gets its old answer.
5. **Do not send commands to offline devices.** They are lost. Save what the device should be doing, and send it when the device is back.

**Desired state.** Store for each device the mode it should be in, and in `manual` mode also the relay position. When `status` becomes `{"online": true}`, wait for the next `state` that is not retained and compare:

| Desired | If `state` differs, send |
|---|---|
| Automatic | `set_mode` with `auto` |
| Light on or off | `set_relay` |
| Armed | `set_mode` with `armed` |

This matters most after a power cut, because the device then starts in `auto` mode with the relay off. Only `armed` is remembered.

**Changes by hand.** If `relay` or `relay_mode` changes without a command from you, somebody used the touch button. Take the new position as the desired state, or the next comparison would undo it.

**Order of importance.** When several rules apply: armed, then what the user did last, then the schedule, then automatic. An action by the user normally lasts until the next scheduled event.

### 10.3 Schedules

At the scheduled time, send:

| Scheduled event | Command |
|---|---|
| Light on | `{"id":"s-1","action":"set_relay","params":{"on":true}}` |
| Light off, and stay off | `{"id":"s-2","action":"set_relay","params":{"on":false}}` |
| Back to automatic | `{"id":"s-3","action":"set_mode","params":{"mode":"auto"}}` |

Example, on from 18:00 to 23:00 and automatic for the rest of the day:

1. 18:00: send `set_relay` on. The device changes to `manual` mode, so the light stays on even if the room is empty.
2. 23:00: send `set_mode` with `auto`. The light goes off if the room is empty, and stays on while somebody is there.

What to take care of:

- **After "light off" the device stays in `manual` mode** and does not react to people. Ask the user what should happen at the end: off, or back to automatic.
- **Missed events.** If the device was offline, do not replay every event. Work out what should apply **now**, and send only that.
- **Never send `set_mode` from a schedule while the device is armed.** It would disarm it. Skip the event, and apply the current schedule after disarming. `set_relay` is safe: the light switches, and the device stays armed.
- **Time zone.** Store one for each user or site.
- **No internet, no schedule.** Presence detection in `auto` mode keeps working.

### 10.4 Intrusion detection

While armed, the light is off and does not react to people. When somebody enters, the device publishes an [`alert`](#45-alert).

**Before first use,** calibrate the empty room, and raise `absence_timeout_s` to 30 or 60. With the default of 3 seconds, somebody who sits still can count as gone, and raises an alert with the next movement.

**Arming**

1. Check that `status` is online, `sensor_ok` is `true` and `calibration` is `ok`.
2. Send `{"id":"i-1","action":"set_mode","params":{"mode":"armed"}}`.
3. Show "armed" only after `done`. If it says `failed`, tell the user why:

| `error` | Meaning |
|---|---|
| `sensor_fault` | The sensor does not work, the device cannot guard the room |
| `not_calibrated` | Send `calibrate` with the room empty, then arm again |
| `busy` | A calibration is running. Try again after 5 seconds |
| `save_failed` | The mode did not change. Try again |

The user may still be in the room. The device starts guarding once `presence` has become `empty`, so you need no exit delay. If `presence` is not `empty` after a few minutes, tell the user that the room is still occupied.

**When an alert arrives**

1. Ignore it if you already had this `id`.
2. If you offer an entry delay, wait for example 30 seconds for the user to disarm.
3. Notify the user. Use `age_s` to show when it happened: time of arrival minus `age_s`.
4. If you like, switch the light on with `set_relay`. The device stays armed.

The device sends **one alert for each entry**. It is ready for the next one once the room has been empty. To follow what happens meanwhile, watch `presence` in `state`. Do not use `state` instead of `alert`: it is not repeated after a connection loss, and old values are retained.

**Disarming:** send `set_mode` with `auto` or `manual`, and wait for `done`. Nothing else disarms the device: not `set_relay`, the touch button, a power cut, `restart`, `set_wifi` or `reset_wifi`. Only `factory_reset` does too.

**While a device is armed, warn the user when:**

| You see | Meaning |
|---|---|
| `status` is `{"online": false}` | No power or no internet. It can take 45 seconds to show. The device still guards if it has power, and sends its alerts later |
| `sensor_ok` is `false` or `presence` is `unknown` | The device cannot see the room |
| `relay_mode` is not `armed` | Disarmed, by you or by another system |
| `uptime_s` is smaller than before | The device restarted. It is armed again, but was blind for some seconds |

**After a restart** the device guards at once and does not wait for an empty room, because somebody may have cut the power to get in. If people are in the room legitimately then, they raise an alert.

**Limits:** fans, curtains and pets can raise alerts. Calibrate again, or raise `moving_threshold`. The device is a presence switch and not a certified alarm system: somebody who cuts power and internet also stops the alerts, and only your offline warning is left.

### 10.5 Checklist for the backend

- [ ] Subscribed to `status`, `state`, `result` and `alert` with a persistent session
- [ ] Retained messages are not treated as new events
- [ ] Every command waits for `result`, with a timeout and a limited number of attempts
- [ ] The desired state is stored for each device and compared after every reconnect
- [ ] Missed schedule events are reduced to the one that applies now
- [ ] Schedules never send `set_mode` to an armed device
- [ ] Alerts are recognised by `id`, so that the user is notified once
- [ ] The user is warned when an armed device is offline or `sensor_ok` is `false`
- [ ] Tested: power cut while armed, internet loss during an alert, arming with somebody in the room
