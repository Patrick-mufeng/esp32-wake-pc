#pragma once

#define BLE_DEVICE_NAME   "ESP32-WakeKey"

// 板载 BOOT 键（GPIO0，低电平按下）
#define PIN_WAKE_BUTTON   0
// 板载 LED
#define PIN_STATUS_LED    2

// 唤醒按键：F15（HID 0x6A），Windows 里无副作用
#define WAKE_KEYCODE      0x6A

// 连发次数（部分主板第一次报告会被吞）
#define WAKE_REPEAT       2
