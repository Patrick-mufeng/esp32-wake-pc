// 运行时配置（存 NVS，掉电不丢）
//
// 为什么要有这个：
//   原来所有配置都是 config.h 里的编译期常量 —— 改个 WiFi 密码就得重新编译
//   烧录，别人拿到固件完全没法直接用。现在改成：
//
//     config.h     只保留「出厂默认值」，烧录时编进去，第一次开机会写入 NVS
//     NVS          实际生效的值，通过网页 /config 修改，掉电不丢
//
//   所以别人烧录同一份通用固件后，连上电就能进配网页面填自己的参数，
//   不需要装 PlatformIO、不需要改代码。
//
// 设计取舍：
//   * 用 Preferences（Arduino 对 NVS 的封装），不需要额外库
//   * 所有字段都是定长 char 数组，避免 String 的内存碎片
//   * 只存「可变配置」，引脚定义之类仍留在 config.h（改引脚要重编译，
//     这是硬件相关，不适合网页改）

#pragma once

#include <Arduino.h>
#include <Preferences.h>
#include <string.h>

namespace settings {

// ---- 存储的字段 ----
struct Data {
    // WiFi
    char     wifiSsid[33];      // SSID 最长 32 字节
    char     wifiPass[65];      // WPA2 最长 63 字节

    // 目标机
    char     macWifi[18];       // "AA:BB:CC:DD:EE:FF"
    char     macEth[18];
    char     targetIp[16];
    char     targetIpAlt[16];

    // 远程通道 - MQTT
    bool     mqttEnabled;
    char     mqttHost[64];
    uint16_t mqttPort;
    char     mqttTopic[96];
    char     mqttToken[64];

    // 远程通道 - ntfy
    bool     ntfyEnabled;
    char     ntfyHost[64];
    char     ntfyTopic[96];
    char     ntfyToken[64];

