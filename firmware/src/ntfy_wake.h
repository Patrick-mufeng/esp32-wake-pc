// 远程唤醒：ntfy 通道（HTTP 轮询）
//
// 为什么需要这条通道：
//   iOS「快捷指令」只能发 HTTP 请求，**不能建裸 TCP**，所以发不了 MQTT。
//   想让 iPhone 一键唤醒，就必须有一条「HTTP 可达」的路。
//
//   ntfy.sh 免费、无需账号，支持：
//     写入  POST https://ntfy.sh/<topic>        （快捷指令直接调）
//     读取  GET  https://ntfy.sh/<topic>/json   （ESP32 拉）
//
// 和 MQTT 的分工：
//   MQTT  —— 推送，最快（实测 184ms），给安卓 App / 脚本用
//   ntfy  —— 轮询，免装 App（实测端到端 1.1s），给 iOS 快捷指令用
//   两条路互不干扰，任一可用就能唤醒。
//
// 实测数据（2026-12-10）：
//   ntfy POST 平均 344ms（预热后），GET 约 400ms
//   端到端 POST + GET = 1.1 秒
//
// 注意：ntfy 的免费实例是国际节点，首次握手稍慢。但 POST 一旦复用连接
// 就很快。ESP32 每 NTFY_POLL_MS 拉一次，实际延迟 = 推送延迟 + 半个轮询周期。

#pragma once

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <string.h>

namespace ntfywake {

typedef void (*WakeHandler)(uint16_t loopSec, const char *reason);

static WakeHandler s_onWake = nullptr;
static bool     s_started   = false;

// 上一次处理过的消息 id，避免重复触发
static char     s_lastId[32] = {0};

static uint32_t s_lastPollMs = 0;
static uint32_t s_okCount    = 0;
static uint32_t s_failCount  = 0;
static uint32_t s_wakeCount  = 0;
static bool     s_lastOk     = false;
static char     s_lastErr[48] = {0};

// 轮询间隔。3 秒 → 最坏延迟 = 3s + 网络往返(约 1s) ≈ 4 秒。
// 再小会显著增加流量和耗电，对「人在外面偶尔用」不值。
#define NTFY_POLL_MS   3000
#define NTFY_TIMEOUT_MS 4000

void begin(WakeHandler handler) {
    s_onWake  = handler;
    s_started = true;
}

// 解析一条 ntfy JSON 消息里的 "id" 和 "message" 字段。
// 不引 JSON 库（省 flash），手写一个够用的扫描。
static bool parseField(const char *json, const char *key, char *out, size_t outLen) {
    char pat[24];
    snprintf(pat, sizeof(pat), "\"%s\":\"", key);
    const char *p = strstr(json, pat);
    if (!p) return false;
    p += strlen(pat);
    size_t i = 0;
    while (*p && *p != '"' && i < outLen - 1) {
        // 简单处理转义：\" \\ \n
        if (*p == '\\' && p[1]) {
            p++;
            switch (*p) {
                case 'n': out[i++] = '\n'; break;
                case 't': out[i++] = '\t'; break;
                default:  out[i++] = *p;   break;
            }
            p++;
            continue;
        }
        out[i++] = *p++;
    }
    out[i] = 0;
    return true;
}

// 每 loop 调一次。内部限流，不会每次都发请求。
//
// busy 参数：主固件正在发包时传 true，此时直接跳过本次轮询。
// 原因：HTTPClient::GET() 是同步阻塞的（TLS 握手 + 等响应，最坏 4 秒）。
// 如果它在发包途中执行，会把 24ms 的节流节奏打断 —— 实测一轮 52 包
// 本该 1.3 秒发完，被拖到 50 秒以上，电脑根本来不及醒。
// 所以：发包优先，轮询让路。
void poll(bool busy) {
    if (!s_started) return;
    if (!settings::get().ntfyEnabled) return;
    if (busy) return;                         // 发包期间绝不抢占
    if (WiFi.status() != WL_CONNECTED) return;
    // 话题没配就别发请求了
    if (settings::get().ntfyTopic[0] == 0) return;

    const uint32_t now = millis();
    if (s_lastPollMs != 0 && (now - s_lastPollMs) < NTFY_POLL_MS) return;
    s_lastPollMs = now;

    // 用 URL 里的 since= 限制只取最近的消息，减少流量。
    // since=15s 覆盖一个轮询周期绰绰有余。
    settings::Data &c = settings::get();
    char url[240];
    snprintf(url, sizeof(url), "https://%s/%s/json?poll=1&since=15s",
             c.ntfyHost, c.ntfyTopic);

    WiFiClientSecure client;
    client.setInsecure();          // 不校验证书，省 RAM（公共只读消息，风险可接受）
    client.setTimeout(NTFY_TIMEOUT_MS);

    HTTPClient http;
    http.setTimeout(NTFY_TIMEOUT_MS);
    http.setConnectTimeout(NTFY_TIMEOUT_MS);

    String body;
    int code = -1;

    if (!http.begin(client, url)) {
        s_failCount++;
        snprintf(s_lastErr, sizeof(s_lastErr), "begin failed");
        return;
    }
    code = http.GET();
    if (code == 200) {
        body = http.getString();
    }
    http.end();

    if (code != 200) {
        s_failCount++;
        s_lastOk = false;
        // 404 表示话题还没有任何消息，属正常
        snprintf(s_lastErr, sizeof(s_lastErr), "http %d", code);
        return;
    }

    s_okCount++;
    s_lastOk = true;
    snprintf(s_lastErr, sizeof(s_lastErr), "");

    // 响应是「一行一条 JSON」。逐行解析，找出没处理过的消息。
    const char *p = body.c_str();
    while (p && *p) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        if (len > 0 && len < 400) {
            char line[400];
            memcpy(line, p, len);
            line[len] = 0;

            char id[32] = {0};
            char msg[120] = {0};
            // 只要 event=message 的行
            if (strstr(line, "\"event\":\"message\"") &&
                parseField(line, "id", id, sizeof(id)) &&
                parseField(line, "message", msg, sizeof(msg))) {

                if (id[0] && strcmp(id, s_lastId) != 0) {
                    snprintf(s_lastId, sizeof(s_lastId), "%s", id);

                    // 校验 token（同 MQTT 一样的规则：内容里必须包含）
                    if (strstr(msg, c.ntfyToken) != nullptr) {
                        uint16_t loopSec = 0;
                        const char *fp = strstr(msg, "for=");
                        if (fp) {
                            int v = atoi(fp + 4);
                            if (v > 0 && v <= 300) loopSec = (uint16_t)v;
                        }
                        s_wakeCount++;
                        Serial.printf("[ntfy] WAKE \"%s\" loop=%u\n", msg, loopSec);
                        if (s_onWake) s_onWake(loopSec, "ntfy");
                    } else {
                        Serial.printf("[ntfy] reject (no token): \"%s\"\n", msg);
                    }
                }
            }
        }
        if (!nl) break;
        p = nl + 1;
    }
}

bool     ok()         { return s_lastOk; }
uint32_t okCount()    { return s_okCount; }
uint32_t failCount()  { return s_failCount; }
uint32_t wakeCount()  { return s_wakeCount; }
const char *lastErr() { return s_lastErr; }

} // namespace ntfywake
