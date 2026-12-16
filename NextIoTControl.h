#pragma once

// NextIoT Control: dashboard switches, your own commands, and settings from
// the console. Needs NextIoT Core.
//
//   #include <NextIoTCore.h>
//   #include <NextIoTControl.h>
//
//   NextIoTCore iot("https://iot.example.org/api/v1", "pump-001", "DEVICE_SECRET");
//   NextIoTControl control(iot);
//
//   void setup() {
//     iot.setWifi("my-wifi", "my-password");
//     control.bindOutput("pump", 5);           // a dashboard switch drives pin 5
//     control.onCommand("blink", [](NextIoTCommand& c) { return true; });
//     iot.begin();
//   }
//
// Commands arrive by asking NextIoT every few seconds over HTTPS, or at once
// over MQTT when NextIoT MQTT is used. Every command is answered (done or
// why not), and the console's Commands tab lists what this device understands.

#include "NextIoTCore.h"


class NextIoTControl : public NextIoTModule {
 public:
  explicit NextIoTControl(NextIoTCore& iot);

  // A dashboard switch on `key` drives `pin`: commands "set_<key>" and
  // "<key>" turn it on/off ("toggle" too), and the new state is reported back
  // as `key`. `restoreOnBoot` sets the last state again after a restart.
  void bindOutput(const char* key, uint8_t pin, bool activeLow = false, bool restoreOnBoot = false);
  // Anything else: run `handler` for commands named `name`. The description
  // is shown in the console's Commands tab.
  void onCommand(const char* name, NextIoTCommandHandler handler, const char* description = nullptr);
  // "report_state" (a dashboard's refresh) reports the bound outputs; add
  // your own readings here with iot.add().
  void onReportState(NextIoTStateReporter reporter) { stateReporter_ = reporter; }
  // How often to ask for commands over HTTPS (default 5 s; 0 = never). Not
  // used while MQTT delivers them.
  void setCommandPollInterval(uint32_t seconds) { commandPollMs_ = seconds * 1000UL; }
  // Let the "restart" command restart the device (off by default).
  void allowRemoteRestart(bool allow = true) { remoteRestart_ = allow; }
  // Let the "set_wifi" command ({"ssid": "...", "password": "..."}) move the
  // device to another network (off by default). The device restarts on it
  // and, if it cannot join it within 90 s, goes back to the one it had.
  void allowRemoteWifi(bool allow = true) { remoteWifi_ = allow; }

  // The "set_config" command stores {key: value} on the device. Read them
  // here (they survive restarts and updates) and hear about changes.
  String config(const char* key, const char* fallback = "") const;
  void onConfig(NextIoTConfigHandler handler) { configHandler_ = handler; }

  // Report the bound outputs (and onReportState's readings) now.
  void reportState();

  bool begin() override;
  void online() override;
  bool deliver(const String& json) override;
  bool command(NextIoTCommand& command, bool& ok) override;
  void describe(NextIoTJsonWriter& commands) override;

 private:
  struct Output {
    String key;
    uint8_t pin;
    bool activeLow;
    bool restore;
    bool state;
  };
  struct Handler {
    String name;
    NextIoTCommandHandler handler;
    String description;
  };
  struct Result { String id; bool ok; String message; };

  NextIoTCore& iot_;
  std::vector<Output> outputs_;
  std::vector<Handler> handlers_;
  std::vector<Result> seen_;
  std::vector<Result> pendingAcks_;
  std::vector<String> inbox_;
  NextIoTStateReporter stateReporter_;
  NextIoTConfigHandler configHandler_;
  uint32_t commandPollMs_ = 5000, lastPoll_ = 0;
  uint32_t lastCatalogAttempt_ = 0, lastAckRetry_ = 0;
  bool catalogSent_ = false;
  bool statesReported_ = false;
  bool remoteRestart_ = false;
  bool remoteWifi_ = false;

  void poll();
  void run(const String& json);
  void acknowledge(const String& id, bool ok, const String& message);
  void retryAcks();
  bool sendCatalog();
  bool handleOutputs(NextIoTCommand& command, bool& ok);
  void setOutput(Output& output, bool on, bool report);
  void applyConfig(const NextIoTJson& values);
};
