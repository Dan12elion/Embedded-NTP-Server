#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""NTP 查询小工具（只用标准库）：打印 stratum/LI/refid 与 offset，便于验证本机 NTP 服务。

用法:
    python tools/ntp_query.py 192.168.110.7
    python tools/ntp_query.py 192.168.110.7 5      # 连续 5 次
"""
import datetime
import socket
import struct
import sys
import time

NTP_DELTA = 2208988800  # 1900-01-01 到 1970-01-01 的秒数


def query(server, timeout=2.0):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.settimeout(timeout)
    packet = b"\x1b" + 47 * b"\x00"          # LI=0, VN=3, Mode=3(client)
    t_send = time.time()
    s.sendto(packet, (server, 123))
    data, _ = s.recvfrom(1024)
    t_recv = time.time()
    s.close()
    if len(data) < 48:
        raise RuntimeError("NTP 应答长度不足: %d" % len(data))

    li = (data[0] >> 6) & 0x03
    vn = (data[0] >> 3) & 0x07
    mode = data[0] & 0x07
    stratum = data[1]
    poll = struct.unpack("b", data[2:3])[0]
    precision = struct.unpack("b", data[3:4])[0]
    root_delay = struct.unpack("!I", data[4:8])[0] / 65536.0
    root_disp = struct.unpack("!I", data[8:12])[0] / 65536.0
    refid = data[12:16]

    def ts(off):
        sec, frac = struct.unpack("!II", data[off:off + 8])
        if sec == 0 and frac == 0:
            return None
        return (sec - NTP_DELTA) + frac / 2.0 ** 32

    t_ref, t_rx, t_tx = ts(16), ts(32), ts(40)
    return {
        "li": li, "vn": vn, "mode": mode, "stratum": stratum,
        "poll": poll, "precision": precision,
        "root_delay_ms": root_delay * 1000.0,
        "root_disp_ms": root_disp * 1000.0,
        "refid": refid,
        "t_ref": t_ref, "t_rx": t_rx, "t_tx": t_tx,
        "t_send": t_send, "t_recv": t_recv,
    }


def fmt(t):
    if t is None:
        return "-"
    return datetime.datetime.fromtimestamp(t, datetime.timezone.utc).strftime("%Y-%m-%d %H:%M:%S.%f")[:-3]


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        sys.exit(1)
    server = sys.argv[1]
    count = int(sys.argv[2]) if len(sys.argv) > 2 else 1
    print("target: %s:123" % server)
    for i in range(count):
        r = query(server)
        offset = r["t_tx"] - r["t_send"]
        delay = r["t_recv"] - r["t_send"]
        print("[%d] LI=%d VN=%d Mode=%d Stratum=%d Poll=%d Prec=%d refid=%r"
              % (i + 1, r["li"], r["vn"], r["mode"], r["stratum"],
                 r["poll"], r["precision"], r["refid"]))
        print("    rootDelay=%.3f ms rootDisp=%.3f ms" %
              (r["root_delay_ms"], r["root_disp_ms"]))
        print("    ref=%s  rx=%s  tx=%s" % (fmt(r["t_ref"]), fmt(r["t_rx"]), fmt(r["t_tx"])))
        print("    offset(服务器-本机)≈%+.3f s  往返延迟≈%.1f ms"
              % (offset, delay * 1000.0))


if __name__ == "__main__":
    main()
