# ESP32 网络唤醒电脑

用一块 ESP32 把睡着的电脑叫醒。手机打开网页点一下，电脑就醒。

**零额外硬件** —— 不需要买模块、不需要焊接、不需要拆机。一块 ESP32 开发板 + 一根 USB 线就够。

```
  手机 ──── WiFi ────► ESP32 ──── 魔术包 ────► 睡眠中的电脑
                              (WiFi + 有线，双路同时发)
```

---

## 特性

- **网页控制台**，手机打开就能用，可「添加到主屏幕」变成 App 图标
- **远程唤醒**：人在外面也能叫醒电脑（MQTT 推送，实测 1 秒内触发）
- **两套界面**：简单视图（一眼看懂）/ 开发者视图（完整技术细节）
- **实时状态**：电脑是醒着还是睡着，页面持续显示，不用点按钮也知道
- **实时进度**：发包分 4 个阶段，页面能看到发了多少、走到哪步、有没有失败
- **设备端事件日志**：每次触发的来源、耗时、失败数都记录，出问题能查
- **双网卡同时打**：WiFi 魔术包（WoWLAN）+ 有线魔术包（WoL），谁醒算谁的
- **不阻塞**：发包期间网页照常响应，不会卡死

---

## 硬件要求

| 项目 | 说明 |
|---|---|
| 开发板 | ESP32-WROOM-32（或兼容的 ESP32 DevKit） |
| 供电 | USB 5V（插电脑或充电器都行） |
| 路由器 | 2.4GHz WiFi（ESP32 不支持 5G） |
| 目标电脑 | 支持 WoL / WoWLAN，且 BIOS 里已开启 |

> **注意**：ESP32-WROOM-32 没有 USB OTG，无法模拟 USB 键鼠来唤醒电脑。
> 有原生 USB OTG 的是 ESP32-S2 / S3 / C3。本项目走的是网络唤醒这条路。

---

## 快速开始

### 1. 配置

编辑 [`firmware/include/config.h`](firmware/include/config.h)：

```c
#define WIFI_SSID   "YOUR_WIFI_SSID"        // 2.4G 的 SSID
#define WIFI_PASS   "YOUR_WIFI_PASSWORD"

// 目标电脑的两块网卡 MAC（查法见文件内注释）
#define TARGET_MAC_WIFI     {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0x01}
#define TARGET_MAC_ETH      {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0x02}

// 目标电脑 IP（用于单播和在线状态探测）
#define TARGET_IP           "192.168.1.100"
#define TARGET_IP_ALT       "192.168.1.101"
```

### 2. 烧录

```bash
cd firmware
pio run -e esp32dev-wol -t upload --upload-port COM3
```

或直接用脚本（会自动找 PlatformIO）：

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

> ESP32 的 IP 是 DHCP 分配的，建议在路由器里给它绑定静态 IP。
> 当前 IP 随时可查：`curl http://192.168.1.50/stats`

### 3. 开启电脑的唤醒功能

Windows 上跑一次（需要管理员权限）：

```powershell
.\windows\0-set-wake-config.bat
```

它会做：两块网卡开启魔术包唤醒、关闭会被广播误唤醒的 Pattern 匹配、
把网卡加入系统唤醒列表。**幂等，可反复跑**，支持 `-Check` 只看不改、
`-Rollback` 还原。

### 4. 用

手机连同一个 WiFi，打开 `http://192.168.1.50/`，点那个大圆按钮。

---

## 两套界面

### 简单视图 `/` —— 给日常使用

一个隐喻解决「看不懂」的问题：**太阳 = 电脑醒着，月亮 = 电脑睡着**。

| 状态 | 表现 |
|---|---|
| 电脑没有响应 | 深色夜空 + 星空 + 月亮 + 飘动的 `z z z` → 按钮「叫醒电脑」 |
| 电脑醒着 | 白色日间 + 太阳 + 旋转光芒 → 按钮「再叫一次」 |
| 正在发包 | 月亮周围绿色光晕扩散 + 按钮内进度条「已发出 32 / 52 个信号」 |
| 结果 | ✅ 已成功叫醒 / ⚠️ 信号发完但没醒 / ❌ 发送失败，配色区分 |

