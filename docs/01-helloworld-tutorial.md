# Hello World 教程

## 1. 安装 ESP32 支持

Arduino IDE → **文件 > 首选项** → 附加开发板管理器网址 填入：

```
https://raw.githubusercontent.com/espressif/arduino-esp32/gh-pages/package_esp32_index.json
```

然后 **工具 > 开发板 > 开发板管理器** → 搜索 `ESP32` → 安装。

## 2. 安装 AuraCore 库

详见 [setup-symlink.md](./setup-symlink.md)，关键两步：
1. 找到 Arduino 草稿本路径（看 `arduino-cli.yaml`）
2. 用符号链接把 AuraCore 挂到 `libraries/` 下

完成后重启 Arduino IDE，验证 **文件 > 示例 > AuraCore > helloworld** 出现。

## 3. 打开示例

**文件 > 示例 > AuraCore > helloworld**

```cpp
#include <AuraCore.h>

void setup() {
  aura::setup(115200);
  aura::println("Hello World!");
  aura::breathLed(8);       // ESP32-C3 板载 LED 在 GPIO 8
}

void loop() {
  aura::tickLed();          // 驱动 LED 呼吸
}
```

## 4. 编译上传

选好板子（**ESP32C3 Dev Module**）和端口，点 **→** 上传。

## 5. 验证

**工具 > 串口监视器**（115200 baud）看到：

```
ready
Hello World!
```

LED 同时开始呼吸（暗→亮→暗循环）。

---

搞定了 ✅
