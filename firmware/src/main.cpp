// ESP32-WROOM-32 网络唤醒器（带 Web 控制台 + 实时进度 + 设备端事件日志）
//
// 触发方式：
//   1) 浏览器打开 http://<ESP32_IP>/  点按钮     ← 主用
//   2) UDP 到 9329 端口
//   3) 串口输入 wake
//   4) BOOT 键（本板接触不良，不依赖）
//
// 唤醒手段（同一轮里全发）：
//   - WiFi 网卡（Intel AC 9461）的 WoWLAN 魔术包
//   - 有线网卡（Realtek）的 WoL 魔术包
//   - 单播到目标 IP（顺便触发 ARP）
//   - UDP 模式匹配探测（NetBIOS/mDNS/SSDP）
//
// 设计要点（改代码前务必看）：
//   * 发包是「分步任务」：每次 loop 只发 1 包，按 PACE_MS 节流。
//     这样发包期间 Web 服务照常响应，网页才能看到真实进度。
//   * 绝不要在这里加任何阻塞式网络调用（如 TCP connect）。目标睡眠时
//     connect() 会阻塞十几秒，把 Web 和按键响应一起拖死（踩过的坑）。
//   * 所有「发出去了吗」的结论都来自 endPacket() 的返回值 + 计数，
//     不靠猜。

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <WiFiClient.h>
#include <WebServer.h>
#include <stdarg.h>
extern "C" {
#include "lwip/etharp.h"
#include "lwip/netif.h"
}
#include "config.h"
#include "settings.h"
#include "pages.h"
#include "mqtt_wake.h"
#include "ntfy_wake.h"
#include "lanscan.h"

namespace {

WiFiUDP     gUdp;
WebServer   gServer(80);

// ============================================================ 事件日志
// 环形缓冲，存在 RAM 里，掉电即失。可通过 /stats 和 /log 查看。
#define LOG_LINES 24
#define LOG_LEN   64

char     g_logBuf[LOG_LINES][LOG_LEN];
uint32_t g_logMs[LOG_LINES];
uint8_t  g_logHead  = 0;   // 下一条写入位置
uint8_t  g_logCount = 0;   // 有效条数

void logEvent(const char *fmt, ...) {
    char body[LOG_LEN];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(body, sizeof(body), fmt, ap);
    va_end(ap);

    // 前缀用开机毫秒数，板子没有 RTC，只有这个是诚实的
    uint32_t ms = millis();
    snprintf(g_logBuf[g_logHead], LOG_LEN, "%lu.%03lu %s",
             (unsigned long)(ms / 1000), (unsigned long)(ms % 1000), body);
    g_logMs[g_logHead] = ms;
    g_logHead = (g_logHead + 1) % LOG_LINES;
    if (g_logCount < LOG_LINES) g_logCount++;

    Serial.printf("[log] %s\n", g_logBuf[(g_logHead + LOG_LINES - 1) % LOG_LINES]);
}

// 第 i 条（0 = 最旧）
const char *logAt(uint8_t i) {
    uint8_t start = (g_logHead + LOG_LINES - g_logCount) % LOG_LINES;
    return g_logBuf[(start + i) % LOG_LINES];
}

// ============================================================ 唤醒任务
enum Phase : uint8_t {
    PH_WIFI_BC = 0,   // WiFi 网卡 → 广播
    PH_ETH_BC,        // 有线网卡 → 广播
    PH_UNICAST,       // 两块网卡 → 目标 IP 单播
    PH_PROBE,         // UDP 模式匹配探测
    PH_DONE
};

enum Source : uint8_t {
    SRC_WEB = 0, SRC_SERIAL, SRC_UDP, SRC_BUTTON, SRC_LOOP, SRC_DELAY, SRC_MQTT, SRC_NTFY
};

const char *phaseName(uint8_t p) {
    switch (p) {
        case PH_WIFI_BC: return "wifi-broadcast";
        case PH_ETH_BC:  return "eth-broadcast";
        case PH_UNICAST: return "unicast";
        case PH_PROBE:   return "probe";
        default:         return "done";
    }
}

const char *sourceName(uint8_t s) {
    switch (s) {
        case SRC_WEB:    return "web";
        case SRC_SERIAL: return "serial";
        case SRC_UDP:    return "udp";
        case SRC_BUTTON: return "button";
        case SRC_LOOP:   return "loop";
        case SRC_MQTT:   return "mqtt";
        case SRC_NTFY:   return "ntfy";
        default:         return "delay";
    }
}

#define MAX_PKTS 80
#define PACE_MS  24      // 每包间隔。52 包 ≈ 1.25 秒，足够网页把进度渲染出来；
                         // 又不至于慢到影响唤醒（魔术包是幂等的，重复无害）

#define PROBE_DELAY_MS 4000   // 发完包等多久再探测目标机（给 BIOS/网卡留启动时间）

struct Pkt {
    uint8_t  macIdx;     // 0 = WiFi, 1 = 有线
    uint32_t dst;        // IPAddress 用 uint32 存，省得写拷贝构造
    uint16_t port;
    uint8_t  phase;
};

struct Job {
    bool     active    = false;
    uint16_t id        = 0;
    uint8_t  source    = SRC_WEB;

    Pkt      pkts[MAX_PKTS];
    uint16_t total     = 0;
    uint16_t idx       = 0;
    uint16_t sent      = 0;   // endPacket() 返回成功的包数
    uint16_t failed    = 0;
    uint32_t startMs   = 0;
    uint32_t nextMs    = 0;
    uint8_t  phase     = PH_WIFI_BC;