全程纯 CSS 动效，不依赖任何外部资源（ESP32 没有外网）。

### 开发者视图 `/dev` —— 给排查问题

深色终端风，包含：设备状态（IP / RSSI / uptime / 累计轮数）、
目标机在线状态（含命中的探测端口）、四阶段流水线高亮、上次结果表、
带时间戳和颜色分级的事件日志。

两页都支持点按钮触发，右上角互相跳转。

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

> 端口选择要按你自己的机器测。Windows 的 445 有时只监听 IPv6（`::`），
> ESP32 走 IPv4 连不上；135 可能被防火墙拦入站。用 `/dev` 页面上的
> 「探针结果」可以看到实际命中的是哪个端口，据此调整
> [`ONLINE_PORTS`](firmware/src/main.cpp)。

---

## 远程唤醒（人在外面）

局域网唤醒只能在家用。出门在外怎么办？

### 为什么不做端口映射 / 动态 DNS

| 方案 | 为什么不行 |
|---|---|
| 端口映射到 ESP32 | 需要公网 IP 且路由器允许，大多数宽带是 CGNAT；暴露 ESP32 到公网也有风险 |
| 动态 DNS + 端口映射 | 同上，且要维护 |
| 自建服务器中转 | 要一台服务器，违背「零成本」 |

### 采用的方案：MQTT 推送

```
你（手机，在外面）
    │ 发布一条消息
    ▼
broker.emqx.io（公共 MQTT 服务器，免费）
    │ ① 主动推送（不是轮询）
    ▼
ESP32（订阅着某个主题，一直等着）
    │
    ▼
唤醒电脑
```

**这是推送，不是轮询。** ESP32 和 broker 之间是一条 TCP 长连接，
消息到达 broker 后由它主动下发。ESP32 不发起任何查询。

**实测延迟（2026-12-09）**：

| 环节 | 耗时 |
|---|---|
| TCP 建连到 broker | 215 ms |
| MQTT 握手完成 | 669 ms |
| 消息发布完成 | 674 ms |
| ESP32 收到并开始发包 | < 1 秒 |

### 配置

编辑 `firmware/include/config.h`：

```c
#define MQTT_ENABLED        1
#define MQTT_HOST           "broker.emqx.io"
#define MQTT_PORT           1883

// 主题名：改成你自己的随机串，别用 wake/pc 这种
#define MQTT_TOPIC          "wake/CHANGE_ME_TO_RANDOM_STRING"

// 校验串：消息内容必须包含它才执行唤醒
#define MQTT_TOKEN          "CHANGE_ME_TOO"

// 收到消息后默认循环发包的秒数（0 = 单次爆发）
#define MQTT_DEFAULT_LOOP   0
```

> 生成随机串：`openssl rand -hex 12` 或随便敲一串 16 位以上。  
> 主题名和 token 都改掉，两者一起构成访问控制。

### 怎么发消息

**手机装 MQTT 客户端**（推荐，一次配置长期用）：

| App | 平台 | 说明 |
|---|---|---|
| MQTTX | iOS / Android | 官方客户端，能保存连接配置 |
| EasyMQTT | iOS | 极简，可配合快捷指令 |
| IoT MQTT Panel | Android | 可做成按钮面板 |

配置：服务器 `broker.emqx.io`，端口 `1883`，无认证，
然后往你的主题发布一条内容为 `<你的token>` 的文本。

**命令行测试**（仓库里带了一个最小实现，不需要装任何库）：

```powershell
.\windows\send-mqtt-wake.ps1 -Topic "wake/你的随机串" -Token "你的token"
```

**支持在消息里指定循环时长**：

```
mytoken for=20      → 唤醒并持续发 20 秒
```

### 安全说明

公共 broker 上**任何人都能订阅任何主题**，所以：

