#include "AuraCoreNative.h"

namespace aura {

NativeRuntimeClient::NativeRuntimeClient() = default;

bool NativeRuntimeClient::begin(const NativeRuntimeConfig& config) {
  if (started_ || !config.deviceId || !*config.deviceId) return false;
  config_ = config;
  started_ = true;
  const BaseType_t created = xTaskCreatePinnedToCore(
      taskEntry,
      "aura_native",
      8192,
      this,
      1,
      &taskHandle_,
      tskNO_AFFINITY);
  if (created != pdPASS) {
    started_ = false;
    taskHandle_ = nullptr;
    return false;
  }
  return true;
}

void NativeRuntimeClient::loop() {
  // Intentionally empty. The native transport owns its FreeRTOS task.
}

void NativeRuntimeClient::taskEntry(void* context) {
  static_cast<NativeRuntimeClient*>(context)->runTask();
  vTaskDelete(nullptr);
}

void NativeRuntimeClient::runTask() {
  while (started_) {
  const IPAddress localIp = WiFi.localIP();
  const bool wifiReady = WiFi.status() == WL_CONNECTED && localIp != IPAddress(0, 0, 0, 0);
  if (!wifiReady) {
    if (wifiWasConnected_) {
      MDNS.end();
      mdnsStarted_ = false;
      runtimeHost_.clear();
      runtimePort_ = 0;
      wifiWasConnected_ = false;
    }
    registered_ = false;
    vTaskDelay(pdMS_TO_TICKS(250));
    continue;
  }
  if (!wifiWasConnected_) {
    wifiWasConnected_ = true;
    runtimeHost_.clear();
    runtimePort_ = 0;
  }
  if (!mdnsStarted_) {
    mdnsStarted_ = MDNS.begin(config_.deviceId);
    if (!mdnsStarted_) {
      vTaskDelay(pdMS_TO_TICKS(1000));
      continue;
    }
  }
  if (runtimeHost_.isEmpty()) {
    if (discoverRuntime()) {
      registered_ = false;
      registerDevice();
    } else {
      registered_ = false;
      vTaskDelay(pdMS_TO_TICKS(1000));
      continue;
    }
  }
  if (runtimeHost_.isEmpty()) {
    vTaskDelay(pdMS_TO_TICKS(250));
    continue;
  }
  if (!registered_) registerDevice();
  if (!registered_) {
    vTaskDelay(pdMS_TO_TICKS(1000));
    continue;
  }
  const uint32_t now = millis();
  if (now - lastHeartbeat_ >= config_.heartbeatIntervalMs) {
    lastHeartbeat_ = now;
    heartbeat();
  }
  if (now - lastPoll_ >= config_.pollIntervalMs) {
    lastPoll_ = now;
    pollCommand();
  }
  vTaskDelay(pdMS_TO_TICKS(50));
  }
}

bool NativeRuntimeClient::isConnected() const { return registered_; }
const String& NativeRuntimeClient::lastCommand() const { return lastCommand_; }
void NativeRuntimeClient::setCommandHandler(void (*handler)(const String&, const String&)) { handler_ = handler; }

bool NativeRuntimeClient::discoverRuntime() {
  int count = MDNS.queryService("aurabrain", "tcp");
  if (count <= 0) {
    Serial.println("AuraCore: AuraBrain Runtime mDNS service not found.");
    return false;
  }
  const String hostname = MDNS.hostname(0);
  if (hostname.isEmpty()) {
    Serial.println("AuraCore: AuraBrain Runtime mDNS result has no hostname.");
    return false;
  }
  // HTTPClient resolves the mDNS hostname; older ESP32 cores do not expose MDNS.IP().
  runtimeHost_ = hostname;
  runtimePort_ = MDNS.port(0);
  Serial.printf("AuraCore: AuraBrain Runtime discovered at %s:%u.\n", runtimeHost_.c_str(), runtimePort_);
  return runtimePort_ != 0;
}

void NativeRuntimeClient::registerDevice() {
  String body = "{\"id\":\"" + jsonEscape(config_.deviceId) + "\",\"name\":\"" + jsonEscape(config_.deviceName) + "\",\"mac\":\"" + WiFi.macAddress() + "\",\"firmware\":\"" + jsonEscape(config_.firmware) + "\"}";
  registered_ = postJson("/v1/native-devices/register", body);
  Serial.printf("AuraCore: AuraBrain Runtime registration %s.\n", registered_ ? "succeeded" : "failed");
}

void NativeRuntimeClient::heartbeat() {
  String body = "{\"ip\":\"" + WiFi.localIP().toString() + "\",\"firmware\":\"" + jsonEscape(config_.firmware) + "\"}";
  if (!postJson("/v1/native-devices/" + String(config_.deviceId) + "/heartbeat", body)) {
    Serial.println("AuraCore: AuraBrain Runtime heartbeat failed; rediscovering.");
    registered_ = false;
    runtimeHost_.clear();
    runtimePort_ = 0;
  }
}

void NativeRuntimeClient::pollCommand() {
  HTTPClient http;
  http.setTimeout(config_.commandWaitMs + 500);
  String url = "http://" + runtimeHost_ + ":" + String(runtimePort_) + "/v1/native-devices/" + String(config_.deviceId) + "/commands?waitMs=" + String(config_.commandWaitMs);
  if (!http.begin(url)) return;
  int status = http.GET();
  String response = status > 0 ? http.getString() : "";
  http.end();
  if (status == 404) {
    registered_ = false;
    runtimeHost_.clear();
    runtimePort_ = 0;
    return;
  }
  if (status != 200 || response.indexOf("\"command\"") < 0) return;
  int commandStart = response.indexOf("\"command\":\"") + 11;
  int commandEnd = response.indexOf('"', commandStart);
  int idStart = response.indexOf("\"id\":\"") + 7;
  int idEnd = response.indexOf('"', idStart);
  if (commandStart < 11 || commandEnd <= commandStart || idStart < 7 || idEnd <= idStart) return;
  String command = response.substring(commandStart, commandEnd);
  String commandId = response.substring(idStart, idEnd);
  int paramsStart = response.indexOf("\"params\":", commandEnd);
  String params = paramsStart >= 0 ? response.substring(paramsStart + 9) : "{}";
  lastCommand_ = command;
  if (handler_) handler_(command, params);
  postJson("/v1/native-devices/" + String(config_.deviceId) + "/commands/" + commandId + "/result", "{\"ok\":true,\"command\":\"" + jsonEscape(command) + "\"}");
}

bool NativeRuntimeClient::postJson(const String& path, const String& body, String* response) {
  HTTPClient http;
  http.setTimeout(5000);
  if (!http.begin("http://" + runtimeHost_ + ":" + String(runtimePort_) + path)) return false;
  http.addHeader("Content-Type", "application/json");
  int status = http.POST(body);
  if (response) *response = status > 0 ? http.getString() : "";
  http.end();
  return status >= 200 && status < 300;
}

String NativeRuntimeClient::jsonEscape(const String& value) const {
  String result;
  for (size_t i = 0; i < value.length(); ++i) {
    if (value[i] == '\\' || value[i] == '"') result += '\\';
    result += value[i];
  }
  return result;
}

}  // namespace aura