#!/usr/bin/env python3
"""Join an AES67 multicast stream and report per-packet RTP timestamp deltas,
sequence deltas and inter-arrival gaps: distinguishes whole-packet loss
(seq jumps) from timestamp pacing errors (ts advancing without payload).

usage: aes67_tsprobe.py <group> <port> <local_ip> [seconds]
"""
import collections, socket, struct, sys, time


def main():
    group, port, local_ip = sys.argv[1], int(sys.argv[2]), sys.argv[3]
    seconds = float(sys.argv[4]) if len(sys.argv) > 4 else 6.0
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("", port))
    s.setsockopt(socket.IPPROTO_IP, socket.IP_ADD_MEMBERSHIP,
                 struct.pack("4s4s", socket.inet_aton(group), socket.inet_aton(local_ip)))
    s.settimeout(1.0)

    ts_d = collections.Counter(); seq_d = collections.Counter(); ia = collections.Counter()
    n = 0; last = None; t0 = time.time(); first_arr = None; last_arr = None
    wrap = 1 << 32
    while time.time() - t0 < seconds:
        try:
            d, addr = s.recvfrom(2048)
        except socket.timeout:
            continue
        seq = struct.unpack(">H", d[2:4])[0]
        ts = struct.unpack(">I", d[4:8])[0]
        now = time.time()
        if first_arr is None:
            first_arr = now
        last_arr = now
        n += 1
        if last:
            tsd = (ts - last[1]) % wrap
            if tsd < wrap // 2:
                ts_d[tsd] += 1
            else:
                ts_d["backwards(%d)" % tsd] += 1
            sd = (seq - last[0]) & 0xFFFF
            seq_d[sd] += 1
            dt = round((now - last[2]) * 1000)
            ia[dt] += 1
        last = (seq, ts, now)

    dur = last_arr - first_arr
    print(f"packets {n} over {dur:.2f}s = {n/dur:.1f}/s")
    print("ts deltas:", sorted(ts_d.items(), key=lambda kv: str(type(kv[0])) + str(kv[0]))[:12])
    print("seq deltas:", sorted(seq_d.items(), key=lambda kv: str(type(kv[0])) + str(kv[0]))[:12])
    print("inter-arrival ms histogram:", sorted(ia.items())[:20])
    print("(arrivals >5ms:", sum(v for k, v in ia.items() if k > 5), ")")


if __name__ == "__main__":
    main()