1. **主题名要够随机** —— 它本身就是第一道密码
2. **消息必须带 token** —— 第二道防护，即使主题泄露也挡得住
3. ESP32 端**不存任何账号密码** —— 连 broker 用的是匿名，没有凭据可偷

实测：发一条不带 token 的消息，ESP32 记下消息但不执行唤醒（`msgs` 增加、`count` 不变）。

### 可靠性

| 场景 | 表现 |
|---|---|
| 路由器重启 | ESP32 自动重连 WiFi，然后自动重连 MQTT（5 秒间隔重试） |
| broker 短暂不可用 | 同上，恢复后自动续上 |
| 断线期间发的消息 | **会丢**（QoS 0 不持久化）。重要场景可改 QoS 1 + 保留消息 |
| 怎么看状态 | `/dev` 页面的「远程通道 (MQTT)」卡片，或串口 `mqtt` 命令 |

### 串口诊断

```
mqtt
```
输出：

```
[mqtt] host=broker.emqx.io:1883
[mqtt] topic=wake/xxxx
[mqtt] connected=1 msgs=3 conns=1 drops=0
[mqtt] last="wake mytoken"
```

---

## HTTP 接口

| 路径 | 说明 |
|---|---|
| `GET /` | 简单视图 |
| `GET /dev` | 开发者视图 |
| `POST /wake` | 触发一轮。可选 `?delay=N`（N 秒后开始）、`?for=N`（持续 N 秒循环发） |
| `GET /stats` | JSON：发包进度、上次结果、在线状态、最近 24 条日志 |
| `GET /log` | 纯文本事件日志 |

串口命令（115200）：`wake` / `info` / `log` / `scan`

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
| `create-desktop-shortcut.ps1` | 在桌面建三个睡眠快捷方式（见下） |

### 睡眠工具 `sleep-tool/`

配套的小工具（C# + WinForms，`.NET Framework` 自带，无需装环境）。

**双击** → 弹出选择窗：

```
┌─ 什么时候睡？ ─────────────┐
│  将进入睡眠 (S3)            │
│  ┌──────────┬──────────┐   │
│  │ 5 分钟后  │ 10 分钟后 │   │
│  ├──────────┼──────────┤   │
│  │15 分钟后  │ 30 分钟后 │   │
│  ├──────────┼──────────┤   │
│  │60 分钟后  │          │   │
│  └──────────┴──────────┘   │
│  自定义 [20] 分钟  [开始]   │
│  ┌──────────┬──────────┐   │
│  │ 立即睡眠  │   取消    │   │
│  └──────────┴──────────┘   │
└────────────────────────────┘
```

选完弹**置顶倒计时窗**，显示剩余时间 + 进度条 + 取消按钮，到点自动睡。
倒计时期间随时能反悔。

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

> **远程桌面下测试注意**：如果装了蒲公英/向日葵/ToDesk 等远程控制软件，
> 它们会阻止系统进入 S3，改成「离开模式」（事件日志里是 `Kernel-Power Id=59`
> 而不是 `Id=42`）。这时倒计时看起来"跑完了但没睡"，其实是远程软件的拦截，
> 不是本工具的 bug。用 `--test-fire` 可以单独验证倒计时逻辑。

运行 `windows\create-desktop-shortcut.bat` 会在桌面建三个快捷方式：
`Sleep.lnk`（弹窗选择）、`Sleep 5min.lnk`、`Sleep 30min.lnk`。

重新编译：

```bat
cd sleep-tool
build.bat
```

> 实现细节：倒计时用「目标时间戳 - 当前时间」计算，而不是递减计数器，
> 这样系统时间被调整或从睡眠恢复后不会漂移。窗口标题栏的深色是通过
> `DwmSetWindowAttribute` 实现的，旧系统不支持时静默跳过。

---

## 故障排查

### 网页打不开

```bash
curl http://192.168.1.50/stats
```

- 能通 → ESP32 正常，看网页
- ping 通但 HTTP 不通 → 路由器开了 AP 隔离，或 ESP32 正在重连 WiFi
- 都不通 → 接串口看日志，确认 SSID 是 2.4G、密码正确

