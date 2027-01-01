# MMWave Switch firmware

Firmware for a presence-controlled switch: an ESP32-WROOM-32 reads a Waveshare HMMD mmWave radar sensor, decides whether the room is occupied, and switches a relay. It reports its state and accepts commands over MQTT, and can send an alert when someone enters while it is armed. Detection keeps working without WiFi.

Built with [Zephyr RTOS](https://zephyrproject.org).

## Documentation

| Document | For |
|---|---|
| [docs/FIRMWARE.md](docs/FIRMWARE.md) | Developers of this firmware: code structure, detection logic, settings, known limits |
| [docs/INTEGRATION.md](docs/INTEGRATION.md) | Developers who connect to the device over MQTT: topics, messages, commands, and how to build schedules and intrusion alerts |
| [docs/USER_GUIDE.md](docs/USER_GUIDE.md) | People who use the device |

## Hardware

| Function | ESP32 pin |
|---|---|
| Sensor TX | GPIO16 |
| Sensor RX | GPIO17 |
| Relay, high-level trigger, load on NC (pin low = load on) | GPIO25 |
| Touch button, disabled by default | GPIO26 |

## 1. Set up Zephyr

Skip this if you already have a Zephyr workspace. These steps are for Ubuntu.

First install the system packages from Zephyr's [Getting Started Guide](https://docs.zephyrproject.org/latest/develop/getting_started/index.html). Then:

```bash
python3 -m venv ~/zephyrproject/.venv
source ~/zephyrproject/.venv/bin/activate
pip install west
west init ~/zephyrproject
cd ~/zephyrproject

# The Zephyr version this firmware is developed with
git -C zephyr checkout e35b686be50a224e381fd35174be9fcb1a4ddd37

west update
west packages pip --install
west blobs fetch hal_espressif

cd zephyr
west sdk install --version 1.0.1 -t xtensa-espressif_esp32_zephyr-elf
```

`west blobs fetch` downloads Espressif's WiFi libraries and asks you to accept their licence.

## 2. Get this repository

Clone it into the `apps` folder of the workspace:

```bash
mkdir -p ~/zephyrproject/apps
cd ~/zephyrproject/apps
git clone https://github.com/fruitless-panda/mmwave_switch_firmware.git
```

## 3. Configure

All settings are in [src/app_config.h](src/app_config.h). Before the first build, check these:

| Setting | Meaning |
|---|---|
| `MQTT_TLS` | `1` for an encrypted connection. `0` only for tests on your own network |
| `MQTT_HOST` | Address of your MQTT broker |
| `MQTT_PASSWORD` | Password for the broker. The username is the device ID. Empty connects without a login |
| `WIFI_COUNTRY` | Country where the device is used, for example `IN` |

With TLS, `certs/ca.pem` must be the CA certificate of your broker. It contains the Let's Encrypt root certificate.

**Do not commit real passwords or private keys.**

## 4. Build

In every new terminal:

```bash
cd ~/zephyrproject
source .venv/bin/activate
export ZEPHYR_BASE=$PWD/zephyr
```

Build:

```bash
west build -p -b esp32_devkitc/esp32/procpu apps/mmwave_switch_firmware -d apps/mmwave_switch_firmware/build
```

The result is `apps/mmwave_switch_firmware/build/zephyr/zephyr.bin`.

## 5. Flash

The custom board has no automatic reset, so start download mode by hand: hold GPIO0 low, pulse EN, then run:

```bash
esptool --chip esp32 --port /dev/ttyUSB0 --baud 115200 --before no-reset --after no-reset \
  write-flash --flash-mode dio --flash-freq 40m --flash-size 4MB \
  0x1000 apps/mmwave_switch_firmware/build/zephyr/zephyr.bin
```

Release GPIO0 and reset the board. Saved WiFi details, calibration and settings are kept.

If the port cannot be opened, close the serial monitor and check that your user is in the `dialout` group.

## 6. Monitor

```bash
python -m serial.tools.miniterm /dev/ttyUSB0 115200
```

Quit with Ctrl+]. Two lines about an "unsupported" chip revision are expected on boards with chip revision 1.1.

The line `Device ID ...` shows the ID that the device uses on the broker, also without WiFi.

On the first start, join the WiFi network `MMWave_Switch` and open `http://192.168.4.1` to enter your WiFi details.

## Tests

They run on a Linux PC, without a board:

```bash
west build -p -b native_sim/native/64 apps/mmwave_switch_firmware/tests -d /tmp/test-app
(cd /tmp && /tmp/test-app/zephyr/zephyr.exe)

west build -p -b native_sim/native/64 apps/mmwave_switch_firmware/tests/wifi -d /tmp/test-wifi
(cd /tmp && /tmp/test-wifi/zephyr/zephyr.exe)
```

Each run must end with `PROJECT EXECUTION SUCCESSFUL`.

## Before selling a product

TLS must be on, each device needs its own password, and remote updates are still missing. See [Known limits](docs/FIRMWARE.md#15-known-limits).
