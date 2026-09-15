#include <AuraCore.h>
#include <AuraCoreNetwork.h>

aura::NetworkProvisioner network;
bool networkStarted = false;

// On common ESP32-C3 development boards, the BOOT button is connected to GPIO9.
constexpr uint8_t kProvisioningButtonPin = 9;
constexpr uint32_t kProvisioningHoldMs = 3000;
uint32_t provisioningButtonPressedAt = 0;
bool provisioningResetTriggered = false;
bool provisioningButtonIsPressed = false;
aura::NetworkState lastNetworkState = aura::NetworkState::Idle;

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
  updateNetworkLed();
  aura::tickLed();

  const bool provisioningButtonPressed = digitalRead(kProvisioningButtonPin) == LOW;
  if (provisioningButtonPressed) {
    if (!provisioningButtonIsPressed) {
      provisioningButtonIsPressed = true;
      provisioningButtonPressedAt = millis();
      Serial.println("AuraCore: BOOT pressed; keep holding to change Wi-Fi.");
    }
    if (!provisioningResetTriggered && millis() - provisioningButtonPressedAt >= kProvisioningHoldMs) {
      Serial.println("AuraCore: BOOT hold confirmed; clearing saved Wi-Fi.");
      provisioningResetTriggered = network.resetAndStartProvisioning();
      if (!provisioningResetTriggered) {
        Serial.println("AuraCore: could not start setup portal.");
      }
    }
  } else {
    if (provisioningButtonIsPressed) Serial.println("AuraCore: BOOT released.");
    provisioningButtonIsPressed = false;
    provisioningButtonPressedAt = 0;
    provisioningResetTriggered = false;
  }
}