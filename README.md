# AuraCore

> **Give your ESP32 a soul. / 给 ESP32 装上灵魂。**

AuraCore 是一个轻量级的 ESP32 嵌入式 C++ 框架，连接物理世界与云端 AI。

🌐 **Connect** – BLE 快速配对、WiFi 配网、状态持久化  
🤖 **Think** – 通过 MQTT 与云端 AI 通信  
⚡ **Act** – 解析 AI 返回的指令为硬件动作

---

## 项目结构

```
AuraCore/
├── src/
│   ├── AuraCore.h          核心库头文件（包含所有接口）
│   └── AuraCore.cpp         核心库实现
├── examples/
│   └── helloworld/          第一个示例：Hello World + 呼吸灯
├── docs/
│   ├── 01-helloworld-tutorial.md  从零开始的图文教程
│   └── README.md            文档目录
├── library.properties       Arduino 库配置文件
├── LICENSE
└── README.md
```

## 快速开始

```powershell
# 终端（管理员）把库挂到 Arduino 目录
cmd /c mklink /J "%USERPROFILE%\Documents\Arduino\libraries\AuraCore" "D:\Codes\Aura\AuraCore"
```

重启 Arduino IDE → **文件 > 示例 > AuraCore > helloworld** → 选板子上传。

打开串口监视器（115200 baud），看到：

```
========================================
  Hello World!
  AuraCore is ready.
========================================
```

同时开发板上的 LED 会开始呼吸（由暗变亮、由亮变暗循环）。
