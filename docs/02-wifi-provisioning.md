# ESP32-C3 无屏 Wi-Fi 配网

`wifi-provisioning` 示例让没有显示屏或按键的 ESP32-C3 加入任意局域网。它不依赖 AuraBrain 或任何云端服务。

## 使用方法

1. 在 Arduino IDE 打开 **文件 > 示例 > AuraCore > wifi-provisioning**。
2. 选择 **ESP32C3 Dev Module** 和正确串口，上传示例。
3. 首次启动时，手机连接 Wi-Fi `AuraCore-Setup`，密码为 `change-me`。
4. 手机系统通常会自动显示网络登录页；如果没有显示，在浏览器打开 `http://192.168.4.1`。
5. 从扫描到的目标 Wi-Fi 列表中选择网络。开放网络不会显示凭据；普通网络只显示 Wi-Fi 密码；企业网络显示公司用户名、密码和可选匿名身份字段。
6. 打开串口监视器（115200 baud），记录 `AuraCore: network connected, IP: ...` 输出的局域网 IP。

Wi-Fi 凭据使用 ESP32 NVS 的 `Preferences` 保存。后续上电会自动连接该网络；如果连接失败超过 15 秒，设备再次创建 `AuraCore-Setup` 热点。

## LED 状态

`wifi-provisioning` 示例使用 GPIO8 的 LED 显示网络状态：

| LED 效果 | 状态 |
|---|---|
| 慢速呼吸 | 已连接到目标 Wi-Fi |
| 常亮 | 正在连接保存或新配置的 Wi-Fi |
| 快速闪烁 | `AuraCore-Setup` 配网热点已打开，等待配置 |
| 慢速闪烁 | 初始化失败或错误状态 |

## 状态机与按键

网络模块是唯一可以改变 Wi-Fi 状态的组件。LED 只显示当前状态，按键只表达用户想要重新配网的意图；按键处理代码不能直接切换 `WiFi.mode()` 或启动热点。

```mermaid
stateDiagram-v2
  [*] --> Connecting: 已保存 Wi-Fi 凭据
  [*] --> Provisioning: 没有保存凭据
  Connecting --> Connected: 获得 DHCP IP
  Connecting --> Provisioning: 连接超时或失败
  Connected --> Provisioning: 长按 BOOT，清除凭据并重启
  Provisioning --> Connecting: 手机保存新网络
  Connecting --> Provisioning: 新网络连接失败
```

第一版按键策略如下。它优先保证连接和热点生命周期稳定，避免在无线驱动正在切换时再次重置。

| 当前状态 | 长按 BOOT 的行为 |
|---|---|
| `Connected` | 清除保存凭据并重启，启动后进入配网热点 |
| `Error` | 清除保存凭据并重启，尝试恢复到配网热点 |
| `Connecting` | 忽略；等待连接成功或超时后自动进入热点 |
| `Provisioning` | 忽略；设备已经在配网热点中 |
| `Idle` | 忽略；仅应在初始化期间短暂出现 |

后续如果需要支持在 `Connecting` 状态取消连接，应由 `NetworkProvisioner` 提供一个明确的取消/重置 API，并通过重启返回 `Provisioning`，而不是由示例直接切换 Wi-Fi 模式。

示例将常见 ESP32-C3 开发板的 `BOOT` 按钮（GPIO9）设为重新配网按键。设备正常启动后按住该按钮 3 秒，保存的网络设置会被清除，设备随即重启并以独立热点模式创建 `AuraCore-Setup`。不要在按住 `BOOT` 的同时复位设备，否则部分开发板会进入烧录模式。

热点运行时会把 DNS 请求导向本机配置页，以触发 Android 和 iOS 的 captive portal 检测。手机系统决定是否显示登录窗口，应用不能强制打开浏览器，因此 `http://192.168.4.1` 始终是可靠的手动入口。

配网页支持开放网络、个人网络（密码）与 WPA2-Enterprise PEAP（用户名、密码和可选匿名身份）。扫描本身无法可靠地识别每种企业网络的实际 EAP 配置，因此页面允许修改连接类型。证书认证的 EAP-TLS 网络不受支持。

## 连接日志

串口监视器使用 `115200` baud。日志不会输出 Wi-Fi 密码、企业用户名或匿名身份。

