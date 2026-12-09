// 远程唤醒：MQTT 订阅
//
// 设计要点（改之前先看）：
//
// 1. **这是推送不是轮询。** ESP32 和 broker 之间是一条 TCP 长连接，
//    消息由 broker 主动下发。ESP32 不发起查询。
//
// 2. **绝不阻塞主循环。** PubSubClient 的 connect() 在断网时可能卡几秒，
//    所以：
//      - 只在「没有正在连接」且「到了重试间隔」时才尝试
//      - 每次 loop 只调一次 mqtt.loop()，它内部是非阻塞的
//      - 重连失败不重试，记下时间，几秒后再来
//    这样网页和按键响应不会被 MQTT 拖死（这是本项目最早踩过的坑）。
//
// 3. **断线要有兜底。** 长连接总会断（路由器重启、WiFi 抖动），
//    所以必须自动重连，并在 /stats 里暴露状态，让页面能看到。
//
// 4. **校验串校验。** 公共 broker 上任何人都能往主题发消息，
//    所以消息内容必须含 MQTT_TOKEN 才执行。

#pragma once

#include <Arduino.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include <string.h>

namespace mqttwake {

// 回调：收到一条合法唤醒消息时调用
//   loopSec: 建议的循环秒数（0 = 单次爆发）
typedef void (*WakeHandler)(uint16_t loopSec, const char *reason);

static WiFiClient   s_tcp;
static PubSubClient s_mqtt(s_tcp);
static WakeHandler  s_onWake = nullptr;

static bool     s_started      = false;
static bool     s_connected    = false;
static uint32_t s_lastTryMs    = 0;
static uint32_t s_lastOkMs     = 0;
static uint32_t s_msgCount     = 0;
static uint32_t s_connCount    = 0;
static uint32_t s_dropCount    = 0;
static char     s_lastMsg[64]  = {0};

// 重连间隔：失败后等 5 秒再试，避免疯狂重连拖慢主循环
#define RECONNECT_MS 5000

void begin(WakeHandler handler) {
    s_onWake = handler;
    s_mqtt.setServer(MQTT_HOST, MQTT_PORT);
    s_mqtt.setKeepAlive(60);      // 60 秒心跳，省流量
    s_mqtt.setSocketTimeout(3);   // socket 读超时 3 秒，别用默认的 15 秒

    s_mqtt.setCallback([](char *topic, uint8_t *payload, unsigned int len) {
        // 保留一份副本，保证以 0 结尾
        char buf[96];
        unsigned int n = (len < sizeof(buf) - 1) ? len : sizeof(buf) - 1;
        memcpy(buf, payload, n);
        buf[n] = 0;

        // 去掉首尾空白
        char *p = buf;
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
        char *e = p + strlen(p);
        while (e > p && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) *--e = 0;

        snprintf(s_lastMsg, sizeof(s_lastMsg), "%s", p);
        s_msgCount++;

        // 校验：内容里必须含 token
        if (strstr(p, MQTT_TOKEN) == nullptr) {
            Serial.printf("[mqtt] reject (no token): \"%s\"\n", p);
            return;
        }

        // 支持在消息里带 "for=20" 指定循环秒数
        uint16_t loopSec = MQTT_DEFAULT_LOOP;
        const char *fp = strstr(p, "for=");
        if (fp) {
            int v = atoi(fp + 4);
            if (v > 0 && v <= 300) loopSec = (uint16_t)v;
        }

        Serial.printf("[mqtt] WAKE \"%s\" loop=%u\n", p, loopSec);
        if (s_onWake) s_onWake(loopSec, "mqtt");
    });

    s_started = true;
}

// 每 loop 调一次。非阻塞：连不上就等下一轮。
void poll() {
    if (!MQTT_ENABLED || !s_started) return;

    // WiFi 没连上时不要尝试 MQTT，否则会卡住
    if (WiFi.status() != WL_CONNECTED) {
        if (s_connected) { s_connected = false; s_dropCount++; }
        return;
    }

    if (!s_mqtt.connected()) {
        if (s_connected) { s_connected = false; s_dropCount++; }

        const uint32_t now = millis();
        if (s_lastTryMs != 0 && (now - s_lastTryMs) < RECONNECT_MS) return;
        s_lastTryMs = now;

        // 注意：connect() 在这里可能阻塞几百毫秒到几秒。
        // 为了不拖死网页，只在「到了重试间隔」时才进来一次，
        // 而且 WiFi 必须已连接。
        Serial.printf("[mqtt] connecting %s:%u ...\n", MQTT_HOST, MQTT_PORT);

        // 空用户名/密码：公共 broker 不需要认证
        bool ok = s_mqtt.connect(MQTT_CLIENT_ID, nullptr, nullptr,
                                 nullptr, 0, false, nullptr, true);
        if (ok) {
            s_connected = true;
            s_connCount++;
            s_lastOkMs = millis();
            Serial.printf("[mqtt] connected, subscribing %s\n", MQTT_TOPIC);
            s_mqtt.subscribe(MQTT_TOPIC, 1);
        } else {
            Serial.printf("[mqtt] connect failed rc=%d\n", s_mqtt.state());
        }
        return;
    }

    s_connected = true;
    s_mqtt.loop();   // 非阻塞，处理心跳和收到的消息
}

bool connected()   { return s_connected; }
uint32_t msgCount(){ return s_msgCount; }
uint32_t connCount(){ return s_connCount; }
uint32_t dropCount(){ return s_dropCount; }
const char *lastMsg(){ return s_lastMsg; }
uint32_t lastOkMs() { return s_lastOkMs; }

} // namespace mqttwake
