# AuraCore

> **An open-source embedded SDK for ESP32 devices.**

AuraCore 是一个只面向嵌入式设备的开源 ESP32 开发库，提供小而独立的硬件与网络基础模块。

AuraCore 是独立的设备端库，不负责 AI 推理、Agent、Memory 或业务 Runtime。这些能力可以由 AuraBrain 或其他上层系统提供。

🌐 **Connect** - 帮助 ESP32 设备安全接入局域网和上层服务
📡 **Sense** - 上报设备状态、遥测数据和能力
⚡ **Act** - 通过硬件抽象执行安全指令

## 当前状态

当前版本提供基础 Arduino ESP32 库结构、串口输出、LED 呼吸灯和无屏 Wi-Fi 配网示例。

接下来的设备联网工作按以下顺序实现：

1. 保存单个 Wi-Fi 网络配置
2. 上电后自动尝试连接已保存的网络
3. 没有可用配置或连接失败时启动受密码保护的 ESP32 配网热点
4. 通过手机浏览器提交 Wi-Fi 配置
5. 配网成功后保存配置并连接局域网
6. 在联网稳定后实现可选的服务发现模块（例如 mDNS）

AuraCore 可用于 AuraBrain，也可用于任何本地服务或独立设备：

```text
ESP32 device
  ↓ uses
AuraCore (embedded SDK)
  ↓ connects to
Any local service or runtime
```

---

## 项目结构

```
AuraCore/
├── src/
│   ├── AuraCore.h          核心库头文件（包含所有接口）
│   └── AuraCore.cpp         核心库实现
│   ├── AuraCoreNetwork.h   可选的 ESP32 Wi-Fi 配网模块
│   └── AuraCoreNetwork.cpp 配网模块实现
├── examples/
│   ├── helloworld/          第一个示例：Hello World + 呼吸灯
│   └── wifi-provisioning/   手机热点配网并加入局域网
├── docs/
│   ├── 01-helloworld-tutorial.md  从零开始的图文教程
│   └── 02-wifi-provisioning.md    无屏 Wi-Fi 配网
│   └── README.md            文档目录
├── library.properties       Arduino 库配置文件
├── LICENSE
└── README.md
```

## 快速开始

```powershell
# 终端（管理员）把库挂到 Arduino 库目录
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

## 网络配网

打开 **文件 > 示例 > AuraCore > wifi-provisioning**。设备第一次启动时会提供一个受密码保护的 Wi-Fi 热点，手机连接后打开 `http://192.168.4.1`，即可将设备加入目标局域网。详见 [02-wifi-provisioning.md](docs/02-wifi-provisioning.md)。
