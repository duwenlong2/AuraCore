#include <AuraCore.h>
#include <AuraCoreNetwork.h>
#include <AuraCoreNative.h>

aura::NetworkProvisioner network;
aura::NativeRuntimeClient nativeRuntime;
bool networkStarted = false;
bool nativeRuntimeStarted = false;

constexpr uint8_t kProvisioningButtonPin = 9;
constexpr uint32_t kProvisioningHoldMs = 3000;
uint32_t provisioningButtonPressedAt = 0;
bool provisioningTriggered = false;
bool provisioningButtonIsPressed = false;
aura::NetworkState lastNetworkState = aura::NetworkState::Idle;

String jsonStringField(const String& json, const char* field) {
  const String prefix = String("\"") + field + "\":\"";
  const int start = json.indexOf(prefix);
  if (start < 0) return "";
  String value;
  bool escaped = false;
  for (int index = start + prefix.length(); index < json.length(); ++index) {
    const char character = json[index];
    if (!escaped && character == '"') break;
    if (!escaped && character == '\\') {
      escaped = true;
      continue;
    }
    value += character;
    escaped = false;
  }
  return value;
}

bool jsonTrueField(const String& json, const char* field) {
  return json.indexOf(String("\"") + field + "\":true") >= 0;
}

void handleNativeCommand(const String& command, const String& params) {
  Serial.printf("AuraCore: native command received: %s\n", command.c_str());
  if (command == "input.key") {
    const String key = jsonStringField(params, "key");
    const String state = jsonStringField(params, "state");
    const bool supportedKey = key == "W" || key == "A" || key == "S" || key == "D";
    if (supportedKey && (state == "DOWN" || state == "UP")) {
      Serial.printf("[INPUT] KEY %s %s\n", key.c_str(), state.c_str());
    } else {
      Serial.printf("[INPUT] unsupported key event: %s\n", params.c_str());
    }
    return;
  }
  if (command == "input.release-all") {
    Serial.println("[INPUT] RELEASE ALL");
    return;
  }
  if (command != "message") return;

  const String text = jsonStringField(params, "text");
  Serial.printf("AuraCore: message from AuraBrain: %s\n", text.c_str());
  if (jsonTrueField(params, "relayToRuntime")) {
    const String source = jsonStringField(params, "source");
    const bool accepted = nativeRuntime.sendMessage(text, source.isEmpty() ? "device" : source);
    Serial.printf("AuraCore: relayed message to AuraBrain: %s\n", accepted ? "accepted" : "failed");
  }
}

void updateNetworkLed() {
  const aura::NetworkState state = network.state();
  if (state == lastNetworkState) return;
  lastNetworkState = state;

  if (state == aura::NetworkState::Connected) {
    aura::setLedPattern(aura::LedPattern::SlowBreathing);
  } else if (state == aura::NetworkState::Connecting) {
    aura::setLedPattern(aura::LedPattern::Solid);
  } else if (state == aura::NetworkState::Provisioning) {
    aura::setLedPattern(aura::LedPattern::FastBlink);
  } else {
    aura::setLedPattern(aura::LedPattern::SlowBlink);
  }
}

void startNativeRuntimeAfterWiFi() {
  if (nativeRuntimeStarted || !network.isConnected() || network.localIp() == IPAddress(0, 0, 0, 0)) return;

  aura::NativeRuntimeConfig config;
  config.deviceId = "auracore-c3";
  config.deviceName = "AuraCore ESP32-C3";
  config.firmware = "AuraCore";
  const String runtimeHost = network.runtimeHost();
  config.runtimeHost = runtimeHost.c_str();
  config.runtimePort = network.runtimePort();
  nativeRuntime.setCommandHandler(handleNativeCommand);
  nativeRuntimeStarted = nativeRuntime.begin(config);
  if (nativeRuntimeStarted) {
    Serial.println("AuraCore: native runtime client started; searching for AuraBrain Runtime.");
  } else {
    Serial.println("AuraCore: native runtime client could not start.");
  }
}

void setup() {
  aura::setup(115200);
  aura::breathLed(8);
  pinMode(kProvisioningButtonPin, INPUT_PULLUP);
  Serial.printf("AuraCore: hold BOOT (GPIO%d) for %lu ms to change Wi-Fi.\n", kProvisioningButtonPin, static_cast<unsigned long>(kProvisioningHoldMs));

  aura::NetworkConfig config;
  config.portalSsid = "AuraCore-Setup";
  config.portalPassword = "11111111";
  config.hostname = "auracore-c3";
  networkStarted = network.begin(config);
  if (!networkStarted) {
    Serial.println("AuraCore: network configuration could not start.");
  }
}

void loop() {
  if (networkStarted) network.loop();
  startNativeRuntimeAfterWiFi();
  updateNetworkLed();
  aura::tickLed();

  const bool provisioningButtonPressed = digitalRead(kProvisioningButtonPin) == LOW;
  if (provisioningButtonPressed) {
    if (!provisioningButtonIsPressed) {
      provisioningButtonIsPressed = true;
      provisioningButtonPressedAt = millis();
      Serial.println("AuraCore: BOOT pressed; keep holding to change Wi-Fi.");
    }
    if (!provisioningTriggered && millis() - provisioningButtonPressedAt >= kProvisioningHoldMs) {
      Serial.println("AuraCore: BOOT hold confirmed; opening Wi-Fi setup.");
      // Keep saved profiles so the device can reconnect if provisioning is interrupted.
      provisioningTriggered = network.resetAndStartProvisioning();
      if (!provisioningTriggered) {
        Serial.println("AuraCore: could not open Wi-Fi setup.");
      }
    }
  } else {
    if (provisioningButtonIsPressed) Serial.println("AuraCore: BOOT released.");
    provisioningButtonIsPressed = false;
    provisioningButtonPressedAt = 0;
    provisioningTriggered = false;
  }
}
