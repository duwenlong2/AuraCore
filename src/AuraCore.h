#ifndef AURA_CORE_H
#define AURA_CORE_H
#include <Arduino.h>

namespace aura {
  /// 初始化串口
  void setup(unsigned long baud = 115200);

  /// 串口输出文字
  void println(const char* msg);

  /// 让 LED 开始呼吸
  void breathLed(uint8_t pin, bool activeHigh = false);

  /// 驱动 LED 呼吸（每次 loop 中调用）
  void tickLed();
}

#endif
