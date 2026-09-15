#ifndef AURA_CORE_H
#define AURA_CORE_H
#include <Arduino.h>

namespace aura {
  enum class LedPattern : uint8_t {
    Off,
    Solid,
    SlowBreathing,
    FastBlink,
    SlowBlink,
  };

  /// 初始化串口
  void setup(unsigned long baud = 115200);

  /// 串口输出文字
  void println(const char* msg);

  /// 让 LED 开始呼吸
  void breathLed(uint8_t pin, bool activeHigh = false);

  /// 设置 LED 状态图案；调用 tickLed() 以驱动动态效果。
  void setLedPattern(LedPattern pattern);

  /// 驱动 LED 呼吸（每次 loop 中调用）
  void tickLed();
}

#endif
