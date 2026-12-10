# ESP32 网络唤醒电脑

[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)
[![Platform: ESP32](https://img.shields.io/badge/Platform-ESP32-red.svg)](https://www.espressif.com/)
[![Framework: Arduino](https://img.shields.io/badge/Framework-Arduino-00979D.svg)](https://www.arduino.cc/)
[![Build: PlatformIO](https://img.shields.io/badge/Build-PlatformIO-orange.svg)](https://platformio.org/)

用一块 ESP32 把睡着的电脑叫醒。**在家里点网页，在外面发条消息，都能唤醒。**

**零额外硬件** —— 不需要买模块、不需要焊接、不需要拆机。一块 ESP32 开发板 + 一根 USB 线就够。

> **第一次用？** 看 [QUICKSTART.md](QUICKSTART.md) —— 5 分钟上手，只讲必需的步骤。
> 本文档是完整参考，包含原理、远程唤醒、故障排查等全部内容。

```
                        ┌─────────────┐
  手机（家里）           │             │
    └── WiFi ──────────►│             │
                        │    ESP32    ├──► WiFi 魔术包（WoWLAN）─┐
  手机（外面）           │             │                          ├──► 睡眠中的电脑
    └── MQTT/HTTP ─────►│             ├──► 有线 魔术包（WoL）────┘
                        └─────────────┘
```

---

## 目录

- [特性](#特性)
- [硬件要求](#硬件要求)
- [快速开始](#快速开始)
- [三种用法](#三种用法)
- [两套界面](#两套界面)
- [远程唤醒详解](#远程唤醒详解)
- [工作原理](#工作原理)
- [HTTP 接口](#http-接口)
- [辅助脚本](#辅助脚本)
- [睡眠工具](#睡眠工具-sleep-tool)
- [故障排查](#故障排查)
- [项目结构](#项目结构)
- [已知限制](#已知限制)
- [设计决策](#设计决策为什么不用-xxx)
- [License](#license)

---

## 特性

| | |
|---|---|
| 🌐 **网页控制台** | 手机打开就用，可「添加到主屏幕」变成 App 图标 |
| 📡 **远程唤醒** | 人在外面也能叫醒：MQTT 推送（1 秒内）或 ntfy（2-4 秒） |
| 🎨 **两套界面** | 简单视图（太阳/月亮隐喻，一眼看懂）/ 开发者视图（完整技术细节） |
| 👀 **实时状态** | 电脑醒着还是睡着，页面持续显示，不用点按钮也知道 |
| 📊 **实时进度** | 发包分 4 阶段，能看到发了多少、走到哪步、有没有失败 |
| 📝 **设备端日志** | 每次触发的来源、耗时、失败数都记录，出问题能查 |
| 📶 **双网卡同时打** | WiFi 魔术包 + 有线魔术包，谁醒算谁的 |
| ⚡ **不阻塞** | 发包期间网页照常响应，不会卡死 |

---

## 硬件要求

| 项目 | 说明 |
|---|---|
| 开发板 | ESP32-WROOM-32（或兼容的 ESP32 DevKit） |
| 供电 | USB 5V / 1A 以上 |
| 路由器 | 2.4GHz WiFi（ESP32 不支持 5G） |
| 目标电脑 | 支持 WoL / WoWLAN，且 BIOS 里已开启 |

### ⚠️ 供电：请用独立充电器，不要插电脑 USB

这是最容易忽略、但影响最大的一个点。

```
❌ 插电脑 USB  →  电脑关机/断电时 ESP32 也断电  →  远程唤醒失效
✅ 插充电器    →  电脑睡多久都无所谓，ESP32 一直在线等指令
```

ESP32 本身功耗很低（约 0.5W），用任意手机充电头即可。

> 只在「白天用完就关机」的场景下插电脑 USB 也行，但那样远程唤醒只在电脑睡眠时有效，
> 彻底关机后就唤不醒了。

### 别买错型号

ESP32-WROOM-32 **没有 USB OTG**，无法模拟 USB 键鼠来唤醒电脑
（有原生 USB OTG 的是 ESP32-S2 / S3 / C3）。本项目走的是网络唤醒这条路，
不需要那些型号。

---

## 快速开始

### 1. 配置

编辑 [`firmware/include/config.h`](firmware/include/config.h)，**必改**的几项：

```c
// WiFi（必须填 2.4G 那个 SSID）
#define WIFI_SSID   "YOUR_WIFI_SSID"
#define WIFI_PASS   "YOUR_WIFI_PASSWORD"

// 目标电脑的两块网卡 MAC（查法见文件内注释）
#define TARGET_MAC_WIFI     {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0x01}
#define TARGET_MAC_ETH      {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0x02}

// 目标电脑 IP（用于单播和在线状态探测）
#define TARGET_IP           "192.168.1.100"
#define TARGET_IP_ALT       "192.168.1.101"
```

查网卡 MAC：

```powershell
Get-NetAdapter | Select-Object Name, MacAddress
```

> 只有一块网卡？把另一个 MAC 也填成同一个即可，不影响。

**远程唤醒是可选功能**，想用再填 `MQTT_*` / `NTFY_*` 那几项，
详见 [远程唤醒详解](#远程唤醒详解)。不填也不影响局域网使用。

### 2. 烧录

```bash
cd firmware
pio run -e esp32dev-wol -t upload --upload-port COM3
```

或用脚本（会自动找 PlatformIO 位置）：

```powershell
.\windows\flash.ps1 -Port COM3
```

烧完后串口会打印访问地址：

```
[wifi] OK  ip=192.168.1.50  rssi=-58  ch=10
=================================================
  浏览器打开:  http://192.168.1.50/
=================================================
```

> ESP32 的 IP 是 DHCP 分配的，**建议在路由器里给它绑定静态 IP**。
> 当前 IP 随时可查：`curl http://192.168.1.50/stats`

### 3. 开启电脑的唤醒功能

Windows 上跑一次（需要管理员权限）：

```powershell
.\windows\0-set-wake-config.bat
```

它会做四件事：

1. 两块网卡开启魔术包唤醒（`*WakeOnMagicPacket = 1`）
2. 关闭 `WakeOnPattern` —— 否则局域网广播会把电脑从睡眠里吵醒
3. 清掉 `PnPCapabilities` 的禁止唤醒位
4. 把网卡加入系统唤醒列表

**幂等，可反复跑。** 支持 `-Check` 只看不改、`-Rollback` 还原。

### 4. 用

手机连同一个 WiFi，打开 `http://192.168.1.50/`，点那个大圆按钮。

---

## 三种用法

| 场景 | 怎么用 | 延迟 |
|---|---|---|
| **在家** | 手机浏览器打开 `http://<ESP32_IP>/` | 即时 |
| **在外面** | MQTT 客户端发消息 / iOS 快捷指令 | 1-4 秒 |
| **调试** | 串口输入 `wake`，或局域网发 UDP 到 9329 | 即时 |

远程唤醒的详细配置见下一节。

---

## 两套界面

### 简单视图 `/` —— 日常使用

一个隐喻解决「看不懂」的问题：**太阳 = 电脑醒着，月亮 = 电脑睡着。**

| 状态 | 表现 |
|---|---|
| 电脑没有响应 | 深色夜空 + 星空 + 月亮 + 飘动的 `z z z` → 按钮「叫醒电脑」 |
| 电脑醒着 | 白色日间 + 太阳 + 旋转光芒 → 按钮「再叫一次」 |
| 正在发包 | 月亮周围绿色光晕扩散 + 按钮内进度条「已发出 32 / 52 个信号」 |
| 结果 | ✅ 已成功叫醒 / ⚠️ 信号发完但没醒 / ❌ 发送失败，配色区分 |

底部还会显示「唤醒器在线 · 可远程唤醒」，一眼看出远程通道通不通。

### 开发者视图 `/dev` —— 排查问题

深色终端风，包含：

- **设备**：IP / RSSI / uptime / 累计轮数
- **目标机**：在线状态（含命中的 TCP 探测端口）、状态持续秒数
- **远程通道**：MQTT 和 ntfy 各自的在线状态与消息计数
- **本轮任务**：发包进度条 + 四阶段流水线高亮（当前阶段有扫描动效）
- **上一次结果**：成功/失败包数、触发来源、距今
- **设备端日志**：带时间戳和颜色分级

两页都支持点按钮触发，右上角互相跳转。

> 页面源码在 `src/pages.h`，以 C++ 原始字符串内嵌。
> 改之前注意：**ESP32 没有外网，页面必须完全自包含** —— 不能引 CDN、
> 外部字体、图标文件。所有动效都用纯 CSS（`transform`/`opacity` 走合成层）。

---

## 远程唤醒详解

局域网唤醒只能在家用。出门在外怎么办？

### 为什么不做端口映射 / 动态 DNS

| 方案 | 为什么不行 |
|---|---|
| 端口映射到 ESP32 | 需要公网 IP 且路由器允许，大多数宽带是 CGNAT；暴露设备到公网也有风险 |
| 动态 DNS + 端口映射 | 同上，且要维护 |
| 自建服务器中转 | 要一台服务器，违背「零成本」的初衷 |

核心思路：**不让外部访问 ESP32，而是让 ESP32 主动往外连。**
这样完全绕开 NAT，也不用做任何端口映射。

### 两条通道

固件同时支持两条通道，**互不干扰，任一可用就能唤醒**：

| 通道 | 机制 | 实测延迟 | 适合谁 |
|---|---|---|---|
| **MQTT** | 推送（TCP 长连接） | 1 秒内 | 安卓 App、脚本、电脑 |
| **ntfy** | 轮询（HTTP，3 秒一次） | 2-4 秒 | **iOS 快捷指令**（不装任何 App） |

**为什么需要两条**：iOS「快捷指令」只能发 HTTP，**不能建裸 TCP**，
所以发不了 MQTT。想让 iPhone 一键唤醒、不装第三方 App、不付费，
就必须有一条 HTTP 可达的路 —— 那就是 ntfy。

### 配置

```c
// ---- MQTT 通道（推送，最快）----
#define MQTT_ENABLED        1
#define MQTT_HOST           "broker.emqx.io"
#define MQTT_PORT           1883
#define MQTT_TOPIC          "wake/CHANGE_ME_TO_RANDOM_STRING"   // 改！
#define MQTT_TOKEN          "CHANGE_ME_TOO"                     // 改！
#define MQTT_DEFAULT_LOOP   0

// ---- ntfy 通道（HTTP 轮询，给 iOS 快捷指令）----
#define NTFY_ENABLED        1
#define NTFY_HOST           "ntfy.sh"
#define NTFY_TOPIC          "CHANGE_ME_NTFY_TOPIC"              // 改！
#define NTFY_TOKEN          "CHANGE_ME_NTFY_TOKEN"              // 改！
#define NTFY_DEFAULT_LOOP   0
```

> 生成随机串：`openssl rand -hex 8`，或者随便敲一串 12 位以上。
> **四个值（两个 topic + 两个 token）都要改**，它们共同构成访问控制。
> 不想用某条通道就把对应的 `*_ENABLED` 设为 0。

**校验规则（两条通道一致）**：消息内容里**包含** token 就触发，不是必须完全等于。

| 发送内容 | 结果 |
|---|---|
| `你的token` | ✅ 触发 |
| `wake 你的token` | ✅ 触发 |
| `叫醒电脑 你的token` | ✅ 触发 |
| `你的token for=20` | ✅ 触发，且持续发 20 秒 |
| `随便什么文字` | ❌ 拒绝 |
| 空消息 | ❌ 拒绝 |

---

### 通道一：MQTT（推送，最快）

```
你（手机，在外面）
    │ 发布一条消息
    ▼
broker.emqx.io（公共 MQTT 服务器，免费）
    │ 主动推送（不是轮询）
    ▼
ESP32（订阅着某个主题，一直等着）
    │
    ▼
唤醒电脑
```

**这是推送，不是轮询。** ESP32 和 broker 之间是一条 TCP 长连接，
消息到达 broker 后由它主动下发，ESP32 不发起任何查询。

实测延迟（2026-12-09）：

| 环节 | 耗时 |
|---|---|
| TCP 建连到 broker | 215 ms |
| MQTT 握手完成 | 669 ms |
| 消息发布完成 | 674 ms |
| ESP32 收到并开始发包 | < 1 秒 |

#### 配置客户端

任何 MQTT 客户端都可以，参数：

```
服务器    broker.emqx.io
端口      1883
Client ID  随便填，例如 android-wake
用户名    留空
密码      留空
主题      wake/你的MQTT_TOPIC
消息      你的MQTT_TOKEN
```

#### 命令行测试

仓库里带了一个零依赖的最小实现（手写 MQTT 报文，不需要装任何库）：

```powershell
.\windows\send-mqtt-wake.ps1 -Topic "wake/你的随机串" -Token "你的token"
```

---

### 通道二：ntfy（iOS 快捷指令，不用装 App）

```
iPhone 快捷指令
    │ HTTP POST（系统自带动作，不需要任何第三方 App）
    ▼
ntfy.sh（免费，无需注册）
    │ ESP32 每 3 秒拉一次
    ▼
ESP32 → 唤醒电脑
```

**为什么需要这条**：iOS 快捷指令只能发 HTTP 请求，建不了裸 TCP 连接，
所以发不了 MQTT。ntfy 提供了 HTTP 写入 + HTTP 读取，正好补上这一环。

实测延迟（2026-12-10）：

| 环节 | 耗时 |
|---|---|
| HTTP POST 到 ntfy | 344 ms（预热后） |
| ESP32 轮询间隔 | 最坏 3 秒 |
| **端到端** | **2-4 秒** |

#### iOS 快捷指令配置（四步）

**第一步：建快捷指令**

打开「快捷指令」App → 右上角 **+** → 添加动作 → 搜索「**获取 URL 内容**」

**第二步：填参数**

| 字段 | 值 |
|---|---|
| URL | `https://ntfy.sh/你的NTFY_TOPIC` |
| 方法 | `POST` |
| 请求头 | **留空**（不要加任何头） |
| 请求体 | 类型选 **表单**，键 `message`，值 `你的NTFY_TOKEN` |

（点开「显示更多」才能看到「方法」和「请求体」）

> **请求体类型怎么选**：不同 iOS 版本下拉框里的选项不一样。
>
> | 下拉框选项 | 怎么填 | 实测结果 |
> |---|---|---|
> | 有「文本」 | 直接填 token | ✅ 最干净 |
> | 只有「文件/表单/JSON」 | 选**表单**，键 `message`，值 token | ✅ 能用（多 `message=` 前缀） |
> | 选 JSON | — | ⚠️ ntfy 会把整个 JSON 字符串当内容，很脏 |
>
> 表单模式在 ntfy 侧存成 `message=你的token`，多一个前缀但不影响 ——
> 固件用的是「内容包含 token」判断，不是等于。

**第三步：放到桌面**

快捷指令详情页 → 右上角分享图标 → **添加到主屏幕**

现在桌面有个图标，**锁屏都能点，一下唤醒电脑**。

**第四步：验证**

点一次运行，然后访问 `http://<ESP32的IP>/log`：

| 日志里看到 | 含义 | 怎么办 |
|---|---|---|
| `ntfy wake (loop=0)` | ✅ 成功 | 电脑应该已经醒了 |
| `[ntfy] reject (no token): "xxx"` | 消息到了，但内容里没有 token | 检查请求体是不是填到了「请求头」里 |
| 什么都没有 | 消息根本没到 ntfy | 检查 URL（`https://` 和话题名）和「方法」是否 POST |

也可以在 `/dev` 页面看「远程通道 (ntfy)」卡片，`ONLINE · N wake` 里的数字会递增。

#### 进阶：Siri 语音 & 自动化

- **改名字**：把快捷指令命名为「叫醒电脑」，然后说「**嘿 Siri，叫醒电脑**」
- **自动化**：设置「到达某地自动执行」「每天某时自动执行」

---

### 各平台怎么用

#### 安卓

安卓生态开放，商店里搜 `MQTT` 就有大量免费客户端。推荐：

| App | 来源 | 说明 |
|---|---|---|
| **MQTT Explorer** | [GitHub](https://github.com/thomasnordquist/MQTT-Explorer)（CC-BY-4.0，4.1k★） | 功能最全，可查可发 |
| **Home Assistant** | [GitHub](https://github.com/home-assistant/android)（Apache-2.0，4.1k★） | 完整智能家居平台 |
| **IoT MQTT Panel** | Google Play（免费） | 可做成按钮面板，适合天天用 |

> 想要完全开源的方案，用 **F-Droid** 搜索 `MQTT`，能装到不带追踪的纯开源客户端。

#### iOS

| 方式 | 要不要装 App | 要不要付费 | 延迟 |
|---|---|---|---|
| **快捷指令 + ntfy** | ❌ 不用 | ❌ 免费 | 2-4 秒 |
| MQTT 客户端 App | ✅ 要 | 多数免费 | 1 秒内 |

**推荐用快捷指令 + ntfy** —— 系统自带，不装任何第三方 App，完全免费。

如果就想用 MQTT（更快），App Store 中国区实测能搜到这些免费客户端：

| App | 开发者 | 备注 |
|---|---|---|
| **EasyMQTT** | Luca Kaufmann | 4.5★，支持 Siri 快捷指令 |
| **MQTTool** | Brent Petit | 极简 |
| **IoT MQTT Panel** | Rahul Kundu | 可做按钮面板 |
| **MQTT 连接调试助手** | 小玲 王 | 中文界面 |

> 注意：EasyMQTT 的「Siri 快捷指令」功能可能需要内购解锁。
> 要完全免费且不想折腾，直接用上面的 ntfy 方案。

#### 电脑 / 命令行

```powershell
# MQTT 通道
.\windows\send-mqtt-wake.ps1 -Topic "wake/你的随机串" -Token "你的token"

# ntfy 通道（模拟 iOS 快捷指令）
Invoke-WebRequest "https://ntfy.sh/你的NTFY_TOPIC" -Method POST -Body "你的NTFY_TOKEN"
```

#### 浏览器（任何设备）

把这个地址存成书签，任何设备的浏览器都能一键唤醒：

```
https://ntfy.sh/你的NTFY_TOPIC/publish?message=你的NTFY_TOKEN
```

---

### 安全说明

公共 broker / 公共 ntfy 上**任何人都能订阅任何话题**，所以做了两层防护：

1. **话题名要够随机** —— 它本身就是第一道密码（用 `openssl rand -hex 8` 生成）
2. **消息必须带 token** —— 第二道防护，即使话题泄露也挡得住
3. **ESP32 端不存任何账号密码** —— 连 broker 用的是匿名，没有凭据可偷

实测：发一条不带 token 的消息，ESP32 记下消息但不执行唤醒
（`msgs` 增加、`count` 不变）。

---

### 可靠性

| 场景 | 表现 |
|---|---|
| 路由器重启 | ESP32 自动重连 WiFi，然后自动重连 MQTT（5 秒间隔重试） |
| broker 短暂不可用 | 同上，恢复后自动续上 |
| **MQTT 半开连接** | 每 25 秒做一次双向心跳（向 `<topic>/hb` 发一条并等回环），连续 2 轮收不到就强制重连 |
| 断线期间发的 MQTT 消息 | **会丢**（QoS 0 不持久化）。重要场景可改 QoS 1 + 保留消息 |
| ntfy 消息 | 服务端会保留一段时间（默认 12 小时），ESP32 重启后也能补收 |
| 怎么看状态 | `/dev` 页面的「远程通道」卡片，或串口 `mqtt` 命令 |

> **两个已修复的坑，改代码时别踩回去**
>
> **1. MQTT 半开连接**：`PubSubClient::connected()` 只检查本地 socket，
> 不问 broker。TCP 早死了它还以为在线 —— 症状是「状态显示已连接但消息收不到」。
> 所以加了应用层双向心跳。
>
> **2. ntfy 阻塞发包**：`HTTPClient::GET()` 是同步阻塞的（TLS + 等响应
> 最坏 4 秒）。插进发包过程会把 52 包从 1.3 秒拖到 50 秒以上，电脑根本
> 来不及醒。所以固件里是 `ntfywake::poll(g_job.active)`，发包期间跳过轮询。

---

## 工作原理

### 唤醒时发什么

每次触发按顺序发 **52 个包，约 1.3 秒**：

| 阶段 | 内容 | 包数 |
|---|---|---|
| `wifi-broadcast` | WiFi 网卡魔术包 → 全局广播 + 子网广播 × 端口 9,7 × 4 次 | 16 |
| `eth-broadcast` | 有线网卡魔术包 → 同上 | 16 |
| `unicast` | 两块网卡 → 目标 IP 单播（顺便焐热 ARP 缓存） | 16 |
| `probe` | UDP 模式探测（NetBIOS / mDNS / SSDP） | 4 |

魔术包本身是 102 字节：6 字节 `FF` + 目标 MAC 重复 16 次。

**发包是分步任务** —— 每次 `loop()` 只发 1 包、按 24ms 节流。
这样发包期间 Web 服务照常响应，页面才看得到真实进度。
如果一次性发完，整轮会挤在 0.7 秒内，网页根本来不及渲染。

### 怎么判断电脑在线

这一块踩过的坑最多，值得单独说。

**最初用 ARP 判断，结果是「电脑明明睡着了，页面一直显示醒着」。**

根因是网卡的 **ARP Offload**（`*PMARPOffload`）。电脑进 S3 后网卡并没有
完全断电，它会**代替系统应答 ARP 请求** —— 这正是它设计上要做的事，
好让局域网里其它设备在睡眠期间还能找到这台机器。所以 ARP 探测永远成功，
这个判断方法从根本上就失效了。

**最终方案：TCP 应用层探测。** 向目标机的 Windows 服务端口发起连接，
真连上才算醒。`*PMNSOffload` 只代理 NetBIOS 名字查询（UDP 137），
不代理 TCP 三次握手，所以睡眠时连接会超时 —— 区分度很好。

实测（同一台机器）：

```
电脑醒着：  5040 = 连通      → 页面显示「醒着」
电脑睡眠：  5040 = 超时      → 1.5 秒内切换成「没有响应」
唤醒之后：  5040 = 连通      → 0.2 秒内切回「醒着」
```

探测本身也是**非阻塞状态机**，每轮 `loop()` 只试一个端口，
单端口上限 350ms，绝不会把网页拖死。

> **端口要按你自己的机器测。** Windows 的 445 有时只监听 IPv6（`::`），
> ESP32 走 IPv4 连不上；135 可能被防火墙拦入站。用 `/dev` 页面上的
> 「探针结果」可以看到实际命中的是哪个端口，据此调整
> [`ONLINE_PORTS`](firmware/src/main.cpp)。

---

## HTTP 接口

| 路径 | 说明 |
|---|---|
| `GET /` | 简单视图 |
| `GET /dev` | 开发者视图 |
| `POST /wake` | 触发一轮。可选 `?delay=N`（N 秒后开始）、`?for=N`（持续 N 秒循环发） |
| `GET /stats` | JSON：发包进度、上次结果、在线状态、远程通道状态、最近 24 条日志 |
| `GET /log` | 纯文本事件日志 |

串口命令（115200）：

| 命令 | 作用 |
|---|---|
| `wake` | 手动触发一轮 |
| `info` | IP / RSSI / 触发次数 / 运行时间 / BOOT 键状态 |
| `log` | 打印设备端事件日志 |
| `mqtt` | 查看 MQTT 通道状态（连接数、消息数、掉线次数） |
| `scan` | 扫描周边 WiFi |

---

## 辅助脚本

`windows/` 目录下都是 Windows 用的，其他系统可以参考逻辑自己改。

| 脚本 | 作用 |
|---|---|
| `0-set-wake-config.bat` | **一键配置两块网卡的唤醒开关**（管理员） |
| `set-wake-config.ps1` | 上面那个的实际执行体，支持 `-Check` / `-Rollback` |
| `verify-wake.ps1` | 完整验证：抓包 + 进度采样 + 汇总 |
| `watch-magic.py` | 独立抓包，验证魔术包真的到了网络上 |
| `test-wol.ps1` | 端到端测试：睡觉 → 发包 → 看 `powercfg /lastwake` |
| `check-wake-capability.ps1` | 体检：睡眠状态 / 唤醒列表 / 硬件能力位 |
| `show-status.ps1` | 网卡状态速览 |
| `send-wake.ps1` | 从别的机器发 UDP 触发 ESP32 |
| `send-mqtt-wake.ps1` | **从外面发 MQTT 消息触发 ESP32**（零依赖最小实现） |
| `capture-magic.ps1` | 本机抓包验证魔术包格式 |
| `flash.ps1` | 一键烧录 |
| `create-desktop-shortcut.ps1` | 在桌面建三个睡眠快捷方式 |

---

## 睡眠工具 `sleep-tool/`

配套的小工具（C# + WinForms，`.NET Framework` 自带，无需装环境）。

**双击** → 弹出选择窗：立即睡眠 / 5-60 分钟后 / 自定义分钟数。
选完弹**置顶倒计时窗**，显示剩余时间 + 环形进度 + 取消按钮，到点自动睡。

命令行（可直接建快捷方式，跳过选择窗）：

```bat
SleepNow.exe          弹选择窗
SleepNow.exe --now    立即睡眠
SleepNow.exe 5m       5 分钟后睡眠
SleepNow.exe 30s      30 秒后
SleepNow.exe 1h       1 小时后
SleepNow.exe 90       90 秒后（纯数字按秒）

附加参数：
  --hibernate   改为休眠（S4，写硬盘，断电不丢状态）
  --force       忽略其它程序的挂起阻拦（有未保存文档时慎用）
  --dry-run     只打印将要做什么，不真的睡
  --test-fire   倒计时走完只弹提示不真睡（验证流程用）
```

运行 `windows\create-desktop-shortcut.bat` 会在桌面建三个快捷方式：
`Sleep.lnk`（弹窗选择）、`Sleep 5min.lnk`、`Sleep 30min.lnk`。

> **远程桌面下测试注意**：如果装了蒲公英/向日葵/ToDesk 等远程控制软件，
> 它们会阻止系统进入 S3，改成「离开模式」（事件日志里是 `Kernel-Power Id=59`
> 而不是 `Id=42`）。这时倒计时看起来"跑完了但没睡"，其实是远程软件的拦截，
> 不是本工具的 bug。用 `--test-fire` 可以单独验证倒计时逻辑。

重新编译：

```bat
cd sleep-tool
build.bat
```

> 实现细节：倒计时用「目标时间戳 - 当前时间」计算，不是递减计数器，
> 这样系统时间被调整或从睡眠恢复后不会漂移。

---

## 故障排查

### 网页打不开

```bash
curl http://192.168.1.50/stats
```

| 现象 | 原因 |
|---|---|
| 能通 | ESP32 正常，看网页 |
| ping 通但 HTTP 不通 | 路由器开了 AP 隔离，或 ESP32 正在重连 WiFi |
| 都不通 | 接串口看日志，确认 SSID 是 2.4G、密码正确 |

### 网页能点但电脑不醒

1. 看 `/dev` 页面的**事件日志** —— 确认包发出去了、几分之几成功
2. 跑 `.\windows\verify-wake.ps1` 独立抓包，排除 ESP32 自报的假象
3. 跑 `.\windows\set-wake-config.ps1 -Check`，确认两块网卡都是 `Magic=1`
4. 检查 BIOS：`Advanced` → `Power Management` → 开启 `Wake on WLAN` /
   `Wake on LAN` / `Power On By PCI-E` 中任一
5. 用 `test-wol.ps1` 做干净测试，看 `powercfg /lastwake` 的唤醒源

### 电脑刚睡下就被叫醒

`WakeOnPattern` 没关干净，局域网广播在吵它。跑 `set-wake-config.ps1`。

### 页面显示「醒着」但电脑其实睡了

说明还在用 ARP 判断（旧版固件的 bug）。当前固件用 TCP 探测，不会这样。
如果 `/dev` 里「探针结果」显示 `TCP 5040` 却仍判断错误，重新编译烧录一次。

### 怎么确认真的是 ESP32 唤醒的

不要只看「电脑醒了」，要看 `powercfg /lastwake` 记录的**唤醒源**。

识别码：`VEN_8086` = Intel，`DEV_34F0` = 无线网卡，`DEV_34ED` = USB 控制器
（差最后一位，很容易看错）。

**两个会骗人的假阳性**：

1. `类型: 唤醒计时器` —— 是测试脚本自己的兜底定时任务先叫醒的，跟 ESP32 无关
2. 报了 `USB xHCI 控制器` —— Windows 的记账问题，xHCI 是笔记本的通用唤醒代理

**可靠方法：时序对齐。** 把 ESP32 设备端日志（开机毫秒数）换算成墙上时间，
和系统 `Kernel-Power 130/131`（S3 恢复计时）对齐。如果最后一个魔术包发出
与系统恢复在同一秒内，就是真的被包唤醒的。

```powershell
$s = (Invoke-WebRequest 'http://192.168.1.50/stats' -UseBasicParsing).Content | ConvertFrom-Json
$boot = (Get-Date).AddMilliseconds(-$s.uptime)   # ESP32 开机时刻
# 日志里 "123.456 xxx" = 开机后 123.456 秒
$t = $boot.AddSeconds(123).AddMilliseconds(456)
```

---

## 项目结构

```
esp32-wake-pc/
├── firmware/                      ★ 主固件
│   ├── include/config.h           ← 你唯一需要改的文件
│   ├── src/main.cpp               发包状态机、在线探测、事件日志、HTTP 路由
│   ├── src/mqtt_wake.h            远程通道一：MQTT 订阅（推送 + 双向心跳）
│   ├── src/ntfy_wake.h            远程通道二：ntfy 轮询（给 iOS 快捷指令）
│   ├── src/pages.h                两个网页（自包含，无 CDN）
│   └── platformio.ini
├── sleep-tool/                    睡眠工具（立即 / 定时，C# WinForms）
├── windows/                       Windows 辅助脚本
└── archive/                       早期探索，仅存档
    ├── ch9329/                    CH9329 USB 键盘方案（需额外硬件，已放弃）
    │                              芯片手册见沁恒官网：https://www.wch.cn/products/CH9329.html
    └── ble-hid/                   BLE HID 实验（WROOM-32 硬件不支持）
```

---

## 已知限制

| 限制 | 说明 |
|---|---|
| **BOOT 键不一定可靠** | 部分板子接触不良，不要依赖，网页按钮才是主用方式 |
| **唤醒不是 100% 成功** | 取决于 BIOS 设置和网卡驱动，第一次可能需要在 BIOS 里手动开启 |
| **局域网无认证** | 同网段内任何人都能访问网页触发。远程通道有双层防护，局域网这条没有 |
| **MQTT 断线期间消息会丢** | QoS 0 不持久化。需要「必定送达」就改 QoS 1 + 去重 |
| **ntfy 延迟 2-4 秒** | 3 秒轮询 + 网络往返。为「iOS 不装 App」场景准备，介意就用 MQTT |
| **ntfy.sh 是国外服务** | 首次握手稍慢（约 1-2 秒），预热后 POST 只要 344ms |
| **ESP32 断电就失去远程能力** | 所以要用独立充电器供电，别插电脑 USB |

---

## 设计决策：为什么不用 XXX

调研时实测了多种方案，数据供参考：

| 方案 | 机制 | 实测延迟 | 结论 |
|---|---|---|---|
| **MQTT** | 推送 | **1 秒内** | ✅ **采用**：最快，零成本，无需公网 IP |
| **ntfy.sh** | 轮询 / 流式 | 2-4 秒 | ✅ **采用**：HTTP 可达，给 iOS 用 |
| GitHub raw 轮询 | 轮询 | 500ms + 轮询周期 | 可用，但写入需要 token |
| DNS TXT | 轮询 | ~120ms | 最快，但需要自己的域名 |
| Bark | 单向 APNs 推送 | — | ❌ 只能推到手机，`api.day.app` 无历史消息接口 |
| 企业微信 / 钉钉 / 飞书机器人 | HTTP 写入 | 108-198ms | ❌ 只推给 App，不提供读取接口 |
| 端口映射 / DDNS | 直连 | 最低 | ❌ 出口 IP 实测是共享网关（CGNAT） |
| 公共 MQTT broker 的 REST API | HTTP | — | ❌ 端口 18083 不开放，返回 HTML 兜底页 |

**为什么不只用一个**：MQTT 最快但 iOS 快捷指令发不了；ntfy 慢一点但 HTTP 可达。
两条并存，覆盖所有平台，成本为零。

### 硬件层面否决的方案

| 方案 | 为什么不行 |
|---|---|
| ESP32 模拟 USB 键鼠 | WROOM-32 没有 USB OTG 控制器，物理上做不到 |
| CH9329 外接 USB 键盘芯片 | 需额外硬件（约 25 元）+ 3 根杜邦线，违背零成本 |
| BLE HID 键盘 | WROOM-32 的蓝牙适配器不支持从 S3 唤醒 |
| 射频模拟无线鼠标 | 需要专用射频芯片和协议逆向，成本远高于收益 |

---

## 参考与致谢

- [PlatformIO](https://platformio.org/) — 构建工具
- [Wake-on-LAN 规范](https://en.wikipedia.org/wiki/Wake-on-LAN) — 魔术包格式
- [EMQX](https://www.emqx.io/) — 免费公共 MQTT broker
- [ntfy](https://ntfy.sh/) — 免费 HTTP 推送服务

---

## License

MIT
