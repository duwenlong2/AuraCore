#include <AuraCore.h>

void setup() {
  aura::setup(115200);
  aura::println("Hello World!");
  aura::breathLed(8);       // ESP32-C3 板载 LED 在 GPIO 8
}

void loop() {
  aura::tickLed();          // 驱动 LED 呼吸
 
}
