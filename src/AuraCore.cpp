#include "AuraCore.h"

// ============================================================
// LED 呼吸模块
// ============================================================

namespace {
  struct Led {
    uint8_t pin;
    bool active;
    bool activeHigh;
    int duty;
    bool rising;
    aura::LedPattern pattern;
  };
  Led s_led = {};

  void writeLedDuty(int duty) {
    int out = s_led.activeHigh ? duty : (255 - duty);
    ledcWrite(s_led.pin, out);
  }
}

namespace aura {

  void setup(unsigned long baud) {
    Serial.begin(baud);
    delay(500);
    println("ready");
  }

  void println(const char* msg) { Serial.println(msg); }

  void breathLed(uint8_t pin, bool activeHigh) {
    s_led.pin = pin;
    s_led.active = true;
    s_led.activeHigh = activeHigh;
    s_led.duty = 0;
    s_led.rising = true;
    s_led.pattern = LedPattern::SlowBreathing;
    ledcAttach(pin, 1000, 8);
    writeLedDuty(0);
  }

  void setLedPattern(LedPattern pattern) {
    if (!s_led.active || s_led.pattern == pattern) return;
    s_led.pattern = pattern;
    s_led.duty = 0;
    s_led.rising = true;

    if (pattern == LedPattern::Off) writeLedDuty(0);
    if (pattern == LedPattern::Solid) writeLedDuty(255);
  }

  void tickLed() {
    if (!s_led.active) return;
    static unsigned long lastMs = 0;
    unsigned long now = millis();
    if (s_led.pattern == LedPattern::SlowBreathing) {
      if (now - lastMs < 10) return;
      lastMs = now;
      s_led.duty += s_led.rising ? 2 : -2;
      if (s_led.duty >= 255) { s_led.duty = 255; s_led.rising = false; }
      if (s_led.duty <= 0) { s_led.duty = 0; s_led.rising = true; }
      writeLedDuty(s_led.duty);
      return;
    }

    const uint32_t blinkInterval = s_led.pattern == LedPattern::FastBlink ? 200 : 1000;
    if (s_led.pattern == LedPattern::FastBlink || s_led.pattern == LedPattern::SlowBlink) {
      if (now - lastMs < blinkInterval) return;
      lastMs = now;
      s_led.duty = s_led.duty == 0 ? 255 : 0;
      writeLedDuty(s_led.duty);
    }
  }

}