    // 上一次已完成任务的结果（页面用来显示"上次唤醒"）
    bool     lastOk    = false;
    uint16_t lastSent  = 0;
    uint16_t lastTotal = 0;
    uint16_t lastFail  = 0;
    uint8_t  lastSrc   = SRC_WEB;
    uint32_t lastEndMs = 0;
    bool     hasLast   = false;
};

Job g_job;

uint32_t    g_wakeCount  = 0;      // 完成的轮数
uint32_t    g_bootMs     = 0;
bool        g_bootKeyWorks = false;
uint32_t    g_lastTrigger = 0;     // 防抖

// 延迟 / 持续模式
uint32_t    g_delayUntil = 0;
uint16_t    g_pendingDelaySec = 0;
uint16_t    g_pendingLoopSec  = 0;
uint32_t    g_loopUntil  = 0;
uint16_t    g_loopSec    = 0;

// 待处理的下一次启动请求（在 loop 里执行，避免在 HTTP 回调里做重活）
bool        g_pendingStart = false;
uint8_t     g_pendingSrc   = SRC_WEB;
uint16_t    g_pendingLoop  = 0;
uint32_t    g_pendingDelay = 0;

// 目标网卡 MAC 从运行时配置解析（网页可改，存 NVS）
// 解析失败时两个都填 0，发包会失败但不会崩 —— 页面会显示出来。
uint8_t MAC_WIFI[6] = {0};
uint8_t MAC_ETH[6]  = {0};
const uint8_t *const ALL_MACS[2] = {MAC_WIFI, MAC_ETH};

// 目标机当前命中的 IP（有线/无线，由 pollOnline 维护）。
// 单播阶段要用它：离线那个 IP 发出去必然失败，没必要污染失败计数。
// 定义提前到这里，因为 buildJob 在 pollOnline 之前就要用它。
const char *g_onlineIp = "";

// 重新从 settings 加载 MAC（保存配置后调用）
void reloadMacs() {
    settings::Data &c = settings::get();
    if (!settings::parseMac(c.macWifi, MAC_WIFI)) memset(MAC_WIFI, 0, 6);
    if (!settings::parseMac(c.macEth,  MAC_ETH))  memset(MAC_ETH,  0, 6);
}

void armProbe();   // 定义在下面（探测目标机是否已醒）
void pollOnline(bool force);   // 定义在下面（TCP 探测目标机在线状态）

// ============================================================ 发包
bool sendMagicPacket(const uint8_t *mac, IPAddress dst, uint16_t port) {
    uint8_t packet[102];
    memset(packet, 0xFF, 6);
    for (uint8_t i = 0; i < 16; i++) {
        memcpy(packet + 6 + i * 6, mac, 6);
    }
    gUdp.beginPacket(dst, port);
    gUdp.write(packet, sizeof(packet));
    return gUdp.endPacket() == 1;
}

bool sendPatternProbe(IPAddress dst, uint16_t port) {
    const uint8_t probe[8] = {0xFF, 'W', 'A', 'K', 'E', 0, 0, 0};
    gUdp.beginPacket(dst, port);
    gUdp.write(probe, sizeof(probe));
    return gUdp.endPacket() == 1;
}

uint16_t pushPkt(Pkt *arr, uint16_t n, uint8_t macIdx, uint32_t dst,
                 uint16_t port, uint8_t phase) {
    if (n >= MAX_PKTS) return n;
    arr[n].macIdx = macIdx;
    arr[n].dst    = dst;
    arr[n].port   = port;
    arr[n].phase  = phase;
    return n + 1;
}

// 把「一轮唤醒」要发的包全部排好队
void buildJob(uint8_t src) {
    IPAddress subnetBcast = WiFi.localIP();
    subnetBcast[3] = 255;

    const uint32_t bcast[2] = {
        (uint32_t)IPAddress(255, 255, 255, 255),
        (uint32_t)subnetBcast
    };
    const uint16_t ports[2] = {9, 7};

    uint16_t n = 0;

    // 1) 两块网卡 × 两种广播 × 两个端口 × SEND_REPEAT
    for (uint8_t m = 0; m < 2; m++) {
        const uint8_t phase = (m == 0) ? PH_WIFI_BC : PH_ETH_BC;
        for (uint8_t d = 0; d < 2; d++)
            for (uint8_t p = 0; p < 2; p++)
                for (uint8_t r = 0; r < settings::get().sendRepeat; r++)
                    n = pushPkt(g_job.pkts, n, m, bcast[d], ports[p], phase);
    }

    // 2) 单播到目标 IP（顺便让网关学到 MAC → 网卡收到时更容易被唤醒）
    //    只给「当前在线」那个 IP 发单播：目标机有线和无线是两个 IP，
    //    离线那个 IP 的 ARP 解析不出来，发出去必然失败，只会把失败计数
    //    刷成红的，没有任何好处。广播已经覆盖了唤醒这件事。
    const char *uniIp = (g_onlineIp && g_onlineIp[0]) ? g_onlineIp : settings::get().targetIp;
    uint32_t uniU = 0;
    {
        IPAddress u;
        if (uniIp && uniIp[0] && u.fromString(uniIp)) uniU = (uint32_t)u;
    }
    if (uniU) {
        for (uint8_t m = 0; m < 2; m++)
            for (uint8_t p = 0; p < 2; p++)
                for (uint8_t r = 0; r < settings::get().sendRepeat; r++)
                    n = pushPkt(g_job.pkts, n, m, uniU, ports[p], PH_UNICAST);
    }

#if ENABLE_PATTERN_WAKE
    // 3) UDP 模式匹配探测（同样只打在线那个 IP）
    if (uniU) {
        const uint16_t probePorts[] = {137, 138, 5353, 1900};
        for (uint16_t p : probePorts)
            n = pushPkt(g_job.pkts, n, 0, uniU, p, PH_PROBE);
    }
#endif

    g_job.total   = n;
    g_job.id++;
    g_job.source  = src;
    g_job.idx     = 0;
    g_job.sent    = 0;
    g_job.failed  = 0;
    g_job.phase   = (n > 0) ? g_job.pkts[0].phase : PH_DONE;
    g_job.startMs = millis();
    g_job.nextMs  = g_job.startMs;
    g_job.active  = (n > 0);

    logEvent("job#%u start src=%s pkts=%u", g_job.id, sourceName(src), g_job.total);
}

void startJob(uint8_t src) {
    buildJob(src);
    if (!g_job.active) {
        logEvent("job aborted: no packets (WiFi down?)");
    }
}

// 每次 loop 最多发 1 包，按 PACE_MS 节流
void pollJob() {
    if (!g_job.active) return;
    if ((int32_t)(millis() - g_job.nextMs) < 0) return;

    const Pkt &k = g_job.pkts[g_job.idx];
    const bool ok = (k.phase == PH_PROBE)
                        ? sendPatternProbe(IPAddress(k.dst), k.port)
                        : sendMagicPacket(ALL_MACS[k.macIdx], IPAddress(k.dst), k.port);

    if (ok) g_job.sent++; else g_job.failed++;

    // 阶段切换时记一笔，网页上能看出走到哪一步了
    const uint8_t prevPhase = g_job.phase;
    if (k.phase != prevPhase) {
        g_job.phase = k.phase;
        logEvent("%s -> %s", phaseName(prevPhase), phaseName(k.phase));
    }

    g_job.idx++;
    g_job.nextMs = millis() + PACE_MS;

    if (g_job.idx >= g_job.total) {
        g_job.active    = false;
        g_job.phase     = PH_DONE;
        g_job.lastOk    = (g_job.failed == 0 && g_job.sent > 0);
        g_job.lastSent  = g_job.sent;
        g_job.lastTotal = g_job.total;
        g_job.lastFail  = g_job.failed;
        g_job.lastSrc   = g_job.source;
        g_job.lastEndMs = millis();
        g_job.hasLast   = true;
        g_wakeCount++;

        const uint32_t dur = g_job.lastEndMs - g_job.startMs;
        if (g_job.failed == 0) {
            logEvent("job#%u DONE %u/%u ok in %lums",
                     g_job.id, g_job.sent, g_job.total, (unsigned long)dur);
        } else {
            logEvent("job#%u DONE %u ok / %u FAILED in %lums",
                     g_job.id, g_job.sent, g_job.failed, (unsigned long)dur);
        }

        // 单发一轮才探测；持续/延迟模式反复发包，探测没意义还会打架
        if (g_loopUntil == 0 && g_delayUntil == 0) {
            // 立刻安排一次在线检测，别等下一个 5 秒周期
            // （force=true 会打断当前周期直接重开一轮）
            pollOnline(true);
            armProbe();
        }
    }
}

// ============================================================ 电脑醒没醒
// 判断目标机是否在线。这里踩过两个坑，方法选型有依据：
//
//   1) 不能用会长时间阻塞的 connect()。目标睡眠时它要等 SYN 超时才返回，
//      会把 Web 服务拖死（本项目最早踩的坑）。
//   2) 用 TCP 端口探测也不可靠：本机 445 只监听 IPv6，135/139 又被防火墙
//      拦入站，结果电脑明明醒着却报 MISS —— 假阴性比不检测更糟。
//
// 最终用 ARP：发魔术包时我们本来就会向目标 IP 发单播，内核会顺手做 ARP
// 解析并把结果写进缓存。读缓存就能判断「这个 IP 在不在线」，
// 不受防火墙影响，也不用等任何 socket 超时。
enum ProbeState : uint8_t {
    PR_IDLE = 0,
    PR_WAIT,
    PR_RESULT
};

struct WakeProbe {
    ProbeState state     = PR_IDLE;
    uint32_t   dueMs     = 0;
    uint32_t   askedMs   = 0;
    bool       woke      = false;
    bool       hasResult = false;
};

WakeProbe g_probe;

// 持续在线检测周期。每轮最多试 3 个 TCP 端口（每个上限 350ms），
// 所以周期设 3 秒：最短每 3 秒刷新一次，最坏一轮约 1 秒。
#define ONLINE_POLL_MS 3000
// ============================================================ 目标机在线检测
//
// 这里踩过一个很难发现的坑，记下来免得重犯：
//
//   最初用 ARP 判断目标机在不在线（读 lwip 的 etharp 缓存）。结果是
//   「电脑明明睡着了，页面一直显示醒着」。
//
//   根因：网卡的 **ARP Offload**（*PMARPOffload）。进 S3 后网卡并没有完全
//   断电，它会代替系统应答 ARP 请求 —— 这正是它设计上要做的事，好让局域
//   网里其它设备在睡眠期间还能找到这台机器。所以我们永远能拿到 ARP 应答，
//   判断就永远失效。
//
//   改成 TCP 应用层探测：向目标机的 Windows 服务端口发起连接，
//   真连上才算醒。*PMNSOffload 只代理 NetBIOS 名字查询（UDP 137），
//   不代理 TCP 三次握手，所以睡眠时连接会超时 —— 区分度很好。
//
//   实测（醒着时）：445 = 17ms，135 = 0ms，139 = 0ms，极快。
//
// 关键约束：探测必须做成非阻塞状态机。一次 connect 最坏要等几百毫秒，
// 如果在 loop 里同步做，网页会卡住（这是项目早期踩过的老坑）。
enum OnlineState : uint8_t {
    ON_IDLE = 0,
    ON_CONNECT,     // 正在连某一个端口
    ON_DONE
};

// 按顺序试这几个端口。任一连通即认为目标机醒着。
//
// 端口选择依据（2026-12-06 实测这台机器）：
//   445  SMB   —— 最好用，但本机只监听 IPv6(::)，ESP32 走 IPv4 连不上
//   135  RPC   —— 监听 0.0.0.0，但被 Windows 防火墙拦入站
//   139  NetBIOS —— 没在监听
//   5040 CDP   —— svchost 监听 0.0.0.0，实测可达
//
// 所以加了 5040 兜底。列表顺序按「最可能连上」排，命中的端口会
// 显示在 /dev 页面的「探针结果」里，方便确认到底靠哪个端口判断的。
const uint16_t ONLINE_PORTS[] = {5040, 445, 135, 139};
const uint8_t  ONLINE_PORT_N = sizeof(ONLINE_PORTS) / sizeof(ONLINE_PORTS[0]);

bool     g_online          = false;
bool     g_onlineKnown     = false;
uint32_t g_onlineCheckedMs = 0;
uint32_t g_onlineChangedMs = 0;

OnlineState g_onState   = ON_IDLE;
uint8_t     g_onPortIdx = 0;
uint32_t    g_onNextMs  = 0;
uint32_t    g_onStartMs = 0;
const char *g_onTryingIp = "";
uint16_t    g_onHitPort  = 0;      // 命中的端口（0 = 没命中）。必须 uint16_t，
                                   // 用 uint8_t 会把 5040 截断成 176（踩过）

// 查 ARP 缓存里有没有目标 IP 的条目。
// 注意：这个**不再用来判断在线状态**（会被 ARP Offload 骗），
// 只用来判断目标机现在走的是有线还是无线，好决定单播打哪个 IP。
bool arpHasIP(const char *ipStr) {
    IPAddress target;
    if (!ipStr || !ipStr[0] || !target.fromString(ipStr)) return false;

    struct netif *nif = netif_default;
    if (!nif) return false;

    ip4_addr_t peer;
    peer.addr = (uint32_t)target;

    struct eth_addr *eth = nullptr;
    const ip4_addr_t *ipret = nullptr;
    ssize_t i = etharp_find_addr(nif, &peer, &eth, &ipret);
    return i >= 0;
}

// 当前该用哪个 IP：优先 ARP 命中的（说明那块网卡在用），否则主 IP
const char *activeTargetIp() {
    settings::Data &c = settings::get();
    if (c.targetIp[0] && arpHasIP(c.targetIp)) return c.targetIp;
    if (c.targetIpAlt[0] && arpHasIP(c.targetIpAlt)) return c.targetIpAlt;
    return c.targetIp;
}

void setOnline(bool up, uint16_t port) {
    const uint32_t now = millis();
    if (!g_onlineKnown || up != g_online) {
        if (g_onlineKnown) {
            logEvent("target %s -> %s", g_online ? "online" : "offline",
                     up ? "online" : "offline");
        }
        g_online          = up;
        g_onlineKnown     = true;
        g_onlineChangedMs = now;
    }
    g_onHitPort = up ? port : 0;
    // 单播目标 IP 也跟着更新（ARP 只用于选 IP，不用于判断在线）
    g_onlineIp = activeTargetIp();
}

// TCP 探测状态机：每 loop 只推进一步，绝不阻塞
void pollOnline(bool force = false) {
    const uint32_t now = millis();
    if (g_onState == ON_IDLE) {
        if (!force && g_onlineCheckedMs != 0 &&
            (now - g_onlineCheckedMs) < ONLINE_POLL_MS) {
            return;
        }
        g_onlineCheckedMs = now;
        g_onStartMs   = now;
        g_onPortIdx   = 0;
        g_onTryingIp  = activeTargetIp();
        g_onState     = ON_CONNECT;
        g_onNextMs    = now;
        return;
    }

    if (g_onState != ON_CONNECT) return;
    if ((int32_t)(now - g_onNextMs) < 0) return;

    // 端口试完了：一个都没连上 = 睡着了或关机了
    if (g_onPortIdx >= ONLINE_PORT_N) {
        setOnline(false, 0);
        g_onState = ON_DONE;
        g_onState = ON_IDLE;   // 下次循环重新开始
        return;
    }

    IPAddress t;
    if (!g_onTryingIp || !g_onTryingIp[0] || !t.fromString(g_onTryingIp)) {
        setOnline(false, 0);
        g_onState = ON_IDLE;
        return;
    }

    const uint16_t port = ONLINE_PORTS[g_onPortIdx];
    {
        WiFiClient c;
        // 单个端口最多等 350ms。三个端口最坏 1 秒，但分散在不同 loop 里，
        // handleClient 每轮都跑，网页不会卡。
        const int rc = c.connect(t, port, 350);
        c.stop();

        if (rc == 1) {
            setOnline(true, port);
            g_onState = ON_IDLE;
            return;
        }
    }

    g_onPortIdx++;
    g_onNextMs = millis() + 30;   // 换端口之间稍微让一下
}

void armProbe() {
    g_probe.state     = PR_WAIT;
    g_probe.dueMs     = millis() + PROBE_DELAY_MS;
    g_probe.askedMs   = 0;
    g_probe.woke      = false;
    g_probe.hasResult = false;
    logEvent("probe armed in %lums", (unsigned long)PROBE_DELAY_MS);
}

void pollProbe() {
    if (g_probe.state != PR_WAIT) return;
    if (g_job.active) return;

    const uint32_t now = millis();
    if ((int32_t)(now - g_probe.dueMs) < 0) return;

    // 直接采纳 pollOnline 的 TCP 探测结论。
    // 不能再用 ARP：网卡的 ARP Offload 会在睡眠时代为应答，永远"在线"。
    // 这里等它跑完一轮（最多 ~1 秒）再取结果。
    if (g_onState != ON_IDLE) return;

    g_probe.woke      = g_online;
    g_probe.hasResult = true;
    g_probe.state     = PR_RESULT;

    if (g_probe.woke) {
        logEvent("probe: target ONLINE (tcp %u)", g_onHitPort);
    } else {
        logEvent("probe: target OFFLINE (tcp all ports failed)");
    }
}

// 页面内容在 src/pages.h

void handleRoot() {
    gServer.send_P(200, "text/html; charset=utf-8", PAGE_HTML);
}

// 前置声明：jsonEsc 定义在 handleStats 附近，但 handleScan/handleScanWifi
// 在它前面就要用。C++ 需要先声明。
void jsonEsc(String &out, const char *s);

void handleDev() {
    gServer.send_P(200, "text/html; charset=utf-8", DEV_HTML);
}

// ============================================================ 配置页
// 把 CONFIG_HTML 里的 @@XXX@@ 占位符替换成当前值。
// 注意要做 HTML 转义 —— WiFi 密码里可能有 & < > 这些字符，
// 不转义会把页面结构搞坏。

void htmlEscape(String &out, const char *s) {
    for (const char *p = s; p && *p; p++) {
        switch (*p) {
            case '&':  out += "&amp;";  break;
            case '<':  out += "&lt;";   break;
            case '>':  out += "&gt;";   break;
            case '"':  out += "&quot;"; break;
            case '\'': out += "&#39;";  break;
            default:   out += *p;       break;
        }
    }
}

void replaceAll(String &s, const char *token, const char *value) {
    int idx = 0;
    const size_t tl = strlen(token);
    while ((idx = s.indexOf(token, idx)) >= 0) {
        s = s.substring(0, idx) + String(value) + s.substring(idx + tl);
        idx += strlen(value);
    }
}

void handleConfig() {
    if (gServer.hasArg("reset")) {
        settings::reset();
        logEvent("config reset to defaults");
        gServer.send(200, "text/html; charset=utf-8",
            "<meta charset='utf-8'><body style='background:#0d1117;color:#e6edf3;"
            "font-family:sans-serif;padding:40px;text-align:center'>"
            "<h3>已恢复出厂设置</h3><p>正在重启，随后会进入配网模式。</p>"
            "<p style='color:#8b94a5;font-size:13px'>"
            "重新连 ESP32-Wake-Setup 热点（密码 12345678）即可重新配置。</p>"
            "</body>");
        // 同 handleConfigSave：不依赖浏览器 JS，服务端直接重启
        delay(600);
        ESP.restart();
        return;
    }

    settings::Data &c = settings::get();

    String page(CONFIG_HTML);

    // 逐字段替换。值先转义再塞进去。
    String v;
    v = ""; htmlEscape(v, c.wifiSsid);     replaceAll(page, "@@SSID@@",   v.c_str());
    v = ""; htmlEscape(v, c.wifiPass);     replaceAll(page, "@@PASS@@",   v.c_str());
    v = ""; htmlEscape(v, c.macWifi);      replaceAll(page, "@@MACW@@",   v.c_str());
    v = ""; htmlEscape(v, c.macEth);       replaceAll(page, "@@MACE@@",   v.c_str());
    v = ""; htmlEscape(v, c.targetIp);     replaceAll(page, "@@TIP@@",    v.c_str());
    v = ""; htmlEscape(v, c.targetIpAlt);  replaceAll(page, "@@TIPA@@",   v.c_str());

    replaceAll(page, "@@MQON@@",   c.mqttEnabled ? "checked" : "");
    v = ""; htmlEscape(v, c.mqttHost);     replaceAll(page, "@@MQHOST@@", v.c_str());
    replaceAll(page, "@@MQPORT@@", String(c.mqttPort).c_str());
    v = ""; htmlEscape(v, c.mqttTopic);    replaceAll(page, "@@MQTOPIC@@", v.c_str());
    v = ""; htmlEscape(v, c.mqttToken);    replaceAll(page, "@@MQTOKEN@@", v.c_str());

    replaceAll(page, "@@NFON@@",   c.ntfyEnabled ? "checked" : "");
    v = ""; htmlEscape(v, c.ntfyHost);     replaceAll(page, "@@NFHOST@@", v.c_str());
    v = ""; htmlEscape(v, c.ntfyTopic);    replaceAll(page, "@@NFTOPIC@@", v.c_str());
    v = ""; htmlEscape(v, c.ntfyToken);    replaceAll(page, "@@NFTOKEN@@", v.c_str());

    replaceAll(page, "@@UDP@@", String(c.udpPort).c_str());
    replaceAll(page, "@@VER@@", FW_VERSION);
    replaceAll(page, "@@REP@@", String(c.sendRepeat).c_str());

    gServer.send(200, "text/html; charset=utf-8", page);
}

void handleConfigSave() {
    settings::Data &c = settings::get();
    String err;

    // ---- WiFi ----
    String ssid = gServer.arg("ssid");  ssid.trim();
    String pass = gServer.arg("pass");
    if (ssid.length() == 0) err = "WiFi 名称不能为空";
    if (ssid.length() > 32) err = "WiFi 名称太长（最多 32 字节）";
    if (pass.length() > 64) err = "WiFi 密码太长（最多 64 字节）";

    // ---- MAC ----
    String macw = gServer.arg("macw"); macw.trim();
    String mace = gServer.arg("mace"); mace.trim();
    String nmacw, nmace;
    if (err.length() == 0 && macw.length() > 0) {
        char b[18];
        if (settings::normalizeMac(macw.c_str(), b, sizeof(b))) nmacw = b;
        else err = "WiFi 网卡 MAC 格式不对";
    }
    if (err.length() == 0 && mace.length() > 0) {
        char b[18];
        if (settings::normalizeMac(mace.c_str(), b, sizeof(b))) nmace = b;
        else err = "有线网卡 MAC 格式不对";
    }

    // ---- IP ----
    String tip = gServer.arg("tip"); tip.trim();
    String tipa = gServer.arg("tipa"); tipa.trim();
    IPAddress tmp;
    if (err.length() == 0 && tip.length() > 0 && !tmp.fromString(tip))
        err = "目标 IP 格式不对";
    if (err.length() == 0 && tipa.length() > 0 && !tmp.fromString(tipa))
        err = "备用 IP 格式不对";

    // ---- 远程通道 ----
    bool mqon = gServer.hasArg("mqon");
    String mqhost = gServer.arg("mqhost"); mqhost.trim();
    long mqport = gServer.arg("mqport").toInt();
    String mqtopic = gServer.arg("mqtopic"); mqtopic.trim();
    String mqtoken = gServer.arg("mqtoken"); mqtoken.trim();
    if (err.length() == 0 && mqon) {
        if (mqhost.length() == 0) err = "启用了 MQTT 但没填 Broker 地址";
        if (mqtopic.length() == 0) err = "启用了 MQTT 但没填主题";
        if (mqtoken.length() == 0) err = "启用了 MQTT 但没填校验串";
    }
    if (mqport <= 0 || mqport > 65535) mqport = 1883;

    bool nfon = gServer.hasArg("nfon");
    String nfhost = gServer.arg("nfhost"); nfhost.trim();
    String nftopic = gServer.arg("nftopic"); nftopic.trim();
    String nftoken = gServer.arg("nftoken"); nftoken.trim();
    if (err.length() == 0 && nfon) {
        if (nfhost.length() == 0) err = "启用了 ntfy 但没填服务器";
        if (nftopic.length() == 0) err = "启用了 ntfy 但没填话题";
        if (nftoken.length() == 0) err = "启用了 ntfy 但没填校验串";
    }

    long udp = gServer.arg("udp").toInt();
    long rep = gServer.arg("rep").toInt();
    if (udp <= 0 || udp > 65535) udp = 9329;
    if (rep <= 0 || rep > 16)    rep = 4;

    // ---- 有错就返回错误页 ----
    if (err.length() > 0) {
        String h = "<!DOCTYPE html><meta charset='utf-8'>"
                   "<body style='background:#0d1117;color:#e6edf3;"
                   "font-family:system-ui,sans-serif;padding:40px;"
                   "max-width:520px;margin:0 auto'>"
                   "<h3 style='color:#f85149'>保存失败</h3><p>";
        htmlEscape(h, err.c_str());
        h += "</p><p><a href='/config' style='color:#4f8cff'>返回修改</a></p></body>";
        gServer.send(400, "text/html; charset=utf-8", h);
        return;
    }

    // ---- 写入 settings（先改内存，再落盘）----
    snprintf(c.wifiSsid, sizeof(c.wifiSsid), "%s", ssid.c_str());
    snprintf(c.wifiPass, sizeof(c.wifiPass), "%s", pass.c_str());
    snprintf(c.macWifi,  sizeof(c.macWifi),  "%s", nmacw.c_str());
    snprintf(c.macEth,   sizeof(c.macEth),   "%s", nmace.c_str());
    snprintf(c.targetIp,    sizeof(c.targetIp),    "%s", tip.c_str());
    snprintf(c.targetIpAlt, sizeof(c.targetIpAlt), "%s", tipa.c_str());

    c.mqttEnabled = mqon;
    snprintf(c.mqttHost,  sizeof(c.mqttHost),  "%s", mqhost.c_str());
    c.mqttPort = (uint16_t)mqport;
    snprintf(c.mqttTopic, sizeof(c.mqttTopic), "%s", mqtopic.c_str());
    snprintf(c.mqttToken, sizeof(c.mqttToken), "%s", mqtoken.c_str());

    c.ntfyEnabled = nfon;
    snprintf(c.ntfyHost,  sizeof(c.ntfyHost),  "%s", nfhost.c_str());
    snprintf(c.ntfyTopic, sizeof(c.ntfyTopic), "%s", nftopic.c_str());
    snprintf(c.ntfyToken, sizeof(c.ntfyToken), "%s", nftoken.c_str());

    c.udpPort    = (uint16_t)udp;
    c.sendRepeat = (uint8_t)rep;

    bool ok = settings::save();
    logEvent("config saved %s", ok ? "ok" : "FAILED");

    String h = "<!DOCTYPE html><meta charset='utf-8'>"
               "<body style='background:#0d1117;color:#e6edf3;"
               "font-family:system-ui,sans-serif;padding:40px;"
               "max-width:520px;margin:0 auto;text-align:center'>";
    if (ok) {
        h += "<h3 style='color:#3fb950'>保存成功，正在重启…</h3>"
             "<p>ESP32 会重新连接 WiFi，页面将自动跳转。</p>"
             "<p style='color:#8b94a5;font-size:13px'>"
             "如果换了 WiFi，IP 可能变化，需要在路由器里查一下。</p>"
             "<p style='color:#8b94a5;font-size:13px'>"
             "30 秒后如果打不开，重新连 ESP32-Wake-Setup 热点检查配置。</p>";
    } else {
        h += "<h3 style='color:#f85149'>写入失败</h3>"
             "<p>NVS 写入出错，可能是 flash 空间不足。</p>";
    }
    h += "</body>";
    gServer.send(200, "text/html; charset=utf-8", h);

    // 关键：不能依赖浏览器执行 JS 跳转 /reboot ——
    // 用 curl / 脚本提交时不会执行 JS，配置就永远不生效。
    // 这里直接在服务端重启（先把响应发出去，再等一会儿）。
    if (ok) {
        delay(600);
        ESP.restart();
    }
}

// 局域网设备扫描（配置页的「自动发现」按钮调这个）
// 返回 JSON: {"devices":[{"ip":"...","mac":"...","win":true},...]}
void handleScan() {
    int n = lanscan::scan();

    String json = "{\"devices\":[";
    for (int i = 0; i < n; i++) {
        const lanscan::Device *d = lanscan::at(i);
        if (!d) continue;
        if (i) json += ',';
        json += "{\"ip\":\"";
        json += d->ip;
        json += "\",\"mac\":\"";
        json += d->mac;
        json += "\",\"win\":";
        json += d->isWindows ? "true" : "false";
        json += "}";
    }
    json += "]}";

    gServer.send(200, "application/json", json);
    logEvent("scan: %d devices", n);
}

// WiFi 扫描（配置页的「扫描 WiFi」按钮调这个）
// 返回 JSON: {"ssids":[{"s":"名称","r":-58,"ch":6,"enc":true},...]}
//
// 用 scanNetworks(false) = 被动扫描，只收信标不做主动探测。
// 主动扫描（true）虽然能发现隐藏网络，但要 10 秒以上，还会打断 STA 连接。
// 对「选一个要连的 WiFi」这个用途，被动扫描（约 2-3 秒）完全够。
void handleScanWifi() {
    int n = WiFi.scanNetworks(false);

    String json = "{\"ssids\":[";
    int emitted = 0;
    for (int i = 0; i < n; i++) {
        String ssid = WiFi.SSID(i);
        if (ssid.length() == 0) continue;
        if (emitted) json += ',';
        json += "{\"s\":";
        jsonEsc(json, ssid.c_str());
        json += ",\"r\":" + String(WiFi.RSSI(i));
        json += ",\"ch\":" + String(WiFi.channel(i));
        json += ",\"enc\":" + String(WiFi.encryptionType(i) != WIFI_AUTH_OPEN ? "true" : "false");
        json += "}";
        emitted++;
        if (emitted >= 20) break;
    }
    json += "]}";

    WiFi.scanDelete();
    gServer.send(200, "application/json", json);
}

// 重启（配置保存后用）
void handleReboot() {
    gServer.send(200, "text/plain; charset=utf-8", "rebooting...");
    delay(300);
    ESP.restart();
}

void handleWake() {
    // 立即返回，真正的发包在 loop 里分步做（不阻塞 HTTP）
    //   ?for=N   持续发 N 秒（每轮之间约间隔 1 秒）
    //   ?delay=N N 秒后才开始发
    String forArg   = gServer.arg("for");
    String delayArg = gServer.arg("delay");

    int loopSec = 0;
    if (forArg.length() > 0) {
        loopSec = forArg.toInt();
        if (loopSec < 0)   loopSec = 0;
        if (loopSec > 300) loopSec = 300;
    }

    int delaySec = 0;
    if (delayArg.length() > 0) {
        delaySec = delayArg.toInt();
        if (delaySec < 0)   delaySec = 0;
        if (delaySec > 600) delaySec = 600;
    }

    g_pendingSrc   = SRC_WEB;
    g_pendingLoop  = (uint16_t)loopSec;
    g_pendingDelay = (uint32_t)delaySec;
    g_pendingStart = true;

    // 预估包数：两块网卡 × 两种广播 × 两端口 × SEND_REPEAT
    //           + 两块网卡 × 两端口 × SEND_REPEAT（单播，只打在线那个 IP）
    //           + 4 个探测
    const int rep = settings::get().sendRepeat;
    const int total = 2 * 2 * 2 * rep + 2 * 2 * rep + 4;

    String json = "{\"ok\":true,\"total\":" + String(total);
    if (loopSec > 0)  json += ",\"loop\":"  + String(loopSec);
    if (delaySec > 0) json += ",\"delay\":" + String(delaySec);
    json += "}";
    gServer.send(200, "application/json", json);
    logEvent("http /wake for=%d delay=%d", loopSec, delaySec);
}

// 安全地把字符串塞进 JSON
void jsonEsc(String &out, const char *s) {
    out += '"';
    for (const char *p = s; *p; p++) {
        if (*p == '"' || *p == '\\') { out += '\\'; out += *p; }
        else if ((uint8_t)*p < 0x20)  { out += ' '; }
        else                          { out += *p; }
    }
    out += '"';
}

void handleStats() {
    String json = "{";
    json += "\"version\":\"" + String(FW_VERSION) + "\",";
    json += "\"count\":"  + String(g_wakeCount) + ",";
    json += "\"uptime\":" + String(millis()) + ",";
    json += "\"rssi\":"   + String(WiFi.RSSI()) + ",";
    json += "\"ip\":\""   + WiFi.localIP().toString() + "\",";
    json += "\"target\":\"" + String(settings::get().targetIp) + "\",";
    json += "\"bootkey\":" + String(g_bootKeyWorks ? "true" : "false") + ",";

    // 当前任务
    json += "\"job\":{";
    json += "\"active\":" + String(g_job.active ? "true" : "false") + ",";
    json += "\"id\":"     + String(g_job.id) + ",";
    json += "\"src\":\""  + String(sourceName(g_job.source)) + "\",";
    json += "\"phase\":\"" + String(phaseName(g_job.phase)) + "\",";
    json += "\"sent\":"   + String(g_job.sent) + ",";
    json += "\"total\":"  + String(g_job.total) + ",";
    json += "\"fail\":"   + String(g_job.failed) + ",";
    uint16_t pct = (g_job.total > 0)
                       ? (uint16_t)((uint32_t)g_job.idx * 100 / g_job.total)
                       : 0;
    json += "\"pct\":"    + String(pct);
    json += "},";

    // 上一次结果
    json += "\"last\":{";
    json += "\"has\":"   + String(g_job.hasLast ? "true" : "false") + ",";
    json += "\"ok\":"    + String(g_job.lastOk ? "true" : "false") + ",";
    json += "\"src\":\"" + String(sourceName(g_job.lastSrc)) + "\",";
    json += "\"sent\":"  + String(g_job.lastSent) + ",";
    json += "\"total\":" + String(g_job.lastTotal) + ",";
    json += "\"fail\":"  + String(g_job.lastFail) + ",";
    uint32_t ago = g_job.hasLast ? (millis() - g_job.lastEndMs) : 0;
    json += "\"ago_s\":" + String(ago / 1000);
    json += "},";

    // 延迟 / 循环
    json += "\"delay\":{";
    if (g_delayUntil != 0) {
        uint32_t left = (int32_t)(g_delayUntil - millis()) > 0
                            ? (g_delayUntil - millis())
                            : 0;
        json += "\"active\":true,\"left\":" + String(left / 1000);
    } else {
        json += "\"active\":false,\"left\":0";
    }
    json += "},";
    json += "\"loop\":{";
    if (g_loopUntil != 0) {
        uint32_t left = (int32_t)(g_loopUntil - millis()) > 0
                            ? (g_loopUntil - millis())
                            : 0;
        json += "\"active\":true,\"left\":" + String(left / 1000);
    } else {
        json += "\"active\":false,\"left\":0";
    }
    json += "},";

    // 探测结果：电脑到底醒了没有
    json += "\"probe\":{";
    json += "\"state\":\"";
    switch (g_probe.state) {
        case PR_WAIT:   json += "waiting"; break;
        case PR_RESULT: json += "done";    break;
        default:        json += "idle";    break;
    }
    json += "\",";
    json += "\"has\":"  + String(g_probe.hasResult ? "true" : "false") + ",";
    json += "\"woke\":" + String(g_probe.woke ? "true" : "false");
    json += "},";

    // 持续在线状态（页面主要靠这个判断"电脑醒着还是睡着"）
    // 用 TCP 应用层探测得出，不是 ARP（ARP 会被网卡的 ARP Offload 骗）
    json += "\"online\":{";
    json += "\"known\":" + String(g_onlineKnown ? "true" : "false") + ",";
    json += "\"up\":"    + String(g_online ? "true" : "false") + ",";
    uint32_t sinceChg = g_onlineKnown ? (millis() - g_onlineChangedMs) : 0;
    json += "\"since\":" + String(sinceChg / 1000) + ",";
    json += "\"ip\":\"" + String(g_onlineIp ? g_onlineIp : "") + "\",";
    json += "\"port\":" + String(g_onHitPort);
    json += "},";

    // 远程唤醒通道状态。页面/dev 会显示，方便判断「从外面能不能叫醒」
    json += "\"mqtt\":{";
    json += "\"on\":"      + String(mqttwake::connected() ? "true" : "false") + ",";
    json += "\"msgs\":"    + String(mqttwake::msgCount()) + ",";
    json += "\"conns\":"   + String(mqttwake::connCount()) + ",";
    json += "\"drops\":"   + String(mqttwake::dropCount()) + ",";
    // 注意：jsonEsc 自己会加上首尾引号，这里不要再手动加
    json += "\"topic\":";
    jsonEsc(json, settings::get().mqttTopic);
    json += ",";
    json += "\"last\":";
    jsonEsc(json, mqttwake::lastMsg());
    json += "},";

    // ntfy 通道状态（给 iOS 快捷指令用）
    json += "\"ntfy\":{";
    json += "\"on\":"   + String(ntfywake::ok() ? "true" : "false") + ",";
    json += "\"ok\":"   + String(ntfywake::okCount()) + ",";
    json += "\"fail\":" + String(ntfywake::failCount()) + ",";
    json += "\"wakes\":" + String(ntfywake::wakeCount()) + ",";
    json += "\"topic\":";
    jsonEsc(json, settings::get().ntfyTopic);
    json += ",";
    json += "\"err\":";
    jsonEsc(json, ntfywake::lastErr());
    json += "},";

    // 事件日志（按时间顺序）
    json += "\"log\":[";
    for (uint8_t i = 0; i < g_logCount; i++) {
        if (i) json += ',';
        jsonEsc(json, logAt(i));
    }
    json += "]}";

    gServer.send(200, "application/json", json);
}

void handleLog() {
    String txt;
    for (uint8_t i = 0; i < g_logCount; i++) {
        txt += logAt(i);
        txt += '\n';
    }
    txt += "\n";
    // 从配置里读，不要写死 MAC（曾经写死过，改配置后日志就不对了）
    txt += String("mac_wifi=") +
           String(MAC_WIFI[0], HEX) + ":" + String(MAC_WIFI[1], HEX) + ":" +
           String(MAC_WIFI[2], HEX) + ":" + String(MAC_WIFI[3], HEX) + ":" +
           String(MAC_WIFI[4], HEX) + ":" + String(MAC_WIFI[5], HEX) + "\n";
    txt += String("target_ip=") + settings::get().targetIp + "\n";
    txt += String("uptime_s=") + String(millis() / 1000) + "\n";
    txt += String("storms_done=") + String(g_wakeCount) + "\n";
    gServer.send(200, "text/plain; charset=utf-8", txt);
}

void handleNotFound() {
    gServer.send(404, "text/plain", "not found");
}

// ============================================================ 串口
void pollSerial() {
    static char cmd[16];
    static uint8_t idx = 0;

    while (Serial.available()) {
        char c = (char)Serial.read();
        if (c == '\r' || c == '\n') {
            cmd[idx] = 0;
            if (idx > 0) {
                String s(cmd);
                s.trim();
                s.toLowerCase();
                if (s == "wake" || s == "w") {
                    g_pendingSrc   = SRC_SERIAL;
                    g_pendingLoop  = 0;
                    g_pendingDelay = 0;
                    g_pendingStart = true;
                } else if (s == "info" || s == "i") {
                    Serial.printf("[info] ip=%s rssi=%d ch=%d woke=%lu up=%lus\n",
                                  WiFi.localIP().toString().c_str(), WiFi.RSSI(),
                                  WiFi.channel(), (unsigned long)g_wakeCount,
                                  (unsigned long)(millis() / 1000));
                    Serial.printf("[info] bootkey %s\n",
                                  g_bootKeyWorks ? "OK" : "NOT DETECTED");
                    Serial.printf("[info] job active=%d sent=%u/%u fail=%u\n",
                                  (int)g_job.active, g_job.sent, g_job.total, g_job.failed);
                } else if (s == "log") {
                    for (uint8_t i = 0; i < g_logCount; i++) {
                        Serial.printf("  %s\n", logAt(i));
                    }
                } else if (s == "mqtt") {
                    settings::Data &sc = settings::get();
                    if (sc.mqttEnabled) {
                        Serial.printf("[mqtt] host=%s:%u\n", sc.mqttHost, sc.mqttPort);
                        Serial.printf("[mqtt] topic=%s\n", sc.mqttTopic);
                        Serial.printf("[mqtt] connected=%d msgs=%lu conns=%lu drops=%lu\n",
                                      (int)mqttwake::connected(),
                                      (unsigned long)mqttwake::msgCount(),
                                      (unsigned long)mqttwake::connCount(),
                                      (unsigned long)mqttwake::dropCount());
                        Serial.printf("[mqtt] last=\"%s\"\n", mqttwake::lastMsg());
                    } else {
                        Serial.println("[mqtt] disabled (enable it at /config)");
                    }
                } else if (s == "scan") {
                    int n = WiFi.scanNetworks();
                    for (int i = 0; i < n; i++) {
                        Serial.printf("  %-28s ch%-3d %d dBm\n",
                                      WiFi.SSID(i).c_str(), WiFi.channel(i), WiFi.RSSI(i));
                    }
                    WiFi.scanDelete();
                } else {
                    Serial.println("[cmd] wake | info | log | mqtt | scan");
                }
            }
            idx = 0;
        } else if (idx < sizeof(cmd) - 1) {
            cmd[idx++] = c;
        }
    }
}

// ============================================================ MQTT 回调
// 注意：这个函数被 PubSubClient 在自己的上下文中调用，此时正在
// mqtt.loop() 里。绝不能在这里做重活（发包、网络请求），
// 只能设置标志位，让主 loop 之后去执行。
static void onMqttWake(uint16_t loopSec, const char *reason) {
    g_pendingSrc   = SRC_MQTT;
    g_pendingLoop  = loopSec;
    g_pendingDelay = 0;
    g_pendingStart = true;
    logEvent("mqtt wake (loop=%u)", loopSec);
}

// ============================================================ ntfy 回调
// 同样是「只设标志位」。ntfy poll() 会在 loop 里同步发 HTTP 请求（最多
// 阻塞几秒），所以更不能在这里做重活 —— 否则会把网页一起拖住。
static void onNtfyWake(uint16_t loopSec, const char *reason) {
    g_pendingSrc   = SRC_NTFY;
    g_pendingLoop  = loopSec;
    g_pendingDelay = 0;
    g_pendingStart = true;
    logEvent("ntfy wake (loop=%u)", loopSec);
}

// ============================================================ 配网模式
// WiFi 没配 / 连不上时进这里：ESP32 自己开一个热点，
// 手机连上去打开 192.168.4.1 就能填 WiFi。
//
// 为什么不让用户「先改 config.h 再烧录」：
//   那样每个用户都得装 PlatformIO、会改代码。开箱即用的做法是
//   烧同一份通用固件，第一次上电自己配。
static void startSetupAP() {
    WiFi.mode(WIFI_AP);
    delay(100);

    const char *apPass = SETUP_AP_PASS;
    bool ok;
    if (apPass && strlen(apPass) >= 8) {
        ok = WiFi.softAP(SETUP_AP_SSID, apPass);
    } else {
        ok = WiFi.softAP(SETUP_AP_SSID);   // 开放热点
    }

    IPAddress ip = WiFi.softAPIP();
    Serial.println();
    Serial.println("=================================================");
    Serial.println("  配网模式");
    Serial.printf("  热点: %s\n", SETUP_AP_SSID);
    if (apPass && strlen(apPass) >= 8) {
        Serial.printf("  密码: %s\n", apPass);
    } else {
        Serial.println("  密码: (无，开放热点)");
    }
    Serial.printf("  打开: http://%s/\n", ip.toString().c_str());
    Serial.println("=================================================");
    Serial.println();

    logEvent("setup AP started %s", ok ? "ok" : "FAIL");

    gServer.begin();
    digitalWrite(PIN_STATUS_LED, HIGH);   // 常亮表示配网模式
}

} // namespace

