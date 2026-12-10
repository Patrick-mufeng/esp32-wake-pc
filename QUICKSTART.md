# 5 分钟上手

这是给「刚 clone 下来、还没搞明白怎么用」的人看的最短路径。
完整说明在 [README.md](README.md)。

**核心卖点：烧录一次通用固件，之后所有配置都在手机网页上填，不用改代码。**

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

## 第二步：烧录（不用改任何代码）

```powershell
.\windows\flash.ps1 -Port COM3
```

> **COM 口号怎么找**：设备管理器 → 端口(COM 和 LPT) → 找 `USB-SERIAL CH340` 那个。
> 没装驱动的话会显示黄色感叹号，装一下 CH340 驱动。

或用 PlatformIO 命令行：

```bash
cd firmware
pio run -e esp32dev-wol -t upload --upload-port COM3
```

**烧的就是仓库里这份通用固件。** 里面没有任何个人配置，所有参数后面在网页上填。

---

## 第三步：手机配网（第一次用）

烧完 ESP32 会自动开一个热点 —— 因为出厂配置是空的。

**手机操作：**

1. 打开 WiFi 设置，找到并连接：

   ```
   热点名：ESP32-Wake-Setup
   密码：  12345678
   ```

   > 手机会提示「无互联网连接」，选**保持连接**（Android）或**继续使用**（iOS）

2. 浏览器打开：

   **http://192.168.4.1/config**

   > ⚠️ 这个地址**只在能搜到 `ESP32-Wake-Setup` 热点时有效**。
   > 一旦配好网，设备就连你家 WiFi 了，这个地址会失效。
   > 那时候要用 `http://<ESP32的IP>/config`（见第四步）

3. 填这几项：

   | 字段 | 填什么 |
   |---|---|
   | WiFi 名称 | 你家 2.4G 的 SSID（**不要填 5G**） |
   | WiFi 密码 | 对应密码 |
   | WiFi 网卡 MAC | 目标电脑的网卡 MAC（下面教怎么查） |
   | 有线网卡 MAC | 有就填，没有留空 |
   | 目标 IP | 目标电脑的局域网 IP |

4. 点「**保存并重启**」

5. ESP32 重启后会连上你家 WiFi，配网结束。

**怎么查 MAC 和 IP**（在目标电脑上跑）：

```powershell
Get-NetAdapter | Select-Object Name, MacAddress, Status
Get-NetIPAddress -AddressFamily IPv4 | Where-Object { $_.IPAddress -like '192.168.*' }
```

输出类似：

```
Name      MacAddress          Status
----      ----------          ------
以太网     AA-BB-CC-DD-EE-02   Up
WLAN      AA-BB-CC-DD-EE-01   Disconnected

IPAddress       InterfaceAlias
---------       --------------
192.168.1.100   以太网
```

填到网页里时，MAC 可以写 `AA:BB:CC:DD:EE:01` 或 `AA-BB-CC-DD-EE-01`，两种都认。

> **只有一块网卡？** 只填 WiFi 网卡 MAC 就行，有线留空。

---

## 第四步：找到 ESP32 的新 IP

配完网后它连到你家 WiFi，IP 由路由器分配。三种查法：

| 方法 | 怎么做 |
|---|---|
| **路由器后台**（最快） | 登录路由器管理页，看设备列表，找名字带 ESP32 的 |
| **串口日志** | 接 USB 打开串口助手（115200），会打印 `[wifi] OK ip=192.168.x.x` |
| **直接试** | 有些路由器支持 `http://esp32-wake-setup/`（mDNS） |

> **强烈建议**在路由器里给它绑定**静态 IP**，否则重启后 IP 会变，你就找不到它了。

---

## 第五步：开启电脑的唤醒功能

在**目标电脑**上跑（右键 → 以管理员身份运行）：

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
2. 浏览器打开 `http://<ESP32的IP>/`
3. 点那个大圆按钮

**电脑应该就醒了。** 页面上的月亮会变成太阳。

---

## 如果没醒

按这个顺序查：

### 1. ESP32 活着吗

```powershell
curl http://<ESP32的IP>/stats
```

能返回 JSON 就正常。

### 2. 包发出去了吗

打开 `http://<ESP32的IP>/dev`，看「本轮唤醒任务」：

- `52 / 52` 且 `失败 0` → 包发成功了，问题在电脑侧
- 有失败 → 网络问题

### 3. 是不是 BIOS 没开

这是最常见的原因。重启电脑，开机时连按 **F10**（HP）或 **Del/F2**（其他品牌），
进 `Advanced` → `Power Management`，把下面任一项设为 **Enabled**：

- `Wake on WLAN`
- `Wake on LAN`
- `Power On By PCI-E`

### 4. 配置对吗

打开 `http://<ESP32的IP>/config` 检查：

- MAC 地址填对了吗（和 `Get-NetAdapter` 的输出对比）
- IP 填对了吗
- WiFi 是 2.4G 的吗

### 5. 看是不是真的被 ESP32 唤醒的

```powershell
powercfg /lastwake
```

看「友好名称」是不是你的网卡。

> ⚠️ 如果显示 `类型: 唤醒计时器`，那是别的定时任务叫醒的，不是 ESP32。
> 如果显示 `USB xHCI 控制器`，那是 Windows 的记账问题（详见 README）。

### 6. 想重新配网

两种办法：

- **网页**：打开 `/config` → 点「恢复出厂设置」
- **串口**：接 USB，发 `reset` 命令

然后重新连 `ESP32-Wake-Setup` 热点。

---

## 接下来

**想让电脑一直能被远程唤醒？**

把 ESP32 从电脑 USB 拔下来，插到手机充电器上。
否则电脑关机时 ESP32 也没电了，远程唤醒就失效。

**想在外面也能唤醒？**

打开 `/config`，填 MQTT 或 ntfy 那两组：

- **安卓**：装个 MQTT 客户端，1 秒内（需要填 MQTT 那组）
- **iOS**：用系统自带的快捷指令 + ntfy，2-4 秒，不用装 App

详细步骤看 [README 的「远程唤醒详解」](README.md#远程唤醒详解)。

**想定时睡眠？**

```powershell
.\sleep-tool\bin\SleepNow.exe
```

双击弹窗选时长，或者 `SleepNow.exe 30m` 直接 30 分钟后睡。

---

## 常见困惑

**Q: 配置存哪？刷固件会丢吗？**
A: 存在芯片 Flash 的 NVS 分区。**掉电不丢，重刷固件也不丢**。
只有点「恢复出厂设置」或烧录时选了「擦除整个 flash」才会清空。

**Q: ESP32 的 IP 会变吗？**
A: 会（DHCP）。建议在路由器里绑定静态 IP，否则重启后找不到。
如果 IP 变了又没绑定，接串口看日志能查到新 IP。

**Q: 一定要用 Windows 电脑吗？**
A: 目标机只要求支持 WoL/WoWLAN。但仓库里的辅助脚本是 Windows 的，
Linux/macOS 需要自己改。ESP32 固件本身跨平台。

**Q: 电脑睡眠时 ESP32 还能工作吗？**
A: 能，只要它有自己的电源（插充电器，不是插电脑 USB）。

**Q: 忘记 IP 了怎么办？**
A: 接 USB 看串口日志（115200），或者路由器后台找。
实在找不到就断电重连，开机日志会打印 IP。

**Q: 唤醒不了但我确信配置没错？**
A: 跑 `.\windows\verify-wake.ps1`，它会抓包验证魔术包是否真的发出去了，
并打印每个环节的结果。
