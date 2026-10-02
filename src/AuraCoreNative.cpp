#include "AuraCoreNative.h"

namespace aura {

namespace {

String jsonObjectAt(const String& json, int start) {
  if (start < 0 || start >= json.length() || json[start] != '{') return "{}";
  int depth = 0;
  bool quoted = false;
  bool escaped = false;
  for (int index = start; index < json.length(); ++index) {
    const char character = json[index];
    if (quoted) {
      if (!escaped && character == '"') quoted = false;
      escaped = !escaped && character == '\\';
      continue;
    }
    if (character == '"') {
      quoted = true;
    } else if (character == '{') {
      ++depth;
    } else if (character == '}' && --depth == 0) {
      return json.substring(start, index + 1);
    }
  }
  return "{}";
}

}  // namespace

NativeRuntimeClient::NativeRuntimeClient() = default;

bool NativeRuntimeClient::begin(const NativeRuntimeConfig& config) {
  if (started_ || !config.deviceId || !*config.deviceId) return false;
  config_ = config;
  configuredRuntimeHost_ = config.runtimeHost ? config.runtimeHost : "";
  configuredRuntimePort_ = config.runtimePort == 0 ? 49000 : config.runtimePort;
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
      nextDirectAttemptAt_ = 0;
      mdnsAttempts_ = 0;
      directAttempts_ = 0;
      usingMdns_ = false;
      discoveryStopped_ = false;
      wifiWasConnected_ = false;
    }
    registered_ = false;
    vTaskDelay(pdMS_TO_TICKS(250));
    continue;
  }
  if (!wifiWasConnected_) {
    wifiWasConnected_ = true;
    runtimeHost_ = configuredRuntimeHost_;
    runtimePort_ = configuredRuntimeHost_.isEmpty() ? 0 : configuredRuntimePort_;
    usingMdns_ = configuredRuntimeHost_.isEmpty();
    discoveryStopped_ = false;
    directAttempts_ = 0;
    nextDirectAttemptAt_ = 0;
    if (configuredRuntimeHost_.isEmpty()) {
      Serial.println("AuraCore: no AuraBrain Runtime address configured; starting mDNS discovery.");
    } else {
      Serial.printf("AuraCore: connecting to configured AuraBrain Runtime at %s:%u.\n", runtimeHost_.c_str(), runtimePort_);
    }
    nextDiscoveryAt_ = 0;
    discoveryBackoffMs_ = 5000;
    discoveryDeadlineAt_ = millis() + config_.mdnsDiscoveryTimeoutMs;
    mdnsAttempts_ = 0;
  }
  if (registered_) {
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
    continue;
  }
  if (!usingMdns_) {
    const uint32_t now = millis();
    if (static_cast<int32_t>(now - nextDirectAttemptAt_) < 0) {
      vTaskDelay(pdMS_TO_TICKS(250));
      continue;
    }
    ++directAttempts_;
    if (registerDevice()) continue;
    if (directAttempts_ < 3) {
      Serial.printf("AuraCore: configured AuraBrain Runtime attempt %u of 3 failed; retrying in 5 seconds.\n", directAttempts_);
      nextDirectAttemptAt_ = now + 5000;
      vTaskDelay(pdMS_TO_TICKS(250));
      continue;
    }
    Serial.println("AuraCore: configured AuraBrain Runtime failed three times; starting mDNS discovery.");
    usingMdns_ = true;
    runtimeHost_.clear();
    runtimePort_ = 0;
    mdnsStarted_ = false;
    discoveryStopped_ = false;
    nextDiscoveryAt_ = now;
    discoveryBackoffMs_ = 5000;
    discoveryDeadlineAt_ = now + config_.mdnsDiscoveryTimeoutMs;
    mdnsAttempts_ = 0;
    continue;
  }
  if (discoveryStopped_) {
    vTaskDelay(pdMS_TO_TICKS(1000));
    continue;
  }
  if (static_cast<int32_t>(millis() - discoveryDeadlineAt_) >= 0) {
    Serial.println("AuraCore: AuraBrain Runtime mDNS discovery timed out; waiting for Wi-Fi reconnection, restart, or setup.");
    discoveryStopped_ = true;
    continue;
  }
  if (!mdnsStarted_) {
    mdnsStarted_ = MDNS.begin(config_.deviceId);
    if (!mdnsStarted_) {
      Serial.println("AuraCore: could not start the mDNS client; retrying in 1 second.");
      vTaskDelay(pdMS_TO_TICKS(1000));
      continue;
    }
    Serial.printf("AuraCore: mDNS client started as %s.local.\n", config_.deviceId);
  }
  if (runtimeHost_.isEmpty()) {
    const uint32_t now = millis();
    if (static_cast<int32_t>(now - nextDiscoveryAt_) < 0) {
      vTaskDelay(pdMS_TO_TICKS(250));
      continue;
    }
    if (discoverRuntime()) {
      registered_ = false;
      discoveryBackoffMs_ = 5000;
      if (registerDevice()) continue;
      runtimeHost_.clear();
      runtimePort_ = 0;
      nextDiscoveryAt_ = now + discoveryBackoffMs_;
      discoveryBackoffMs_ = min<uint32_t>(discoveryBackoffMs_ * 2, 30000);
      continue;
    } else {
      registered_ = false;
      nextDiscoveryAt_ = now + discoveryBackoffMs_;
      discoveryBackoffMs_ = min<uint32_t>(discoveryBackoffMs_ * 2, 30000);
      continue;
    }
  }
  vTaskDelay(pdMS_TO_TICKS(250));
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
void NativeRuntimeClient::setCommandHandler(void (*handler)(const String&, const String&)) {
  handler_ = handler;
  resultHandler_ = nullptr;
}

