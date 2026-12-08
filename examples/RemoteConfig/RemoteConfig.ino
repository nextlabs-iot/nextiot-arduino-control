// NextIoT: change a device's settings from the console, no new firmware.
//
// On the device page > Commands, send:
//   name  set_config
//   value {"interval_s": 10, "threshold": 30.5, "label": "Tank B"}
//
// The values are saved on the device (they survive restarts and updates) and
// config() reads them, with the fallback until one is set.

#include <NextIoTCore.h>
#include <NextIoTControl.h>

NextIoTCore iot("https://iot.example.org/api/v1", "your-device-id", "your-device-secret");
NextIoTControl control(iot);

unsigned long intervalMs = 30000;
float threshold = 25.0;
unsigned long lastSent = 0;


void loadSettings() {
  intervalMs = control.config("interval_s", "30").toInt() * 1000UL;
  if (intervalMs < 5000) intervalMs = 5000;
  threshold = control.config("threshold", "25").toFloat();
}


void setup() {
  Serial.begin(115200);
  iot.setWifi("your-wifi", "your-wifi-password");
  control.allowRemoteRestart();   // the "restart" command works too
  // Called once per changed key, right after it is saved.
  control.onConfig([](const String& key, const String& value) {
    Serial.println("Setting " + key + " = " + value);
    loadSettings();
  });
  if (!iot.begin()) Serial.println(iot.lastError());
  loadSettings();
}


void loop() {
  iot.loop();

  if (millis() - lastSent >= intervalMs) {
    lastSent = millis();
    const float value = analogRead(A0) / 100.0;
    iot.add("value", value);
    iot.add("alarm", value > threshold);
    iot.send();
  }
}
