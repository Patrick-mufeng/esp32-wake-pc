#pragma once

// ============================================================
//  WiFi 配置（ESP32 只支持 2.4G，必须填不带 _5G 的那个）
// ============================================================
// ESP32 只能连 2.4GHz。很多路由器同时广播 2.4G 和 5G 两个 SSID，
// 这里要填 2.4G 那个的名字。两个 SSID 通常在同一局域网内，所以
// 手机连 5G、ESP32 连 2.4G 也能互相通信。
//
// ⚠️ 下面的值请在本地改成你自己的，不要提交回仓库。
#define WIFI_SSID   "YOUR_WIFI_SSID"
#define WIFI_PASS   "YOUR_WIFI_PASSWORD"

// ============================================================
//  目标电脑网卡 MAC
// ============================================================
// 两块网卡都发魔术包，谁醒算谁的。
//
// 怎么查 MAC：
//   Windows PowerShell:  Get-NetAdapter | Select-Object Name,MacAddress
//   Linux:               ip link
//   macOS:               ifconfig | grep ether
//
// WiFi 网卡通常更有效（WoWLAN），有线网卡作为备用（WoL）。
#define TARGET_MAC_WIFI     {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0x01}
#define TARGET_MAC_ETH      {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0x02}

// ============================================================
//  目标电脑 IP
// ============================================================
// 用于单播和在线状态探测（TCP 应用层探测，见 src/main.cpp 的说明）。
//
// 一台机器可能有多块网卡、各自从 DHCP 拿不同地址，插拔网线就会换。
// 两个都填，固件会挨个试，任一有响应就认为电脑在线。
// 嫌吵可以把暂时不用的那个留空字符串 ""。
#define TARGET_IP           "192.168.1.100"
#define TARGET_IP_ALT       "192.168.1.101"

// ============================================================
//  触发方式
// ============================================================
#define PIN_WAKE_BUTTON     0      // 板载 BOOT 键（部分板子接触不良，不依赖它）
#define PIN_STATUS_LED      2      // 板载 LED

#define UDP_LISTEN_PORT    9329    // 局域网发 UDP 到此端口即可触发
#define SEND_REPEAT         4      // 每个目标重复发几包（别太多，会拖慢响应）

// 额外发 UDP 模式匹配探测（NetBIOS/mDNS/SSDP）
#define ENABLE_PATTERN_WAKE 1

// ============================================================
//  远程唤醒（MQTT）
// ============================================================
// 让 ESP32 订阅一个 MQTT 主题，你在外面发消息就能唤醒。
// 这是「推送」不是「轮询」：ESP32 和 broker 之间保持一条 TCP 长连接，
// 消息到达 broker 后由它主动推给 ESP32，延迟只取决于网络往返。
//
// 为什么用公共 broker 而不是自建：不需要服务器、不需要域名、免费。
// 实测 broker.emqx.io 建连 275ms，延迟明显好于 HTTP 轮询方案。
//
// ⚠️ 公共 broker 意味着别人也能连上同一个服务器。所以：
//    1. 主题名必须够随机（像密码一样），别用 wake/pc 这种
//    2. 消息内容里再带一个校验串，双层防护
//    改了之后记得重启 ESP32，或用串口命令 mqtt 查看状态。
#define MQTT_ENABLED        1
#define MQTT_HOST           "broker.emqx.io"
#define MQTT_PORT           1883          // 明文端口，不占 TLS 的 RAM
#define MQTT_CLIENT_ID      "esp32-wake-bridge"

// 主题名：请改成你自己的随机串（建议 16 位以上）
#define MQTT_TOPIC          "wake/CHANGE_ME_TO_RANDOM_STRING"

// 校验串：消息内容必须包含它才会执行唤醒
#define MQTT_TOKEN          "CHANGE_ME_TOO"

// 收到任何一条合法消息后，若内容里没有明确时长，默认执行的循环秒数
// （0 = 单次爆发。设成 20 可以让唤醒更可靠）
#define MQTT_DEFAULT_LOOP   0

// ============================================================
//  远程唤醒（ntfy 通道 / 给 iOS 快捷指令用）
// ============================================================
// 为什么还要一条 ntfy：
//   iOS「快捷指令」只能发 HTTP，不能建裸 TCP，所以发不了 MQTT。
//   想让 iPhone 一键唤醒、不装第三方 App、不付费，
//   就需要一条「HTTP 可达」的路。ntfy.sh 免费、无需账号。
//
// 两条通道互不干扰，任一可用就能唤醒：
//   MQTT —— 推送，最快（实测 184ms），给安卓 App / 脚本
//   ntfy —— 轮询（3 秒一次），给 iOS 快捷指令
//
// 实测：ntfy POST 平均 344ms，端到端约 1.1 秒；
//       加上 3 秒轮询间隔，最坏 4 秒左右触发。
//
// iOS 快捷指令里配一次就行：
//   动作   「获取 URL 内容」
//   URL    https://ntfy.sh/<你的 NTFY_TOPIC>
//   方法   POST
//   请求体 <你的 NTFY_TOKEN>
//
// 不想用这条通道就把 NTFY_ENABLED 设为 0。
#define NTFY_ENABLED        1
#define NTFY_HOST           "ntfy.sh"

// 话题名：改成你自己的随机串（和 MQTT 主题故意分开，别共用）
#define NTFY_TOPIC          "CHANGE_ME_NTFY_TOPIC"

// 校验串：消息内容必须包含它才会执行唤醒
#define NTFY_TOKEN          "CHANGE_ME_NTFY_TOKEN"

// 收到后默认循环发包的秒数（0 = 单次爆发）
#define NTFY_DEFAULT_LOOP   0