    // 行为
    uint16_t udpPort;
    uint8_t  sendRepeat;
};

static Data s_data;
static Preferences s_prefs;
static bool s_loaded = false;

// ---------------------------------------------------------------- 默认值
// 这里的值来自 config.h，只有「从未配置过」时才会用到。
static void loadDefaults() {
    memset(&s_data, 0, sizeof(s_data));

    snprintf(s_data.wifiSsid, sizeof(s_data.wifiSsid), "%s", DEFAULT_WIFI_SSID);
    snprintf(s_data.wifiPass, sizeof(s_data.wifiPass), "%s", DEFAULT_WIFI_PASS);

    snprintf(s_data.macWifi, sizeof(s_data.macWifi), "%s", DEFAULT_MAC_WIFI);
    snprintf(s_data.macEth,  sizeof(s_data.macEth),  "%s", DEFAULT_MAC_ETH);
    snprintf(s_data.targetIp,    sizeof(s_data.targetIp),    "%s", DEFAULT_TARGET_IP);
    snprintf(s_data.targetIpAlt, sizeof(s_data.targetIpAlt), "%s", DEFAULT_TARGET_IP_ALT);

    s_data.mqttEnabled = DEFAULT_MQTT_ENABLED;
    snprintf(s_data.mqttHost,  sizeof(s_data.mqttHost),  "%s", DEFAULT_MQTT_HOST);
    s_data.mqttPort = DEFAULT_MQTT_PORT;
    snprintf(s_data.mqttTopic, sizeof(s_data.mqttTopic), "%s", DEFAULT_MQTT_TOPIC);
    snprintf(s_data.mqttToken, sizeof(s_data.mqttToken), "%s", DEFAULT_MQTT_TOKEN);

    s_data.ntfyEnabled = DEFAULT_NTFY_ENABLED;
    snprintf(s_data.ntfyHost,  sizeof(s_data.ntfyHost),  "%s", DEFAULT_NTFY_HOST);
    snprintf(s_data.ntfyTopic, sizeof(s_data.ntfyTopic), "%s", DEFAULT_NTFY_TOPIC);
    snprintf(s_data.ntfyToken, sizeof(s_data.ntfyToken), "%s", DEFAULT_NTFY_TOKEN);

    s_data.udpPort    = DEFAULT_UDP_PORT;
    s_data.sendRepeat = DEFAULT_SEND_REPEAT;
}

// ---------------------------------------------------------------- 读写
static void load() {
    if (s_loaded) return;
    loadDefaults();

    if (!s_prefs.begin("wakecfg", true)) {   // 只读
        s_loaded = true;
        return;
    }

    // 用「有没有 version 键」判断是否配置过
    uint8_t ver = s_prefs.getUChar("ver", 0);
    if (ver > 0) {
        size_t n;

        n = s_prefs.getString("ssid", s_data.wifiSsid, sizeof(s_data.wifiSsid));
        s_prefs.getString("pass", s_data.wifiPass, sizeof(s_data.wifiPass));
        s_prefs.getString("macw", s_data.macWifi, sizeof(s_data.macWifi));
        s_prefs.getString("mace", s_data.macEth, sizeof(s_data.macEth));
        s_prefs.getString("tip",  s_data.targetIp, sizeof(s_data.targetIp));
        s_prefs.getString("tipa", s_data.targetIpAlt, sizeof(s_data.targetIpAlt));

        s_data.mqttEnabled = s_prefs.getBool("mq_on", s_data.mqttEnabled);
        s_prefs.getString("mq_host",  s_data.mqttHost, sizeof(s_data.mqttHost));
        s_data.mqttPort = s_prefs.getUShort("mq_port", s_data.mqttPort);
        s_prefs.getString("mq_top",   s_data.mqttTopic, sizeof(s_data.mqttTopic));
        s_prefs.getString("mq_tok",   s_data.mqttToken, sizeof(s_data.mqttToken));

        s_data.ntfyEnabled = s_prefs.getBool("nf_on", s_data.ntfyEnabled);
        s_prefs.getString("nf_host",  s_data.ntfyHost, sizeof(s_data.ntfyHost));
        s_prefs.getString("nf_top",   s_data.ntfyTopic, sizeof(s_data.ntfyTopic));
        s_prefs.getString("nf_tok",   s_data.ntfyToken, sizeof(s_data.ntfyToken));

        s_data.udpPort    = s_prefs.getUShort("udp", s_data.udpPort);
        s_data.sendRepeat = s_prefs.getUChar("rep", s_data.sendRepeat);
    }

    s_prefs.end();
    s_loaded = true;
}

// 保存整个结构。返回 true 表示成功。
static bool save() {
    if (!s_prefs.begin("wakecfg", false)) return false;

    s_prefs.putUChar("ver", 1);
    s_prefs.putString("ssid", s_data.wifiSsid);
    s_prefs.putString("pass", s_data.wifiPass);
    s_prefs.putString("macw", s_data.macWifi);
    s_prefs.putString("mace", s_data.macEth);
    s_prefs.putString("tip",  s_data.targetIp);
    s_prefs.putString("tipa", s_data.targetIpAlt);

    s_prefs.putBool("mq_on", s_data.mqttEnabled);
    s_prefs.putString("mq_host", s_data.mqttHost);
    s_prefs.putUShort("mq_port", s_data.mqttPort);
    s_prefs.putString("mq_top", s_data.mqttTopic);
    s_prefs.putString("mq_tok", s_data.mqttToken);

    s_prefs.putBool("nf_on", s_data.ntfyEnabled);
    s_prefs.putString("nf_host", s_data.ntfyHost);
    s_prefs.putString("nf_top", s_data.ntfyTopic);
    s_prefs.putString("nf_tok", s_data.ntfyToken);

    s_prefs.putUShort("udp", s_data.udpPort);
    s_prefs.putUChar("rep", s_data.sendRepeat);

    s_prefs.end();
    return true;
}

// 清空配置（下次开机会用 config.h 的默认值）
static void reset() {
    if (s_prefs.begin("wakecfg", false)) {
        s_prefs.clear();
        s_prefs.end();
    }
    s_loaded = false;
}

// 访问结构体
static Data &get() {
    load();
    return s_data;
}

// 是否已经配置过（网页用来判断是否要显示首次引导）
static bool configured() {
    load();
    return !(strlen(s_data.wifiSsid) == 0 ||
              strcmp(s_data.wifiSsid, "YOUR_WIFI_SSID") == 0 ||
              strcmp(s_data.macWifi, "AA:BB:CC:DD:EE:01") == 0);
}

// ---------------------------------------------------------------- MAC 解析
// "AA:BB:CC:DD:EE:FF" / "AA-BB-CC-DD-EE-FF" → 6 字节
static bool parseMac(const char *src, uint8_t out[6]) {
    if (!src) return false;
    unsigned int b[6];
    // sscanf 的 %x 对这两种分隔符都能处理（用 %*[: -] 跳过）
    int n = sscanf(src, "%x:%x:%x:%x:%x:%x", &b[0], &b[1], &b[2], &b[3], &b[4], &b[5]);
    if (n != 6) {
        n = sscanf(src, "%x-%x-%x-%x-%x-%x", &b[0], &b[1], &b[2], &b[3], &b[4], &b[5]);
    }
    if (n != 6) return false;
    for (int i = 0; i < 6; i++) {
        if (b[i] > 0xFF) return false;
        out[i] = (uint8_t)b[i];
    }
    return true;
}

// 6 字节 → "AA:BB:CC:DD:EE:FF"
static void formatMac(const uint8_t mac[6], char *out, size_t len) {
    snprintf(out, len, "%02X:%02X:%02X:%02X:%02X:%02X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

// 把任何格式的 MAC 输入规范化成 "AA:BB:CC:DD:EE:FF"。失败返回 false。
static bool normalizeMac(const char *src, char *out, size_t outLen) {
    uint8_t b[6];
    if (!parseMac(src, b)) return false;
    formatMac(b, out, outLen);
    return true;
}

} // namespace settings
