# NextIoT Control

[![CI](https://github.com/nextlabs-iot/nextiot-arduino-control/actions/workflows/ci.yml/badge.svg)](https://github.com/nextlabs-iot/nextiot-arduino-control/actions/workflows/ci.yml)
[![Release](https://img.shields.io/github/v/release/nextlabs-iot/nextiot-arduino-control?sort=semver)](https://github.com/nextlabs-iot/nextiot-arduino-control/releases)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

Dashboard switches, sliders and buttons for a NextIoT device: switches drive
pins, your own commands run your code, `set_config` stores settings, and every
command is answered. Needs **NextIoT Core**.

```cpp
#include <NextIoTCore.h>
#include <NextIoTControl.h>

NextIoTCore iot("https://iot.example.org/api/v1", "pump-001", "DEVICE-SECRET");
NextIoTControl control(iot);

float target = 21;

void setup() {
  iot.setWifi("my-wifi", "my-password");
  control.bindOutput("relay", 5);              // a switch on "relay" drives GPIO 5
  control.onCommand("set_target", [](NextIoTCommand& command) {
    target = command.asFloat();
    return true;
  }, "Sets the target temperature");
  iot.begin();
}

void loop() {
  iot.loop();
}
```

## Install

1. Arduino IDE: **Tools > Manage Libraries...**, search for **NextIoT** and
   install NextIoTCore and NextIoTControl. The Library Manager offers NextIoTCore along with any
   module that needs it.
2. Or download the zips, from **NextIoT > Libraries** or from each library's
   [releases](https://github.com/nextlabs-iot/nextiot-arduino-control/releases), and add each with
   **Sketch > Include Library > Add .ZIP Library...**
3. Boards: *esp32* by Espressif 3.x, *esp8266* 3.1, *Raspberry Pi
   Pico/RP2040/RP2350* by Earle F. Philhower 6.5 or newer (Pico W, Pico 2 W), or
   *Arduino UNO R4 Boards* 1.6 or newer (UNO R4 WiFi).

No library from anyone else is needed: JSON, MQTT and the Ed25519 check are
part of the NextIoT libraries; the rest comes with the board package.

Install either the modules or the all-in-one **NextIoT** library (NextIoT for Arduino), not both:
they share file names, and Arduino would pick one of the two copies.

## What it does

| Call | |
|---|---|
| `bindOutput(key, pin, activeLow = false, restoreOnBoot = false)` | A dashboard switch drives a pin |
| `onCommand(name, handler, description = nullptr)` | Your own command; the handler returns `true` or `fail(reason)` + `false` |
| `onReportState(fn)`, `reportState()` | What `report_state` sends |
| `config(key, fallback = "")`, `onConfig(fn)` | Settings from `set_config` |
| `setCommandPollInterval(seconds)` | HTTPS polling; 0 = never (MQTT brings commands at once) |
| `allowRemoteRestart(allow = true)` | Let `restart` restart the device |

`NextIoTCommand`: `id()`, `name()`, `value()` (the JSON value, a
`NextIoTJson`), `asBool()`, `asFloat()`, `asInt()`, `asString()`, `fail(reason)`.

Built-in commands: `report_state`, `set_config`, `restart`; with NextIoT OTA
also `check_update` and `set_ca`. Your handlers come first, then outputs, then
the built-ins. On start the device sends NextIoT the list of commands it
understands; the device page > Commands shows it.

## Examples

| Example | Shows |
|---|---|
| DashboardControls | Switches on pins, a slider and a button with your own code |
| RemoteConfig | Settings changed from the console |

The full guide (every option, the wire protocol, troubleshooting) is the README of **NextIoT for Arduino**, the all-in-one library; the calls are the same there.
