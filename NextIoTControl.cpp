#include "NextIoTControl.h"
#include "NextIoTProtocol.h"

namespace {

const uint32_t kCatalogRetryMs = 60000;
const uint32_t kAckRetryMs = 5000;
const size_t kRememberedCommands = 16;
const size_t kInbox = 16;

// "o_<key>", at most 15 characters (an NVS key).
String outputKey(const String& key) { return (String("o_") + key).substring(0, 15); }

}  // namespace


NextIoTControl::NextIoTControl(NextIoTCore& iot) : iot_(iot) {
  iot_.attach(*this);
}


void NextIoTControl::bindOutput(const char* key, uint8_t pin, bool activeLow, bool restoreOnBoot) {
  if (!key || !key[0]) return;
  pinMode(pin, OUTPUT);
  digitalWrite(pin, activeLow ? HIGH : LOW);
  outputs_.push_back(Output{String(key), pin, activeLow, restoreOnBoot, false});
  // Bound after begin(): its last state is restored now.
  if (iot_.begun() && restoreOnBoot) {
    setOutput(outputs_.back(), NextIoTSettings::get(outputKey(key).c_str()) == "1", false);
  }
}


void NextIoTControl::onCommand(const char* name, NextIoTCommandHandler handler, const char* description) {
  if (!name || !name[0]) return;
  for (Handler& entry : handlers_) {
    if (entry.name == name) {  // the same name twice: the last one wins
      entry.handler = handler;
      entry.description = description ? description : "";
      catalogSent_ = false;
      return;
    }
  }
  handlers_.push_back(Handler{String(name), handler, String(description ? description : "")});
  catalogSent_ = false;  // registered after begin(): tell the console again
}


bool NextIoTControl::begin() {
  for (Output& output : outputs_) {
    const bool on = output.restore && NextIoTSettings::get(outputKey(output.key).c_str()) == "1";
    setOutput(output, on, false);
  }
  return true;
}


bool NextIoTControl::deliver(const String& json) {
  // Run from loop(), not from the transport's callback: a handler may well
  // send something, which reuses the transport's buffer.
  if (inbox_.size() >= kInbox) inbox_.erase(inbox_.begin());
  inbox_.push_back(json);
  return true;
}


void NextIoTControl::online() {
  NextIoTUplink* uplink = iot_.uplink();
  if ((!uplink || nextiotUseHttpFallback(uplink->fallback(), uplink->connected(), uplink->downForMs())) &&
      commandPollMs_ &&
      (lastPoll_ == 0 || millis() - lastPoll_ >= commandPollMs_)) {
    lastPoll_ = nextiotStamp(millis());  // never 0 again: 0 means "not yet"
    poll();
  }
  retryAcks();
  while (!inbox_.empty()) {
    const String json = inbox_.front();
    inbox_.erase(inbox_.begin());
    run(json);
  }
  if (!catalogSent_ && (lastCatalogAttempt_ == 0 || millis() - lastCatalogAttempt_ >= kCatalogRetryMs)) {
    lastCatalogAttempt_ = nextiotStamp(millis());
    catalogSent_ = sendCatalog();
  }
  if (!statesReported_ && !outputs_.empty()) {
    // So a dashboard shows what the outputs really are after a restart.
    statesReported_ = true;
    reportState();
  }
}


void NextIoTControl::poll() {
  String response;
  if (iot_.post("/device-commands", "", &response) != 200) return;
  const NextIoTJson answer = NextIoTJson::parse(response);
  NextIoTJson::Cursor cursor;
  NextIoTJson command;
  const NextIoTJson commands = answer["commands"];
  while (commands.nextItem(cursor, command)) run(command.json());
}


void NextIoTControl::run(const String& json) {
  const NextIoTJson doc = NextIoTJson::parse(json);
  if (!doc.isObject()) return;
  const String id = doc["id"].str();
  const String name = doc["name"].str();
  if (id.length() == 0 || name.length() == 0) return;
  for (const Result& seen : seen_) {
    // A command delivered twice: the same answer again, not a second run.
    if (seen.id == id) { acknowledge(id, seen.ok, seen.message); return; }
  }

  const double expiresAt = doc["expires_at"].number(0);
  if (expiresAt > 0 && iot_.timeIsSet() && static_cast<double>(nextiotNow()) > expiresAt) {
    acknowledge(id, false, "Arrived after it expired");
    return;
  }

  NextIoTCommand command(id, name, doc["value"], [this](const NextIoTCommand& c, bool ok) {
    acknowledge(c.id(), ok, c.failure());
  });
  bool ok = false;
  bool handled = false;
  for (Handler& entry : handlers_) {
    if (entry.name == name) {
      ok = entry.handler ? entry.handler(command) : false;
      handled = true;
      break;
    }
  }
  if (!handled) handled = handleOutputs(command, ok);
  for (NextIoTModule* m = iot_.modules(); m && !handled; m = m->nextModule()) {
    handled = m->command(command, ok);
  }
  if (command.answered()) return;  // answered before acting (an update, a restart)
  if (!handled) command.fail(String("This device has no command \"") + name + "\"");
  acknowledge(id, handled && ok, command.failure());
}


