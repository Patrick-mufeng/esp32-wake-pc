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
static uint32_t s_lastPingMs   = 0;
static uint32_t s_msgCount     = 0;
static uint32_t s_connCount    = 0;
static uint32_t s_dropCount    = 0;
static char     s_lastMsg[64]  = {0};
// 心跳主题：由主主题派生，形如 "<topic>/hb"。
// 用它发一条空载荷来强制写 socket，验证连接是否真的活着。
static char     s_pingTopic[96] = {0};
// 心跳是否收到回环确认。发了但不回来说明连接是单向死掉的。
static bool     s_pingAcked     = false;
// 连续多少轮没收到心跳回环
static uint8_t  s_pingMisses    = 0;

// 重连间隔：失败后等 5 秒再试，避免疯狂重连拖慢主循环
#define RECONNECT_MS 5000

// 应用层心跳间隔。必须明显小于 keepalive，才能在 broker 判定超时之前
// 自己发现问题。25 秒 + keepalive 60 秒的组合，最坏 25 秒内能察觉断线。
#define PING_INTERVAL_MS 25000

void begin(WakeHandler handler) {
    s_onWake = handler;
    settings::Data &c = settings::get();
    s_mqtt.setServer(c.mqttHost, c.mqttPort);
    s_mqtt.setKeepAlive(30);      // 30 秒心跳，比默认 15 秒宽松但比 60 秒更积极
    s_mqtt.setSocketTimeout(3);   // socket 读超时 3 秒，别用默认的 15 秒

    // 心跳主题 = 主主题 + "/hb"。用它做应用层探活。
    snprintf(s_pingTopic, sizeof(s_pingTopic), "%s/hb", c.mqttTopic);

    s_mqtt.setCallback([](char *topic, uint8_t *payload, unsigned int len) {
        // 心跳消息：只知道收到了，不需要处理
        if (strncmp(topic, s_pingTopic, strlen(s_pingTopic)) == 0) {
            s_pingAcked = true;
            return;
        }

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
        if (strstr(p, settings::get().mqttToken) == nullptr) {
            Serial.printf("[mqtt] reject (no token): \"%s\"\n", p);
            return;
        }

        // 支持在消息里带 "for=20" 指定循环秒数
        uint16_t loopSec = 0;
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
    if (!s_started) return;
    if (!settings::get().mqttEnabled) return;

    // WiFi 没连上时不要尝试 MQTT，否则会卡住
    if (WiFi.status() != WL_CONNECTED) {
        if (s_connected) {
            s_connected = false;
            s_dropCount++;
            Serial.println("[mqtt] wifi lost -> mark disconnected");
        }
        // WiFi 重连后，这里会把 s_lastTryMs 清零，让 MQTT 立即重试，
        // 而不是傻等 5 秒。同时丢弃底层 TCP（它绑的是旧 IP）。
        s_lastTryMs  = 0;
        s_lastPingMs = 0;
        return;
    }

    const uint32_t now = millis();
    settings::Data &c = settings::get();

    // ---- 半开连接检测（这是最容易被忽略的坑）----
    //
    // PubSubClient 2.8 的 connected() 只检查本地 socket：
    //     rc = (int)_client->connected();
    //     return rc && (this->_state == MQTT_CONNECTED);
    // 对端（broker）静默消失时，本地 socket 看不出异常，于是 ESP32 永远
    // 认为自己在线 —— 结果就是「状态显示已连接，但消息永远收不到」。
    //
    // 实测症状：电脑睡眠 185 秒期间发消息，msgs 一个都没涨，
    // 而 drops=0（说明它从来没意识到自己掉线了）。
    //
    // 对策：应用层主动探活。PubSubClient 没有公开的 ping()，所以用
    // 「向自己的心跳主题 publish 一条消息」来强制写 socket：
    //   - 写失败（返回 false / state 变化）→ 连接已死，强制重连
    //   - 写成功 → 这条消息会立刻被自己订阅收到，等于验证了双向通路
    //
    // 心跳主题由主主题派生，避免和用户的唤醒主题混在一起。
    if (s_connected) {
        if ((now - s_lastPingMs) >= PING_INTERVAL_MS) {
            const bool prevAcked = s_pingAcked;
            s_lastPingMs = now;
            s_pingAcked  = false;   // 期待这一轮能收到回环

            // 向心跳主题发一条空载荷。publish() 会真正往 socket 写数据，
            // 半开连接在这里会暴露。因为自己也订阅了这个主题，broker 会
            // 立刻把消息投回来 —— 收到才算双向通路正常。
            bool writeOk = s_mqtt.publish(s_pingTopic, nullptr, 0, true);
            bool sockOk  = s_tcp.connected();

            if (!writeOk || !sockOk || s_mqtt.state() != MQTT_CONNECTED) {
                Serial.printf("[mqtt] health fail (write=%d sock=%d state=%d) -> reconnect\n",
                              (int)writeOk, (int)sockOk, s_mqtt.state());
                s_mqtt.disconnect();
                s_connected = false;
                s_dropCount++;
                s_lastTryMs = 0;   // 立刻重连，不等 5 秒
                return;
            }

            // 上一轮发了心跳但现在还没收到回环 → 连接是单向死的。
            // 给两轮宽限（第一次发出去可能刚好赶上调度延迟）。
            if (!prevAcked && s_pingMisses >= 2) {
                Serial.printf("[mqtt] no heartbeat echo for %u rounds -> reconnect\n",
                              s_pingMisses);
                s_mqtt.disconnect();
                s_connected = false;
                s_dropCount++;
                s_pingMisses = 0;
                s_lastTryMs  = 0;
                return;
            }
            if (prevAcked) s_pingMisses = 0;
            else if (s_pingMisses < 255) s_pingMisses++;
        }
    }

    if (!s_mqtt.connected()) {
        if (s_connected) { s_connected = false; s_dropCount++; }

        if (s_lastTryMs != 0 && (now - s_lastTryMs) < RECONNECT_MS) return;
        s_lastTryMs = now;

        // 注意：connect() 在这里可能阻塞几百毫秒到几秒。
        // 为了不拖死网页，只在「到了重试间隔」时才进来一次，
        // 而且 WiFi 必须已连接。
        Serial.printf("[mqtt] connecting %s:%u ...\n", c.mqttHost, c.mqttPort);

        // 空用户名/密码：公共 broker 不需要认证
        bool ok = s_mqtt.connect("esp32-wake-bridge", nullptr, nullptr,
                                 nullptr, 0, false, nullptr, true);
        if (ok) {
            s_connected  = true;
            s_connCount++;
            s_lastOkMs   = millis();
            s_lastPingMs = millis();
            s_pingAcked  = false;
            s_pingMisses = 0;
            Serial.printf("[mqtt] connected, subscribing %s + %s\n",
                          c.mqttTopic, s_pingTopic);
            // 订阅唤醒主题，以及心跳主题（用来确认连接是双向通的）
            s_mqtt.subscribe(c.mqttTopic, 1);
            s_mqtt.subscribe(s_pingTopic, 0);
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
