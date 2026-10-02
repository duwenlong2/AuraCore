#ifndef AURA_CORE_NATIVE_H
#define AURA_CORE_NATIVE_H

#include <Arduino.h>
#include <HTTPClient.h>
#include <ESPmDNS.h>
#include <WiFi.h>

namespace aura {

struct NativeRuntimeConfig {
  const char* deviceId = "esp32";
  const char* deviceName = "AuraCore ESP32";
  const char* firmware = "AuraCore";
  const char* runtimeHost = nullptr;
  uint16_t runtimePort = 49000;
  uint32_t mdnsDiscoveryTimeoutMs = 120000;
  uint32_t heartbeatIntervalMs = 30000;
  uint32_t pollIntervalMs = 2000;
  uint32_t commandWaitMs = 1500;
};

class NativeRuntimeClient {
 public:
  NativeRuntimeClient();
  bool begin(const NativeRuntimeConfig& config = NativeRuntimeConfig());
  /// Compatibility no-op. All network I/O runs in a dedicated FreeRTOS task.
  void loop();
  bool isConnected() const;
  const String& lastCommand() const;
  /// Reports a device message to the connected AuraBrain Runtime.
  bool sendMessage(const String& text, const String& source = "device");
  /// The callback runs on the native transport task and must return quickly.
  void setCommandHandler(void (*handler)(const String& command, const String& params));
  /// Reports whether a command completed successfully; the callback runs on the native transport task.
  void setCommandResultHandler(bool (*handler)(const String& command, const String& params));

 private:
  static void taskEntry(void* context);
  void runTask();
  bool discoverRuntime();
  bool postJson(const String& path, const String& body, String* response = nullptr);
  bool registerDevice();
  void heartbeat();
  void pollCommand();
  String jsonEscape(const String& value) const;

  NativeRuntimeConfig config_;
  String runtimeHost_;
  uint16_t runtimePort_ = 0;
  String configuredRuntimeHost_;
  uint16_t configuredRuntimePort_ = 49000;
  String lastCommand_;
  uint32_t lastHeartbeat_ = 0;
  uint32_t lastPoll_ = 0;
  bool started_ = false;
  TaskHandle_t taskHandle_ = nullptr;
  bool mdnsStarted_ = false;
  bool wifiWasConnected_ = false;
  uint32_t nextDirectAttemptAt_ = 0;
  uint32_t nextDiscoveryAt_ = 0;
  uint32_t discoveryBackoffMs_ = 5000;
  uint32_t discoveryDeadlineAt_ = 0;
  uint8_t mdnsAttempts_ = 0;
  uint8_t directAttempts_ = 0;
  bool usingMdns_ = false;
  bool discoveryStopped_ = false;
  volatile bool registered_ = false;
  void (*handler_)(const String& command, const String& params) = nullptr;
  bool (*resultHandler_)(const String& command, const String& params) = nullptr;
};

}  // namespace aura

#endif