bool NextIoTControl::command(NextIoTCommand& command, bool& ok) {
  const String& name = command.name();
  if (name == "report_state") {
    reportState();
    ok = true;
    return true;
  }
  if (name == "set_config") {
    if (!command.value().isObject()) {
      command.fail("set_config needs {\"key\": value}");
      ok = false;
    } else {
      applyConfig(command.value());
      ok = true;
    }
    return true;
  }
  if (name == "set_wifi") {
    if (iot_.hasNetworkCheck()) {
      command.fail("This device is not on Wi-Fi: it is online through the sketch's own network");
      ok = false;
      return true;
    }
    if (!remoteWifi_) {
      command.fail("Changing Wi-Fi remotely is off on this device");
      ok = false;
      return true;
    }
    if (!iot_.wifiManaged()) {
      command.fail("This sketch connects Wi-Fi itself");
      ok = false;
      return true;
    }
    const NextIoTJson value = command.value();
    const String ssid = value.isObject() ? value["ssid"].str() : String();
    const String password = value.isObject() ? value["password"].str() : String();
    if (!nextiotValidWifi(ssid.c_str(), password.c_str())) {
      command.fail("set_wifi needs {\"ssid\": 1-32 bytes, \"password\": \"\" (open) or 8-63 characters}");
      ok = false;
      return true;
    }
    command.answerNow(true);  // accepted; the device switches to the new network
    iot_.switchWifi(ssid, password);
    return true;
  }
  if (name == "restart") {
    if (!remoteRestart_) {
      command.fail("Remote restart is off on this device");
      ok = false;
      return true;
    }
    command.answerNow(true);
    iot_.flushLogs(true);
    delay(200);
    nextiotRestart();
    return true;
  }
  return false;
}


void NextIoTControl::describe(NextIoTJsonWriter& commands) {
  for (const Handler& entry : handlers_) {
    commands.beginObject().field("name", entry.name).field("kind", "custom");
    if (entry.description.length()) commands.field("description", entry.description);
    commands.endObject();
  }
  for (const Output& output : outputs_) {
    commands.beginObject()
        .field("name", String("set_") + output.key)
        .field("kind", "output")
        .field("value", "bool")
        .field("description", String("Turns \"") + output.key + "\" on or off (true, false, \"toggle\"); reports it back")
        .endObject();
  }
  commands.beginObject().field("name", "report_state").field("kind", "builtin")
      .field("description", "Reports the outputs' state now").endObject();
  commands.beginObject().field("name", "set_config").field("kind", "builtin")
      .field("description", "Saves settings on the device: {\"key\": value}").endObject();
  if (remoteWifi_ && !iot_.hasNetworkCheck()) {
    commands.beginObject().field("name", "set_wifi").field("kind", "builtin")
        .field("description", "Moves the device to another Wi-Fi: {\"ssid\": \"...\", \"password\": \"...\"}; "
                              "back to the old one if it cannot join in 90 s").endObject();
  }
  if (remoteRestart_) {
    commands.beginObject().field("name", "restart").field("kind", "builtin")
        .field("description", "Restarts the device").endObject();
  }
}


bool NextIoTControl::sendCatalog() {
  String body;
  NextIoTJsonWriter json(body);
  json.beginObject().key("commands").beginArray();
  for (NextIoTModule* m = iot_.modules(); m; m = m->nextModule()) m->describe(json);
  json.endArray();
  // Which CA it verifies with, so the console can tell (""= it does not).
  json.key("trust").beginObject();
  if (iot_.serverUrl().startsWith("http://")) {
    json.field("server", "http");  // plain http: nothing to verify
  } else {
    json.field("server", nextiotTrustValue(iot_.caPem()));
  }
  for (NextIoTModule* m = iot_.modules(); m; m = m->nextModule()) m->trust(json);
  json.endObject().endObject();
  const int status = iot_.post("/device-commands/catalog", body);
  return status >= 200 && status < 300;
}


