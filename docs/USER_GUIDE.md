# MMWave Switch user guide

The MMWave Switch turns a light or appliance on when someone enters the room, and off when the room is empty. It uses a radar sensor, so it also works in the dark and can notice people who are sitting still.

It has **no camera and no microphone**.

This guide says "light" for whatever is connected to your switch.

## What you need

- WiFi on **2.4 GHz**. The device cannot use 5 GHz WiFi.
- Your WiFi name and password.
- A phone or laptop, for the first setup only.

## First setup

1. **Turn on the device.** Its own WiFi network, `MMWave_Switch`, appears within about 30 seconds.
2. **Join `MMWave_Switch`** in the WiFi settings of your phone. It needs no password. If your phone warns that there is no internet, choose to stay connected.
3. **Open `http://192.168.4.1`** in your browser. Type it exactly, with `http://`.
4. **Enter your WiFi name (in the field "SSID") and password**, then tap **Connect**. Capital and small letters matter. Wait up to 40 seconds.
5. **Wait for "Connected successfully. Rebooting..."** The device restarts and `MMWave_Switch` disappears. Your phone can go back to your normal WiFi.

If you see "Connection Failed", tap **Try Again** and check the name and password. If the page stops responding, join `MMWave_Switch` again and reload it. If `MMWave_Switch` has disappeared, the setup worked.

`MMWave_Switch` is an open network. Finish the setup soon after turning on the device.

## Calibration

The device needs to know what your room looks like when it is empty. This is called calibration. It takes 5 seconds.

**The room must be empty.** If someone is in the room during calibration, the device may not notice people properly afterwards.

- The device calibrates by itself the first time it is turned on. You are probably still in the room then, so **have it calibrated again** after the setup.
- Also calibrate after moving the device or large furniture, and when the light behaves strangely.

There is no calibration button. Calibration is started remotely, through the system your device is connected to. Agree on a moment when the room is empty.

The result is kept when the power goes off.

## Everyday use

### Automatic mode

This is the normal mode.

| What happens | What the device does |
|---|---|
| Someone walks in | Turns the light on |
| Someone sits or stands still | Keeps the light on, as long as it can sense them |
| Everyone leaves | Turns the light off after a short wait, normally 3 seconds |

