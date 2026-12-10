# 5 分钟上手

这是给「刚 clone 下来、还没搞明白怎么用」的人看的最短路径。
完整说明在 [README.md](README.md)。

---

## 你需要准备什么

| 东西 | 说明 | 大概价格 |
|---|---|---|
| ESP32-WROOM-32 开发板 | 任意 ESP32 DevKit 都行，**不要买 ESP32-S2/S3**（用不上，见下） | 15-25 元 |
| USB 数据线 | 能传数据的，不是只有充电功能的 | 家里应该有 |
| USB 充电头 | 5V/1A 以上，**最后要用它供电** | 家里应该有 |
| 一台 Windows 电脑 | 要唤醒的目标机 | — |

> 为什么不要 S2/S3：本项目靠网络唤醒，不靠 USB 模拟键鼠。
> WROOM-32 完全够用，而且更便宜。

---

## 第一步：装工具（约 5 分钟）

### 方式 A：命令行（推荐给熟悉终端的人）

```bash
pip install platformio
```

### 方式 B：VS Code 插件（图形界面，更简单）

1. 装 [VS Code](https://code.visualstudio.com/)
2. 在扩展市场搜 `PlatformIO IDE`，安装
3. 装完左侧会出现一个外星人图标，那就是 PlatformIO

---

## 第二步：查你自己的参数（约 2 分钟）

打开 PowerShell，在目标电脑上跑：

```powershell
# 1. 查网卡 MAC
Get-NetAdapter | Select-Object Name, MacAddress, Status

# 2. 查本机 IP
Get-NetIPAddress -AddressFamily IPv4 | Where-Object { $_.IPAddress -like '192.168.*' }
```

把结果记下来，比如：

```
Name       MacAddress          Status
----       ----------          ------
以太网      AA-BB-CC-DD-EE-02   Up
WLAN       AA-BB-CC-DD-EE-01   Disconnected

IPAddress      InterfaceAlias
---------      --------------
192.168.1.100 以太网
```

---

## 第三步：改配置（唯一必改的文件）

打开 `firmware/include/config.h`，改这几行：

```c
#define WIFI_SSID   "你的WiFi名称"        // 必须是 2.4G 的
#define WIFI_PASS   "你的WiFi密码"

#define TARGET_MAC_WIFI     {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0x01}   // 你的 WiFi 网卡
#define TARGET_MAC_ETH      {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0x02}   // 你的有线网卡

#define TARGET_IP           "192.168.1.100"   // 你的电脑 IP
#define TARGET_IP_ALT       ""                 // 只有一块网卡就留空
```

**MAC 地址怎么写**：Windows 显示 `AA-BB-CC-DD-EE-02`（横杠），
代码里要写成 `{0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0x02}`（逗号 + `0x` 前缀）。

> **只有一块网卡？** 把 `TARGET_MAC_WIFI` 和 `TARGET_MAC_ETH` 填成同一个值就行。

**远程唤醒是可选功能**，不填也能用（只在家用）。想用再往后看。

---

## 第四步：烧录（约 1 分钟）

```powershell
.\windows\flash.ps1 -Port COM3
```

> **COM 口号怎么找**：设备管理器 → 端口(COM 和 LPT) → 找 `USB-SERIAL CH340` 那个。
> 没装驱动的话会显示黄色感叹号，装一下 CH340 驱动。

烧完后接串口看日志（115200 波特率），会打印：

```
[wifi] OK  ip=192.168.1.50  rssi=-58  ch=10
=================================================
  浏览器打开:  http://192.168.1.50/
=================================================
```

---

## 第五步：开启电脑的唤醒功能

在目标电脑上跑（**右键 → 以管理员身份运行**）：

```powershell
.\windows\0-set-wake-config.bat
```

会弹 UAC，点「是」。看到这样的输出就算成功：

```
WiFi     WLAN       Magic=1  Pattern=0  OK
有线     以太网      Magic=1  Pattern=0  OK

wake_armed:
  Realtek PCIe GbE Family Controller
  Intel(R) Wireless-AC 9461      ← 新增
```

---

## 第六步：测试

1. 手机连同一个 WiFi
2. 浏览器打开 `http://192.168.1.50/`
3. 点那个大圆按钮

**电脑应该就醒了。** 页面上的月亮会变成太阳。

---

## 如果没醒

按这个顺序查：

### 1. ESP32 活着吗

```powershell
curl http://192.168.1.50/stats
```

能返回 JSON 就正常。

### 2. 包发出去了吗

打开 `http://192.168.1.50/dev`，看「本轮唤醒任务」：

- `52 / 52` 且 `失败 0` → 包发成功了，问题在电脑侧
- 有失败 → 网络问题

### 3. 是不是 BIOS 没开

这是最常见的原因。重启电脑，开机时连按 **F10**（HP）或 **Del/F2**（其他品牌），
进 `Advanced` → `Power Management`，把下面任一项设为 **Enabled**：

- `Wake on WLAN`
- `Wake on LAN`
- `Power On By PCI-E`

### 4. 确认网卡真的在唤醒列表里

```powershell
powercfg /devicequery wake_armed
```

应该能看到你的网卡名字。

### 5. 看是不是真的被 ESP32 唤醒的

```powershell
powercfg /lastwake
```

看「友好名称」是不是你的网卡。

> ⚠️ 如果显示 `类型: 唤醒计时器`，那是别的定时任务叫醒的，不是 ESP32。
> 如果显示 `USB xHCI 控制器`，那是 Windows 的记账问题（详见 README）。

---

## 接下来

**想让电脑一直能被远程唤醒？**

把 ESP32 从电脑 USB 拔下来，插到手机充电器上。否则电脑关机时 ESP32 也没电了。

**想在外面也能唤醒？**

看 [README 的「远程唤醒详解」](README.md#远程唤醒详解)。两条路：

- 安卓：装个 MQTT 客户端，1 秒内
- iOS：用系统自带的快捷指令 + ntfy，2-4 秒，不用装 App

**想定时睡眠？**

```powershell
.\sleep-tool\bin\SleepNow.exe
```

双击弹窗选时长，或者 `SleepNow.exe 30m` 直接 30 分钟后睡。

---

## 常见困惑

**Q: 为什么不用 `prebuilt` 里的固件？**
A: 因为固件里写死了 WiFi 密码、MAC、IP，每个人的都不一样。必须自己编译。

**Q: ESP32 的 IP 会变吗？**
A: 会（DHCP）。建议在路由器里给它绑定静态 IP，否则重启后找不到。

**Q: 一定要用 Windows 电脑吗？**
A: 目标机只要求支持 WoL/WoWLAN。但仓库里的辅助脚本是 Windows 的，
Linux/macOS 需要自己改。ESP32 固件本身跨平台。

**Q: 电脑睡眠时 ESP32 还能工作吗？**
A: 能，只要它有自己的电源（插充电器，不是插电脑 USB）。

**Q: 唤醒不了但我确信配置没错？**
A: 跑 `.\windows\verify-wake.ps1`，它会抓包验证魔术包是否真的发出去了，
并打印每个环节的结果。