void NextIoTControl::acknowledge(const String& id, bool ok, const String& message) {
  bool known = false;
  for (const Result& seen : seen_) {
    if (seen.id == id) known = true;
  }
  if (!known) {
    seen_.push_back(Result{id, ok, message});
    if (seen_.size() > kRememberedCommands) seen_.erase(seen_.begin());
  }
  for (const Result& pending : pendingAcks_) {
    if (pending.id == id) return;
  }
  pendingAcks_.push_back(Result{id, ok, message});
  if (pendingAcks_.size() > kRememberedCommands) pendingAcks_.erase(pendingAcks_.begin());
  lastAckRetry_ = 0;
  retryAcks();
}


void NextIoTControl::retryAcks() {
  if (!iot_.networkConnected() || pendingAcks_.empty() ||
      (lastAckRetry_ && millis() - lastAckRetry_ < kAckRetryMs)) return;
  lastAckRetry_ = nextiotStamp(millis());
  const Result pending = pendingAcks_.front();
  String body;
  NextIoTJsonWriter json(body);
  json.beginObject().field("id", pending.id).field("status", pending.ok ? "ok" : "error");
  if (pending.message.length()) json.field("message", pending.message);
  json.endObject();
  NextIoTUplink* uplink = iot_.uplink();
  if (uplink && uplink->connected()) uplink->publish("commands/ack", body);
  // A QoS-0 write alone cannot prove the backend saved the command result.
  const int status = iot_.post(String("/device-commands/") + pending.id + "/ack", body);
  if (status >= 200 && status < 300) {
    pendingAcks_.erase(pendingAcks_.begin());
  } else if (nextiotRefusedForGood(status)) {
    // NextIoT will never take this answer (the command is gone or the answer
    // is invalid): drop it, or it would hold back every answer after it.
    pendingAcks_.erase(pendingAcks_.begin());
  }
}


bool NextIoTControl::handleOutputs(NextIoTCommand& command, bool& ok) {
  for (Output& output : outputs_) {
    if (command.name() != output.key && command.name() != String("set_") + output.key) continue;
    String text = command.asString();
    text.toLowerCase();
    setOutput(output, text == "toggle" ? !output.state : command.asBool(), true);
    ok = true;
    return true;
  }
  return false;
}


void NextIoTControl::setOutput(Output& output, bool on, bool report) {
  output.state = on;
  digitalWrite(output.pin, (on != output.activeLow) ? HIGH : LOW);
  if (output.restore) NextIoTSettings::put(outputKey(output.key).c_str(), on ? "1" : "0");
  if (report) iot_.send(output.key.c_str(), on);
}


void NextIoTControl::reportState() {
  for (const Output& output : outputs_) iot_.add(output.key.c_str(), output.state);
  if (stateReporter_) stateReporter_();
  if (iot_.hasValues()) iot_.send();
}


void NextIoTControl::applyConfig(const NextIoTJson& values) {
  // Merge into what is stored: {key: JSON value}.
  const String storedText = NextIoTSettings::get(NextIoTKeys::kConfig, "{}");
  const NextIoTJson stored = NextIoTJson::parse(storedText);
  std::vector<String> keys, jsons;
  NextIoTJson::Cursor cursor;
  NextIoTJson key, value;
  if (stored.isObject()) {
    while (stored.nextMember(cursor, key, value)) {
      keys.push_back(key.str());
      jsons.push_back(value.json());
    }
  }
  cursor = NextIoTJson::Cursor();
  while (values.nextMember(cursor, key, value)) {
    const String name = key.str();
    bool replaced = false;
    for (size_t i = 0; i < keys.size(); ++i) {
      if (keys[i] == name) { jsons[i] = value.json(); replaced = true; break; }
    }
    if (!replaced) {
      keys.push_back(name);
      jsons.push_back(value.json());
    }
  }
  String merged;
  NextIoTJsonWriter json(merged);
  json.beginObject();
  for (size_t i = 0; i < keys.size(); ++i) json.key(keys[i]).raw(jsons[i]);
  json.endObject();
  NextIoTSettings::put(NextIoTKeys::kConfig, merged);
  if (configHandler_) {
    cursor = NextIoTJson::Cursor();
    while (values.nextMember(cursor, key, value)) configHandler_(key.str(), value.text());
  }
}


String NextIoTControl::config(const char* key, const char* fallback) const {
  const String storedText = NextIoTSettings::get(NextIoTKeys::kConfig, "{}");
  const NextIoTJson value = NextIoTJson::parse(storedText)[key];
  if (!value.ok() || value.isNull()) return String(fallback ? fallback : "");
  return value.text();
}
