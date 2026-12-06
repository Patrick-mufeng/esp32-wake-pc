// ESP32-WROOM-32 电脑唤醒器
//
// 触发方式：
//   1) 按一下开发板上的 BOOT 键
//   2) （可选）WiFi 下收到 UDP 包
//
// 唤醒动作：
//   通过 CH9329 发出 USB 键盘按键（F15），必要时补发 WoL 魔术包。

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include "config.h"
#include "ch9329.h"

#if ENABLE_WIFI
WiFiUDP udp;
#endif

HardwareSerial chSerial(2);   // UART2
CH9329 gKeyboard;

static bool     g_chReady      = false;
static uint32_t g_lastTrigger  = 0;
static uint32_t g_lastBlink    = 0;
static bool     g_ledState     = false;

static const uint8_t TARGET_MAC_BYTES[6] = TARGET_MAC;

// ---------------------------------------------------------------- helpers

static void ledOn()  { digitalWrite(PIN_STATUS_LED, HIGH); }
static void ledOff() { digitalWrite(PIN_STATUS_LED, LOW); }

// 连按两次再补一次鼠标微动：兼容"只认特定报告"和"第一次报告被吞"的主板
static void doWakeAction() {
    Serial.println("[wake] sending HID key report (F15)");

    for (uint8_t i = 0; i < WAKE_REPEAT; i++) {
        if (g_chReady) {
            gKeyboard.keyPress(WAKE_KEYCODE);
            delay(250);
        } else {
            Serial.println("[wake] CH9329 not ready, skip HID");
            break;
        }
    }

    if (g_chReady) {
        gKeyboard.mouseJiggle(2, 0);
        delay(120);
        gKeyboard.mouseJiggle(-2, 0);
    }

#if ENABLE_WIFI
    // 顺手补一包 WoL，支持的话双保险，不支持也无害
    if (WiFi.status() == WL_CONNECTED) {
        uint8_t packet[6 + 16 * 6];
        memset(packet, 0xFF, 6);
        for (uint8_t i = 0; i < 16; i++) {
            memcpy(packet + 6 + i * 6, TARGET_MAC_BYTES, 6);
        }
        IPAddress bcast = WiFi.localIP();
        bcast[3] = 255;
        udp.beginPacket(bcast, 9);
        udp.write(packet, sizeof(packet));
        udp.endPacket();
        Serial.printf("[wake] WoL magic packet -> %s:9\n", bcast.toString().c_str());
    }
#endif

    Serial.println("[wake] done");
}

static void triggerWake(const char *source) {
    const uint32_t now = millis();
    if (now - g_lastTrigger < 1500) return;   // 防抖
    g_lastTrigger = now;

    Serial.printf("[trigger] %s\n", source);
    ledOn();
    doWakeAction();
    ledOff();
    Serial.println("[ready]");
}

// ---------------------------------------------------------------- setup

void setup() {
    Serial.begin(115200);
    delay(200);

    pinMode(PIN_STATUS_LED, OUTPUT);
    pinMode(PIN_WAKE_BUTTON, INPUT_PULLUP);
    ledOff();

    Serial.println();
    Serial.println("=== ESP32 Wake PC (CH9329 HID) ===");

    chSerial.begin(CH9329_BAUD, SERIAL_8N1, PIN_CH9329_RX, PIN_CH9329_TX);
    delay(100);

    gKeyboard.begin(chSerial, CH9329_BAUD);

    // 有些模块出厂被改成 115200，这里自动试一遍
    const uint32_t baudCandidates[] = {CH9329_BAUD, 115200};
    for (uint32_t baud : baudCandidates) {
        if (baud != CH9329_BAUD) {
            chSerial.end();
            chSerial.begin(baud, SERIAL_8N1, PIN_CH9329_RX, PIN_CH9329_TX);
            delay(100);
            gKeyboard.begin(chSerial, baud);
        }
        for (uint8_t attempt = 1; attempt <= 2; attempt++) {
            if (gKeyboard.ping()) {
                g_chReady = true;
                Serial.printf("[ch9329] online @ %u baud (attempt %u)\n", baud, attempt);
                break;
            }
            delay(200);
        }
        if (g_chReady) break;
        Serial.printf("[ch9329] no response @ %u baud\n", baud);
    }

    if (!g_chReady) {
        // 没应答也可能只是串口没接好；仍然让按键流程跑起来，方便排错
        Serial.println("[ch9329] WARNING: no ACK. Check TX/RX wiring and baud.");
    }

#if ENABLE_WIFI
    Serial.printf("[wifi] connecting to %s ...\n", WIFI_SSID);
    WiFi.mode(WIFI_STA);
    WiFi.begin(WIFI_SSID, WIFI_PASS);

    const uint32_t start = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start < 15000) {
        delay(200);
        Serial.print('.');
    }
    Serial.println();

    if (WiFi.status() == WL_CONNECTED) {
        Serial.printf("[wifi] connected, ip=%s\n", WiFi.localIP().toString().c_str());
        udp.begin(UDP_PORT);
        Serial.printf("[udp] listening on %u\n", UDP_PORT);
    } else {
        Serial.println("[wifi] failed, UDP trigger disabled");
    }
#endif

    Serial.println("[ready] press BOOT key to wake the PC");
}

// ---------------------------------------------------------------- loop

void loop() {
    // 板载 BOOT 键：按下为低
    static bool btnWasDown = false;
    const bool btnDown = (digitalRead(PIN_WAKE_BUTTON) == LOW);
    if (btnDown && !btnWasDown) {
        triggerWake("button");
    }
    btnWasDown = btnDown;

#if ENABLE_WIFI
    // UDP 触发
    int packetSize = udp.parsePacket();
    if (packetSize > 0) {
        char buf[32] = {0};
        int len = udp.read(buf, sizeof(buf) - 1);
        if (len > 0) buf[len] = '\0';
        Serial.printf("[udp] %s:%u -> %s\n",
                      udp.remoteIP().toString().c_str(), udp.remotePort(), buf);
        triggerWake("udp");
    }

    // WiFi 掉线重连
    static uint32_t lastWifiCheck = 0;
    if (millis() - lastWifiCheck > 10000) {
        lastWifiCheck = millis();
        if (WiFi.status() != WL_CONNECTED) {
            Serial.println("[wifi] reconnecting...");
            WiFi.reconnect();
        }
    }
#endif

    // 空闲时慢闪，表示活着
    if (millis() - g_lastBlink > 1200) {
        g_lastBlink = millis();
        g_ledState = !g_ledState;
        digitalWrite(PIN_STATUS_LED, g_ledState ? HIGH : LOW);
    }

    delay(10);
}
