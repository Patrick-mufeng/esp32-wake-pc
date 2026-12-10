// 局域网设备扫描
//
// 用途：配置页上的「自动发现」按钮 —— 扫一遍网段，列出所有在线设备，
// 用户点一下选中目标电脑，自动填好 IP 和 MAC，不用手敲。
//
// 为什么需要这个：
//   手填 MAC 地址是最容易出错的一步（格式、位数、大小写）。
//   而 IP 和 MAC 是绑定的 —— 扫到 IP 就能从 ARP 表读出 MAC。
//
// 实现方式：
//   1. 先用 TCP 探一下每个 IP 的常用端口（135/445/5040）
//      —— 比 ICMP 简单（不用 raw socket 权限），且只发现 Windows 主机
//   2. 探完读 ARP 表，把 IP → MAC 映射取出来
//   3. 结果按「像不像电脑」排序返回
//
// 关键约束：扫描必须非阻塞或者有界。一个 /24 网段 254 个 IP，
// 如果每个都等 200ms，总共要 50 秒 —— 网页早超时了。
// 所以：
//   * 只扫最近用过的 IP（从 ARP 表先拿候选）
//   * 每个 IP 的超时压到 60ms
//   * 整个扫描限时 3 秒

#pragma once

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClient.h>
extern "C" {
#include "lwip/etharp.h"
#include "lwip/netif.h"
}

namespace lanscan {

struct Device {
    char ip[16];
    char mac[18];
    bool isWindows;   // 探到了 135/445/5040 说明像台 Windows
};

#define MAX_DEVICES 24
static Device s_devices[MAX_DEVICES];
static int    s_count = 0;

// 从 ARP 表读一条记录。失败返回 false。
static bool arpEntry(size_t i, IPAddress &ip, uint8_t mac[6]) {
    ip4_addr_t *ipaddr = nullptr;
    struct netif *nif = nullptr;
    struct eth_addr *eth = nullptr;

    if (etharp_get_entry(i, &ipaddr, &nif, &eth) != 1) return false;
    if (!ipaddr || !eth) return false;

    ip = IPAddress(ipaddr->addr);
    // eth_addr 是 packed struct，里面是 uint8_t addr[6]
    const uint8_t *a = (const uint8_t *)eth;
    memcpy(mac, a, 6);
    return true;
}

// 判断这个 MAC 是不是「有效的单播地址」
// 全 0 / 全 FF / 组播位 都排除掉
static bool isUsableMac(const uint8_t mac[6]) {
    bool allZero = true, allFF = true;
    for (int i = 0; i < 6; i++) {
        if (mac[i] != 0x00) allZero = false;
        if (mac[i] != 0xFF) allFF = false;
    }
    if (allZero || allFF) return false;
    if (mac[0] & 0x01) return false;   // 组播/广播位
    return true;
}

// 探一个 TCP 端口，超时很短
static bool probePort(IPAddress ip, uint16_t port, uint16_t timeoutMs) {
    WiFiClient c;
    int rc = c.connect(ip, port, timeoutMs);
    c.stop();
    return rc == 1;
}

// 扫描网段。返回发现的数量。
// 会阻塞最多 SCAN_BUDGET_MS，调用方应该提前给页面显示「扫描中」。
#define SCAN_BUDGET_MS 3500

static int scan() {
    s_count = 0;

    IPAddress local = WiFi.localIP();
    if (local == IPAddress(0, 0, 0, 0)) return 0;

    const uint8_t prefix[3] = { local[0], local[1], local[2] };
    const uint32_t t0 = millis();

    // ---- 第一轮：ARP 表里已有的（这些基本都在线）----
    for (size_t i = 0; i < 16 && s_count < MAX_DEVICES; i++) {
        IPAddress ip;
        uint8_t mac[6];
        if (!arpEntry(i, ip, mac)) continue;
        if (!isUsableMac(mac)) continue;
        // 只保留同网段
        if (ip[0] != prefix[0] || ip[1] != prefix[1] || ip[2] != prefix[2]) continue;
        // 排除自己
        if (ip == local) continue;

        Device &d = s_devices[s_count];
        snprintf(d.ip, sizeof(d.ip), "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
        snprintf(d.mac, sizeof(d.mac), "%02X:%02X:%02X:%02X:%02X:%02X",
                 mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
        d.isWindows = false;
        s_count++;
    }

    // ---- 第二轮：探常见 Windows 端口，把「像电脑」的标出来 ----
    // 只对 ARP 表里已有的做，不扫全网段（太慢）
    const uint16_t ports[] = { 135, 445, 5040 };
    for (int i = 0; i < s_count; i++) {
        if (millis() - t0 > SCAN_BUDGET_MS) break;

        IPAddress ip;
        if (!ip.fromString(s_devices[i].ip)) continue;

        for (uint8_t p = 0; p < sizeof(ports) / sizeof(ports[0]); p++) {
            if (millis() - t0 > SCAN_BUDGET_MS) break;
            if (probePort(ip, ports[p], 80)) {
                s_devices[i].isWindows = true;
                break;   // 命中一个就够了
            }
        }
    }

    // ---- 排序：Windows 设备排前面 ----
    for (int i = 0; i < s_count; i++) {
        for (int j = i + 1; j < s_count; j++) {
            if (!s_devices[i].isWindows && s_devices[j].isWindows) {
                Device t = s_devices[i];
                s_devices[i] = s_devices[j];
                s_devices[j] = t;
            }
        }
    }

    Serial.printf("[scan] found %d devices\n", s_count);
    return s_count;
}

static int count() { return s_count; }
static const Device *at(int i) {
    return (i >= 0 && i < s_count) ? &s_devices[i] : nullptr;
}

} // namespace lanscan
