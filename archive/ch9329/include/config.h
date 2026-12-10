#pragma once

// ===================== 功能开关 =====================
// 1 = 启用 WiFi + UDP 远程触发（需要填 SSID/密码）
// 0 = 只靠板载 BOOT 键触发（默认，开箱即用，不依赖网络）
// 也可以在 platformio.ini 里用 -DENABLE_WIFI=1 覆盖
#ifndef ENABLE_WIFI
#define ENABLE_WIFI     0
#endif

// ===================== WiFi（仅 ENABLE_WIFI=1 时使用）=====================
#define WIFI_SSID   "YOUR_WIFI_SSID"
#define WIFI_PASS   "YOUR_WIFI_PASSWORD"

// ===================== 引脚 =====================
// CH9329 串口（接 ESP32 的 UART2）
#define PIN_CH9329_RX   16   // ESP32 接收 <- CH9329 TXD
#define PIN_CH9329_TX   17   // ESP32 发送 -> CH9329 RXD
#define CH9329_BAUD     9600 // CH9329 出厂默认 9600 8N1

// 板载 BOOT 键（GPIO0，低电平按下）手动触发唤醒
#define PIN_WAKE_BUTTON 0
// 板载 LED
#define PIN_STATUS_LED  2

// ===================== 网络 =====================
#define UDP_PORT        9329  // 收到任意 UDP 包即触发（内容 "WAKE" 时同时补发 WoL）

// ===================== 目标电脑 =====================
// WoL 备用通道用的网卡 MAC（不是 WiFi MAC）
#define TARGET_MAC      {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0x02}
#define TARGET_IP       "192.168.1.100"   // 仅用于打印，实际走广播

// ===================== 唤醒动作 =====================
// F15（HID 0x6A）：Windows 里几乎没有副作用，最适合当唤醒键
#define WAKE_KEYCODE    0x6A
// 发送次数（有些主板 USB 唤醒需要连续两次）
#define WAKE_REPEAT     2
