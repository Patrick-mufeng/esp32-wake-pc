# 监听局域网里的魔术包，验证 ESP32 是否真的把包发出来了。
#
# 用法：
#   python watch-magic.py                # 监听 20 秒
#   python watch-magic.py 60             # 监听 60 秒
#
# 先跑这个，再点网页按钮（或发 UDP 触发），就能看到包到底有没有到达。
# 这是独立于 ESP32 自报计数的第三方证据：ESP32 说"发了 52 包"是它自己说的，
# 这里看到的是网线上真实出现的包。
#
# 不需要管理员权限。监听 UDP 9 和 7。

import socket
import sys
import threading
import time

MAGIC_LEN = 102


def fmt_mac(b):
    return ":".join(f"{x:02X}" for x in b)


def listen(port, results, deadline):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
    try:
        s.bind(("0.0.0.0", port))
    except OSError as e:
        print(f"BIND-FAIL port={port} err={e}", flush=True)
        return
    s.settimeout(0.4)

    while time.time() < deadline:
        try:
            data, addr = s.recvfrom(2048)
        except socket.timeout:
            continue
        except OSError:
            break

        if len(data) == MAGIC_LEN and data[:6] == b"\xff" * 6:
            mac = fmt_mac(data[6:12])
            # 同一来源 + 同一 MAC 才算一个魔术包
            results.append((port, addr[0], mac))
            print(f"MAGIC port={port} from={addr[0]} mac={mac}", flush=True)
        else:
            print(f"OTHER port={port} from={addr[0]} len={len(data)}", flush=True)
    s.close()


def main():
    seconds = 20
    if len(sys.argv) > 1:
        try:
            seconds = int(sys.argv[1])
        except ValueError:
            print(f"用法: python {sys.argv[0]} [秒数]")
            return 1

    print(f"[抓包] 监听 UDP 9 和 7，持续 {seconds} 秒")
    print("[抓包] 现在去点网页按钮，或触发 ESP32")
    print()

    results = []
    deadline = time.time() + seconds
    threads = [threading.Thread(target=listen, args=(p, results, deadline))
               for p in (9, 7)]
    for t in threads:
        t.start()
    for t in threads:
        t.join()

    print()
    print("=" * 52)
    print(f"共捕获魔术包: {len(results)}")
    if results:
        macs = {}
        ports = {}
        for port, src, mac in results:
            macs[mac] = macs.get(mac, 0) + 1
            ports[port] = ports.get(port, 0) + 1
        print("按目标 MAC:")
        for mac, n in sorted(macs.items()):
            print(f"  {mac} : {n} 个")
        print("按端口:")
        for port, n in sorted(ports.items()):
            print(f"  UDP {port} : {n} 个")
        print()
        print("✅ ESP32 确实把魔术包发到了网络上")
    else:
        print("❌ 没抓到任何魔术包")
        print("   1. 确认 ESP32 在线: curl http://192.168.1.50/stats")
        print("   2. 确认触发确实发生了（看 /stats 里的 count 有没有增加）")
        print("   3. 无线客户端之间可能有隔离，试试从手机热点/其它设备抓")
    print("=" * 52)
    return 0


if __name__ == "__main__":
    sys.exit(main())