void NativeRuntimeClient::setCommandResultHandler(bool (*handler)(const String&, const String&)) {
  resultHandler_ = handler;
  handler_ = nullptr;
}

bool NativeRuntimeClient::discoverRuntime() {
  ++mdnsAttempts_;
  Serial.printf("AuraCore: mDNS query %u for _aurabrain._tcp.\n", mdnsAttempts_);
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

bool NativeRuntimeClient::registerDevice() {
  String body = "{\"id\":\"" + jsonEscape(config_.deviceId) + "\",\"name\":\"" + jsonEscape(config_.deviceName) + "\",\"mac\":\"" + WiFi.macAddress() + "\",\"firmware\":\"" + jsonEscape(config_.firmware) + "\"}";
  Serial.printf("AuraCore: registering with AuraBrain Runtime at %s:%u.\n", runtimeHost_.c_str(), runtimePort_);
  registered_ = postJson("/v1/native-devices/register", body);
  Serial.printf("AuraCore: AuraBrain Runtime registration %s.\n", registered_ ? "succeeded" : "failed");
  return registered_;
}

void NativeRuntimeClient::heartbeat() {
  String body = "{\"ip\":\"" + WiFi.localIP().toString() + "\",\"firmware\":\"" + jsonEscape(config_.firmware) + "\"}";
  if (!postJson("/v1/native-devices/" + String(config_.deviceId) + "/heartbeat", body)) {
    Serial.println("AuraCore: AuraBrain Runtime heartbeat failed; reconnecting.");
    registered_ = false;
    if (usingMdns_) {
      runtimeHost_.clear();
      runtimePort_ = 0;
      nextDiscoveryAt_ = millis();
    } else {
      directAttempts_ = 0;
      nextDirectAttemptAt_ = millis();
    }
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
    if (usingMdns_) {
      runtimeHost_.clear();
      runtimePort_ = 0;
      nextDiscoveryAt_ = millis();
    } else {
      directAttempts_ = 0;
      nextDirectAttemptAt_ = millis();
    }
    return;
  }
  if (status != 200 || response.indexOf("\"command\"") < 0) return;
  int commandStart = response.indexOf("\"command\":\"") + 11;
  int commandEnd = response.indexOf('"', commandStart);
  int idStart = response.indexOf("\"id\":\"") + 6;
  int idEnd = response.indexOf('"', idStart);
  if (commandStart < 11 || commandEnd <= commandStart || idStart < 6 || idEnd <= idStart) return;
  String command = response.substring(commandStart, commandEnd);
  String commandId = response.substring(idStart, idEnd);
  int paramsStart = response.indexOf("\"params\":", commandEnd);
  String params = paramsStart >= 0 ? jsonObjectAt(response, paramsStart + 9) : "{}";
  lastCommand_ = command;
  Serial.printf("AuraCore: native command received: id=%s command=%s\n", commandId.c_str(), command.c_str());
  bool commandSucceeded = true;
  if (resultHandler_) commandSucceeded = resultHandler_(command, params);
  else if (handler_) handler_(command, params);
  const String resultPath = "/v1/native-devices/" + String(config_.deviceId) + "/commands/" + commandId + "/result";
  const String resultBody = String("{\"ok\":") + (commandSucceeded ? "true" : "false") + ",\"command\":\"" + jsonEscape(command) + "\"}";
  if (!postJson(resultPath, resultBody)) {
    Serial.printf("AuraCore: command result delivery failed for id=%s.\n", commandId.c_str());
  }
}

bool NativeRuntimeClient::sendMessage(const String& text, const String& source) {
  if (!registered_ || runtimeHost_.isEmpty() || text.isEmpty()) return false;
  return postJson("/v1/native-devices/" + String(config_.deviceId) + "/messages", "{\"text\":\"" + jsonEscape(text) + "\",\"source\":\"" + jsonEscape(source) + "\"}");
}

bool NativeRuntimeClient::postJson(const String& path, const String& body, String* response) {
  HTTPClient http;
  http.setTimeout(5000);
  const String url = "http://" + runtimeHost_ + ":" + String(runtimePort_) + path;
  if (!http.begin(url)) {
    Serial.printf("AuraCore: HTTP request could not start: %s\n", url.c_str());
    return false;
  }
  http.addHeader("Content-Type", "application/json");
  int status = http.POST(body);
  if (response) *response = status > 0 ? http.getString() : "";
  http.end();
  Serial.printf("AuraCore: HTTP POST %s returned %d.\n", url.c_str(), status);
  return status >= 200 && status < 300;
}

String NativeRuntimeClient::jsonEscape(const String& value) const {
  String result;
  for (size_t i = 0; i < value.length(); ++i) {
    const uint8_t character = static_cast<uint8_t>(value[i]);
    switch (character) {
      case '\\': result += F("\\\\"); break;
      case '"': result += F("\\\""); break;
      case '\b': result += F("\\b"); break;
      case '\f': result += F("\\f"); break;
      case '\n': result += F("\\n"); break;
      case '\r': result += F("\\r"); break;
      case '\t': result += F("\\t"); break;
      default:
        if (character < 0x20) {
          const char hex[] = "0123456789abcdef";
          result += F("\\u00");
          result += hex[character >> 4];
          result += hex[character & 0x0f];
        } else {
          result += static_cast<char>(character);
        }
        break;
    }
  }
  return result;
}

}  // namespace aura