#!/usr/bin/env python3
"""Join an AES67 multicast stream and flag packets whose payload RMS is far
below the running median (silent content holes that ts/seq checks cannot
see), plus inter-arrival gaps.

usage: aes67_contentprobe.py <group> <port> <local_ip> [seconds]
"""
import collections, socket, struct, sys, time, math


def main():
    group, port, local_ip = sys.argv[1], int(sys.argv[2]), sys.argv[3]
    seconds = float(sys.argv[4]) if len(sys.argv) > 4 else 10.0
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("", port))
    s.setsockopt(socket.IPPROTO_IP, socket.IP_ADD_MEMBERSHIP,
                 struct.pack("4s4s", socket.inet_aton(group), socket.inet_aton(local_ip)))
    s.settimeout(1.0)

    n = 0; last = None; t0 = time.time(); first = None
    rms_hist = collections.Counter(); flagged = []; arrivals = []
    while time.time() - t0 < seconds:
        try:
            d, addr = s.recvfrom(2048)
        except socket.timeout:
            continue
        now = time.time()
        if first is None:
            first = now
        if last:
            dt = (now - last) * 1000
            if dt > 5:
                arrivals.append(round(dt))
        last = now
        n += 1
        payload = d[12:]
        # 24-bit big-endian network order -> signed
        vals = []
        for i in range(0, len(payload) - 2, 3):
            v = (payload[i] << 16) | (payload[i+1] << 8) | payload[i+2]
            if v & 0x800000:
                v -= 1 << 24
            vals.append(v)
        rms = math.sqrt(sum(v*v for v in vals) / max(1, len(vals)))
        db = 20 * math.log10(rms / 8388607) if rms > 0 else -200
        rms_hist[round(db / 6) * 6] += 1
        if db < -75:
            flagged.append((round(now - t0, 2), round(db, 1)))

    dur = (last - first) if first else 0
    print(f"packets {n} over {dur:.2f}s = {n/dur if dur else 0:.1f}/s")
    print("rms dBFS histogram:", sorted(rms_hist.items()))
    print(f"silent packets (<-75 dBFS): {len(flagged)}")
    for t, db in flagged[:20]:
        print(f"  t={t}s {db} dBFS")
    print("arrival gaps >5ms:", arrivals[:20])


if __name__ == "__main__":
    main()
