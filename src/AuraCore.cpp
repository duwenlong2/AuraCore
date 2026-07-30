#include "AuraCore.h"

// ============================================================
// LED 呼吸模块
// ============================================================

namespace {
  struct Led { uint8_t pin; bool active; bool activeHigh; int duty; bool rising; };
  Led s_led;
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
    ledcAttach(pin, 1000, 8);
    ledcWrite(pin, activeHigh ? 0 : 255);
  }

  void tickLed() {
    if (!s_led.active) return;
    static unsigned long lastMs = 0;
    unsigned long now = millis();
    if (now - lastMs < 10) return;
    lastMs = now;
    s_led.duty += s_led.rising ? 2 : -2;
    if (s_led.duty >= 255) { s_led.duty = 255; s_led.rising = false; }
    if (s_led.duty <= 0)   { s_led.duty = 0;   s_led.rising = true;  }
    int out = s_led.activeHigh ? s_led.duty : (255 - s_led.duty);
    ledcWrite(s_led.pin, out);
  }
}