```text
AuraCore: saved Wi-Fi settings for "Office WiFi" using Wi-Fi password.
AuraCore: connecting to "Office WiFi" using Wi-Fi password.
AuraCore: associated with the selected Wi-Fi; waiting for an IP address.
AuraCore: DHCP assigned IP 192.168.1.42.
AuraCore: connected, IP: 192.168.1.42
```

连接失败时会显示 ESP32 提供的失败原因和代码，例如认证失败、找不到接入点或连接超时；超时后设备会重新启动配网热点。

手机或电脑成功加入 `AuraCore-Setup` 时，串口会显示 `a phone or computer joined the setup hotspot.`。若手机界面显示“已保存”却没有这条日志，表示它没有完成热点密码验证；重新选择 `AuraCore-Setup` 并输入当前草图中的 `portalPassword`。

## 草图接口

```cpp
#include <AuraCore.h>
#include <AuraCoreNetwork.h>

aura::NetworkProvisioner network;

void setup() {
  aura::NetworkConfig config;
  config.portalSsid = "AuraCore-Setup";
  config.portalPassword = "change-me";
  config.hostname = "auracore-c3";
  network.begin(config);
}

void loop() {
  network.loop();
  if (network.isConnected()) {
    Serial.println(network.localIp());
  }
}
```

`portalPassword` 是必填项，且必须至少 8 个字符。这样可以避免设备在出厂默认状态下暴露一个可提交 Wi-Fi 凭据的开放热点。请为实际产品生成唯一密码，不要使用示例密码。

## 当前边界

- 此阶段只负责让设备加入指定局域网。
- 用户首次通过手机页面配置 Wi-Fi；设备不需要界面、App 或云端账号。
- mDNS 发现、设备注册和 API 认证留待后续模块实现。
- `network.resetAndStartProvisioning()` 可供草图在用户明确触发时清除保存的凭据并重启进入配网热点。

## Native Runtime 联调示例

AuraBrain Runtime 常驻 PC 后，可以打开 **文件 > 示例 > AuraCore > native-runtime** 测试设备连接。这个示例与 `wifi-provisioning` 分开，先由 `NetworkProvisioner` 完成 Wi-Fi 连接，再启动 Native Runtime 客户端，不会改变原有配网流程。

Native 客户端会在局域网内查询 `_aurabrain._tcp` mDNS 服务，读取 AuraBrain Runtime 发布的端口（默认 `49000`），然后注册设备并保持心跳。ESP32 不需要知道 PC 的 IP 地址。

串口中出现以下日志表示注册链路已经建立：

```text
AuraCore: native runtime client started; searching for AuraBrain Runtime.
AuraCore: AuraBrain Runtime discovered at <runtime-host>:49000.
AuraCore: AuraBrain Runtime registration succeeded.
```

如果显示 `mDNS service not found`，先确认 PC 与 ESP32 在同一个局域网，并检查 Windows 防火墙是否允许 AuraBrain 的 Node.js 进程接收 UDP mDNS 和 TCP `49000` 端口。原 `wifi-provisioning` 示例仍然只验证 Wi-Fi，不包含 Native Runtime。

## 实机验证记录（2026-10-03）

- ESP32-C3 Super Mini 在 STA 扫描前和配网 AP 启动后均请求 `8.5 dBm` 发射功率；实测设置接口返回成功，报告值为 `34`。
- 配网 AP 曾成功被手机加入。保存网络后，设备完成关联、DHCP 和 AuraBrain Runtime 注册/心跳。
- 冷启动曾出现首次扫描或关联失败；按板上 RESET 后再次启动成功。一次成功日志未包含 STA 发射功率诊断行，因此不能据此确认该次启动是否执行了设置，也不能断言 RESET 恢复的根因就是发射功率。
- Native Runtime 命令已端到端验证：设备接收命令、等待串口外设 ACK，并将命令结果成功回传 Runtime。串口外设专用草图仍是实验代码，不属于本库提交。
- 日志和此记录不保留家庭网络 SSID、密码、BSSID 或局域网地址。后续应在串口监视器提前打开的情况下重复断电冷启动，并保留完整日志，区分扫描未发现网络、关联失败和日志未捕获。