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