// ============================================================ setup
void setup() {
    Serial.begin(115200);
    delay(300);
    g_bootMs = millis();

    pinMode(PIN_WAKE_BUTTON, INPUT_PULLUP);
    pinMode(PIN_STATUS_LED, OUTPUT);
    digitalWrite(PIN_STATUS_LED, LOW);

    Serial.println();
    Serial.println("==========================================");
    Serial.printf(" %s  v%s\n", FW_NAME, FW_VERSION);
    Serial.println(" Web + WoWLAN + WoL + Remote Wake");
    Serial.println("=========================================");
    Serial.printf("[cfg] WiFi MAC = %02X:%02X:%02X:%02X:%02X:%02X\n",
                  MAC_WIFI[0], MAC_WIFI[1], MAC_WIFI[2], MAC_WIFI[3], MAC_WIFI[4], MAC_WIFI[5]);
    Serial.printf("[cfg] Eth  MAC = %02X:%02X:%02X:%02X:%02X:%02X\n",
                  MAC_ETH[0], MAC_ETH[1], MAC_ETH[2], MAC_ETH[3], MAC_ETH[4], MAC_ETH[5]);
    Serial.printf("[cfg] target IP = %s\n", settings::get().targetIp);
    Serial.printf("[cfg] ssid      = %s\n", settings::get().wifiSsid);

    // ---- 注册路由（STA 和 AP 两种模式都要用，先注册）----
    gServer.on("/",       HTTP_GET,  handleRoot);
    gServer.on("/wake",   HTTP_POST, handleWake);
    gServer.on("/stats",  HTTP_GET,  handleStats);
    gServer.on("/log",    HTTP_GET,  handleLog);
    gServer.on("/dev",    HTTP_GET,  handleDev);
    gServer.on("/config", HTTP_GET,  handleConfig);
    gServer.on("/config", HTTP_POST, handleConfigSave);
    gServer.on("/reboot", HTTP_GET,  handleReboot);
    gServer.on("/api/scan-lan",  HTTP_GET, handleScan);
    gServer.on("/api/scan-wifi", HTTP_GET, handleScanWifi);
    gServer.onNotFound(handleNotFound);

    const char *ssid = settings::get().wifiSsid;

    // ---- 没有配置 WiFi：直接进配网模式 ----
    if (ssid[0] == 0 || strcmp(ssid, "YOUR_WIFI_SSID") == 0) {
        Serial.println("[wifi] 没有配置 WiFi，进入配网模式");
        startSetupAP();
        return;
    }

    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);
    WiFi.begin(ssid, settings::get().wifiPass);

    Serial.print("[wifi] connecting");
    uint32_t start = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start < 25000) {
        delay(300);
        Serial.print('.');
    }
    Serial.println();

    if (WiFi.status() != WL_CONNECTED) {
        // 连不上也进配网模式 —— 这样密码填错了还能救回来
        Serial.println("[wifi] FAILED，进入配网模式");
        startSetupAP();
        return;
    }

    Serial.printf("[wifi] OK  ip=%s  rssi=%d  ch=%d\n",
                  WiFi.localIP().toString().c_str(), WiFi.RSSI(), WiFi.channel());
    gUdp.begin(settings::get().udpPort);
    Serial.printf("[udp]  listening on %u\n", settings::get().udpPort);

    // 远程唤醒：订阅 MQTT 主题。
    // 这里只做初始化，真正的连接在 loop 里（非阻塞重连）。
    mqttwake::begin(onMqttWake);
    if (settings::get().mqttEnabled) {
        Serial.printf("[mqtt] %s:%u  topic=%s\n",
                      settings::get().mqttHost, settings::get().mqttPort,
                      settings::get().mqttTopic);
    }

    // 远程唤醒：ntfy 通道，给 iOS 快捷指令用（HTTP 轮询）
    ntfywake::begin(onNtfyWake);
    if (settings::get().ntfyEnabled) {
        Serial.printf("[ntfy] https://%s/%s\n",
                      settings::get().ntfyHost, settings::get().ntfyTopic);
    }

    gServer.begin();
    Serial.println();
    Serial.println("=================================================");
    Serial.printf("  浏览器打开:  http://%s/\n", WiFi.localIP().toString().c_str());
    Serial.printf("  首次配置:    http://%s/config\n", WiFi.localIP().toString().c_str());
    Serial.println("=================================================");
    logEvent("boot ok ip=%s rssi=%d", WiFi.localIP().toString().c_str(), WiFi.RSSI());

    Serial.println();
    Serial.println("触发：网页按钮 / 串口 wake / UDP / BOOT 键 / 远程消息");
    Serial.println("[ready]");
}
// ============================================================ loop
void loop() {
    pollSerial();
    gServer.handleClient();   // 配网模式下也要响应，否则用户打不开配置页

    // 配网模式下不做业务逻辑：没有 WiFi、没有目标配置，
    // 发包和探测都是空转，还会让页面看起来"有数据"，误导用户。
    if (WiFi.getMode() == WIFI_AP) {
        delay(5);
        return;
    }

    // ---- 远程唤醒（MQTT 推送）----
    // 非阻塞：断线时只在重试间隔到了才尝试连接，不会拖慢上面的 handleClient
    mqttwake::poll();

    // ---- 远程唤醒（ntfy 轮询，给 iOS 快捷指令）----
    // 必须传 g_job.active：发包期间跳过轮询。
    // HTTPClient::GET() 是同步阻塞的（TLS + 等响应最坏 4 秒），
    // 如果让它插进发包过程，会把 52 包的节奏从 1.3 秒拖到 50 秒以上。
    // 实测踩过这个坑，别改掉 busy 参数。
    ntfywake::poll(g_job.active);

    // ---- 处理新的唤醒请求（在 HTTP 回调之外做，避免阻塞响应）----
    if (g_pendingStart) {
        g_pendingStart = false;
        if (g_pendingDelay > 0) {
            g_delayUntil      = millis() + g_pendingDelay * 1000UL;
            g_pendingDelaySec = (uint16_t)g_pendingDelay;
            g_pendingLoopSec  = g_pendingLoop;
            logEvent("armed: delay=%us loop=%us", g_pendingDelaySec, g_pendingLoopSec);
        } else {
            if (g_pendingLoop > 0) {
                g_loopUntil = millis() + (uint32_t)g_pendingLoop * 1000UL;
                g_loopSec   = g_pendingLoop;
                logEvent("loop mode: %us", g_loopSec);
            }
            startJob(g_pendingSrc);
        }
    }

    // ---- 延迟阶段 ----
    if (g_delayUntil != 0 && (int32_t)(millis() - g_delayUntil) >= 0) {
        g_delayUntil = 0;
        logEvent("delay elapsed -> firing");
        if (g_pendingLoopSec > 0) {
            g_loopUntil = millis() + (uint32_t)g_pendingLoopSec * 1000UL;
            g_loopSec   = g_pendingLoopSec;
            logEvent("loop mode: %us", g_loopSec);
        }
        startJob(SRC_DELAY);
    }

    // ---- 持续模式：上一轮发完后隔一会儿再来一轮 ----
    if (g_loopUntil != 0) {
        if ((int32_t)(millis() - g_loopUntil) >= 0) {
            g_loopUntil = 0;
            logEvent("loop END");
        } else if (!g_job.active) {
            static uint32_t lastBurst = 0;
            if (millis() - lastBurst >= 900) {
                lastBurst = millis();
                startJob(SRC_LOOP);
            }
        }
    }

    // ---- 发包（每次 loop 最多 1 包）----
    pollJob();

    // ---- 探测电脑醒没醒（非阻塞状态机）----
    pollProbe();

    // ---- 持续刷新目标机在线状态（页面用）----
    pollOnline();

    // ---- BOOT 键（记录这块板子有没有这个键）----
    static bool wasDown = false;
    const bool down = (digitalRead(PIN_WAKE_BUTTON) == LOW);
    if (down && !wasDown) {
        if (!g_bootKeyWorks) {
            g_bootKeyWorks = true;
            Serial.println("[boot] BOOT 键可用");
            logEvent("boot key detected");
        }
        if (!g_job.active) {
            g_pendingSrc   = SRC_BUTTON;
            g_pendingLoop  = 0;
            g_pendingDelay = 0;
            g_pendingStart = true;
        }
    }
    wasDown = down;

    // ---- UDP 触发 ----
    int size = gUdp.parsePacket();
    if (size > 0) {
        char buf[32] = {0};
        int len = gUdp.read(buf, sizeof(buf) - 1);
        if (len > 0) buf[len] = 0;
        logEvent("udp from %s", gUdp.remoteIP().toString().c_str());
        if (!g_job.active) {
            g_pendingSrc   = SRC_UDP;
            g_pendingLoop  = 0;
            g_pendingDelay = 0;
            g_pendingStart = true;
        }
    }

    // ---- WiFi 重连 ----
    static uint32_t lastCheck = 0;
    if (millis() - lastCheck > 10000) {
        lastCheck = millis();
        if (WiFi.status() != WL_CONNECTED) {
            Serial.println("[wifi] reconnecting...");
            logEvent("wifi lost, reconnecting");
            WiFi.reconnect();
        }
    }

    // ---- 心跳灯：空闲慢闪，发包时常亮 ----
    const bool busy = g_job.active || g_delayUntil != 0 || g_loopUntil != 0;
    if (busy) {
        digitalWrite(PIN_STATUS_LED, HIGH);
    } else {
        static uint32_t lastBlink = 0;
        static bool led = false;
        if (millis() - lastBlink > 1500) {
            lastBlink = millis();
            led = !led;
            digitalWrite(PIN_STATUS_LED, led ? HIGH : LOW);
        }
    }

    delay(2);   // 让出 CPU 给 WiFi 栈，但保持 loop 足够快
}
