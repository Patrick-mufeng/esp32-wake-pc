#pragma once

// ============================================================
//  版本号
// ============================================================
// 语义化版本：主版本.次版本.修订号
//   主版本  不兼容的改动（配置格式变了、API 变了）
//   次版本  新增功能（向后兼容）
//   修订号  修 bug
// 发 release 时同步改这里和 CHANGELOG.md，然后打 git tag。
#define FW_VERSION          "1.0.0"
#define FW_NAME             "ESP32-Wake-Bridge"

// ============================================================
//  出厂默认配置
// ============================================================
//
// 这里的值是「出厂默认」，只在两种情况用到：
//   1. 芯片第一次上电（NVS 里还没有配置）
//   2. 网页点「恢复出厂设置」之后
//
// 平时改配置**不需要动这个文件** —— 烧录后打开网页
// http://<ESP32的IP>/config 直接改，存 NVS，掉电不丢。
//
// 所以别人拿到这个项目，烧录同一份固件就能用，
// 不需要改代码。

// ---- WiFi ----
// ⚠️ 默认留空 → ESP32 开机会进入配网模式：
//    自己开一个热点 "ESP32-Wake-Setup"，手机连上去填 WiFi。
//    这是给「不想改代码」的人用的推荐方式。
#define DEFAULT_WIFI_SSID       ""
#define DEFAULT_WIFI_PASS       ""

// ---- 目标电脑网卡 MAC（格式 AA:BB:CC:DD:EE:FF 或 AA-BB-CC-DD-EE-FF）----
// 留空则必须通过网页 /config 填写，否则唤醒不会生效。
#define DEFAULT_MAC_WIFI        ""
#define DEFAULT_MAC_ETH         ""

// ---- 目标电脑 IP ----
// 用于单播和在线状态探测。留空则只发广播（仍能唤醒，但页面看不出电脑在不在线）。
#define DEFAULT_TARGET_IP       ""
#define DEFAULT_TARGET_IP_ALT   ""

// ---- 远程通道：MQTT（可选）----
#define DEFAULT_MQTT_ENABLED    0
#define DEFAULT_MQTT_HOST       "broker.emqx.io"
#define DEFAULT_MQTT_PORT       1883
#define DEFAULT_MQTT_TOPIC      ""
#define DEFAULT_MQTT_TOKEN      ""

// ---- 远程通道：ntfy（可选，给 iOS 快捷指令）----
#define DEFAULT_NTFY_ENABLED    0
#define DEFAULT_NTFY_HOST       "ntfy.sh"
#define DEFAULT_NTFY_TOPIC      ""
#define DEFAULT_NTFY_TOKEN      ""

// ---- 行为 ----
#define DEFAULT_UDP_PORT        9329
#define DEFAULT_SEND_REPEAT     4

// ============================================================
//  硬件相关（改这些要重新编译）
// ============================================================

// 板载 BOOT 键（部分板子接触不良，不依赖它）
#define PIN_WAKE_BUTTON         0
// 板载 LED
#define PIN_STATUS_LED          2

// 额外发 UDP 模式匹配探测（NetBIOS/mDNS/SSDP）
#define ENABLE_PATTERN_WAKE     1

// 配网热点（WiFi 连不上时自动开启）
#define SETUP_AP_SSID           "ESP32-Wake-Setup"
#define SETUP_AP_PASS           "12345678"   // 至少 8 位；改成 "" 则是开放热点