- The light only comes on when someone **moves**. After a restart, move a little if you are already sitting in the room.
- If someone is very still or far away, the light can go off while they are in the room. Moving turns it on again. A longer wait helps, see [Adjusting the device](#adjusting-the-device).
- Moving things such as fans, curtains and pets can also turn the light on. Point the device away from them if you can.

### Manual mode

When the light is switched remotely, the device changes to manual mode. The light then stays on or off, **whoever enters or leaves**. The device still notices people and reports it.

The device stays in manual mode until someone selects automatic mode again, or until it restarts. In automatic mode the light then goes off if the room is empty, and on if someone is there.

### Schedules

You can have the light switched at fixed times, for example on at 18:00. Schedules are set up in the system your device is connected to.

- A schedule needs WiFi and internet at that moment. If the device was offline, the system catches up when it is back.
- While the light is on or off by schedule, it does not react to people, as in manual mode. Choose whether automatic mode should return at the end.

### Intrusion alert

Use this when nobody should be in the room. The light stays off, and you get an alert through your system when someone enters.

1. Have the room calibrated while it is empty, if you have not done so yet. Ask for a waiting time of 30 to 60 seconds.
2. Switch on the intrusion alert.
3. Leave the room. The device starts guarding when the room is empty.
4. Switch it off in your system when you come back, before you enter if possible.

- You get one alert each time someone enters.
- The touch button and remote switching still work for the light, but do **not** switch off the alert.
- After a power cut the device guards again by itself. If you are in the room then, you get an alert.
- Without WiFi or internet the alert arrives later, when the connection is back.
- Pets, fans and moving curtains can cause false alerts.

This is a helpful warning, **not a replacement for an alarm system**. Without power the device cannot warn you.

## Adjusting the device

These settings can be changed remotely. They are kept when the power goes off.

| Setting | What it does |
|---|---|
| Waiting time | How long the light stays on after the last person leaves: 1 second to 1 hour |
| Movement sensitivity | How much movement turns the light on |
| Stillness sensitivity | How easily the device notices people who are sitting still |

If the light goes off while you are in the room, ask for a longer waiting time first, for example 30 or 60 seconds.

## When the WiFi or power fails

**WiFi fails while the device is running:** the light keeps working as before, but it cannot be controlled remotely. The device reconnects by itself, usually within a minute or two after the WiFi is back.

**Power returns after a failure:** the light starts **off** and in automatic mode. It comes on when someone moves. If the intrusion alert was on, it is on again and the light stays off. WiFi details, calibration and settings are kept.

**Power returns but the WiFi is not there yet:** the light works normally. `MMWave_Switch` appears for a while. You do not need to do anything. The device keeps trying your WiFi and restarts once it is connected. The light can go off for a moment then.

**The sensor fails:** in automatic mode the light turns off after the waiting time and no longer reacts to people. It can still be switched remotely.

## Changing to another WiFi

**If the device is online and the new WiFi is already working:** have the new WiFi name and password sent to it remotely. If they do not work, the device goes back to the old WiFi.

**If the device is online and the new WiFi is not ready yet:** have its WiFi details erased remotely while you are near it. `MMWave_Switch` appears within about 30 seconds. Then follow [First setup](#first-setup) from step 2.

**If the device is offline:** it opens its setup network when it cannot find the WiFi it knows.

1. Turn off the old WiFi, or take the device out of its range.
2. Turn the device off and on again.
3. Wait about 30 seconds for `MMWave_Switch`, then follow [First setup](#first-setup) from step 2.

If you only change the password on your router, start at step 2.

Your calibration and settings are kept in all cases.

## Giving the device to someone else

Have it reset to factory settings remotely while it is still online. This erases the WiFi details, calibration and settings. The new owner then starts with [First setup](#first-setup).

## Problems and solutions

| Problem | What to do |
|---|---|
| `MMWave_Switch` does not appear | Turn the device off and on, wait 30 seconds and stay close to it. It does not appear when the device is already connected to your WiFi |
| `http://192.168.4.1` does not open | Check that your phone is still on `MMWave_Switch`. Turn off mobile data and try again |
| "Connection Failed" | Check the WiFi name and password. Make sure the WiFi is 2.4 GHz. Move the device closer to the router |
| The password is right, but it still does not connect | Set your router to channel 1, 6 or 11 |
| The light does not react to people | The device may be in manual mode, or the intrusion alert is on. Ask for automatic mode, or turn the device off and on |
| The light goes off while someone is there | Ask for a longer waiting time, then for a new calibration |
| The light comes on in an empty room | Look for fans, curtains or pets. Then ask for a new calibration |
| The light never goes off | It may be in manual mode. If not, turn the device off and on, then ask for a new calibration with the room empty |
| False intrusion alerts | Look for pets, fans or curtains. Ask for a longer waiting time, then for a new calibration |
| Remote control does not work | Check your WiFi and internet. Then turn the device off and on |
| Device is online but behaves strangely | Have it restarted remotely. The light turns off and automatic mode returns |
| Nothing helps | Turn the device off for 10 seconds and on again. If that does not help, contact support |

## Your privacy

The device senses movement with radar. It cannot take pictures, record sound or recognise who is in the room.

It sends the following over your WiFi to the system it is connected to:

- whether the room is empty, or someone is moving or still
- whether the light is on, and in which mode
- an alert when someone enters while the intrusion alert is on
- technical details, such as WiFi signal strength, software version and its address on your network

Your WiFi password is stored on the device, and the device does not send it to that system. If you have a new WiFi set up remotely, you enter its password in that system.