### 网页能点但电脑不醒

1. 看 `/dev` 页面的**事件日志** —— 确认包发出去了、几分之几成功
2. 跑 `.\windows\verify-wake.ps1` 独立抓包，排除 ESP32 自报的假象
3. 跑 `.\windows\set-wake-config.ps1 -Check`，确认两块网卡都是 `Magic=1`
4. 检查 BIOS：`Advanced` → `Power Management` → 开启 `Wake on WLAN` /
   `Wake on LAN` / `Power On By PCI-E` 中任一
5. 用 `test-wol.ps1` 做干净测试，看 `powercfg /lastwake` 的唤醒源

### 电脑刚睡下就被叫醒

`WakeOnPattern` 没关干净，局域网广播在吵它。跑 `set-wake-config.ps1`。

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
│   ├── include/config.h           ← 你唯一需要改的文件（含 MQTT 配置）
│   ├── src/main.cpp               发包状态机、在线探测、事件日志、HTTP 路由
│   ├── src/mqtt_wake.h            远程唤醒（MQTT 订阅，非阻塞重连）
│   ├── src/pages.h                两个网页（自包含，无 CDN）
│   └── platformio.ini
├── sleep-tool/                    睡眠工具（可选立即 / 定时，C# WinForms）
├── windows/                       Windows 辅助脚本
└── archive/                       早期探索，仅存档
    ├── ch9329/                    CH9329 USB 键盘方案（需额外硬件，已放弃）
    │                              芯片手册见沁恒官网：https://www.wch.cn/products/CH9329.html
    └── ble-hid/                   BLE HID 实验（WROOM-32 硬件不支持）
```

页面源码在 `src/pages.h`，以 C++ 原始字符串常量内嵌。
改之前注意：**ESP32 没有外网，页面必须完全自包含** ——
不能引 CDN、外部字体、图标文件。所有动效都用纯 CSS
（`transform` / `opacity` 走合成层）。

---

## 已知限制

- **BOOT 键不一定可靠**：部分板子的 BOOT 键接触不良，不要依赖它，
  网页按钮才是主用方式
- **WiFi 必须保持连接**：ESP32 靠 WiFi 通信，路由器重启后需要等它重连
- **唤醒不是 100% 成功**：取决于 BIOS 设置和网卡驱动，第一次可能需要
  在 BIOS 里手动开启相关选项
- **局域网无认证**：同网段内任何人都能访问网页触发唤醒。
  出门在外那条路（MQTT）有主题名 + token 两层防护，局域网这条没有
- **MQTT 断线期间的消息会丢**：QoS 0 不持久化。如果需要「必定送达」，
  改成 QoS 1 并在 ESP32 端做去重（会稍微复杂一些）

---

## 远程唤醒方案对比（为什么选 MQTT）

调研时实测了多种方案，数据供参考（2026-12-09，从本机到各服务）：

| 方案 | 机制 | 实测延迟 | 自建服务 | 备注 |
|---|---|---|---|---|
| **MQTT（本方案）** | **推送** | **1 秒内触发** | 否 | 公共 broker，免费 |
| HTTP 轮询（GitHub raw） | 轮询 | 平均 500ms + 轮询周期 | 否 | 免费，但最坏要等一个周期 |
| ntfy.sh | 轮询 / 流式 | 建连 2.3 秒 | 否 | 国内偏慢 |
| DNS TXT | 轮询 | ~120ms | 否 | 需要自己的域名 |
| 端口映射 / DDNS | 直连 | 最低 | 需公网 IP | 多数宽带是 CGNAT，且暴露设备 |

**结论**：MQTT 是唯一同时满足「推送」「零成本」「无需公网 IP」的方案。

---

## 参考与致谢

- [PlatformIO](https://platformio.org/) — 构建工具
- [Wake-on-LAN 规范](https://en.wikipedia.org/wiki/Wake-on-LAN) — 魔术包格式
- lwIP `etharp` API — ARP 表查询（已弃用，见上文说明）

---

## License

MIT
