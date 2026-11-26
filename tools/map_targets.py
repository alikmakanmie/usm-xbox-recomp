#!/usr/bin/env python3
"""Sesi 6: petakan target draw vs target Present dari dump-user-start3.log."""
import re, sys, collections

path = sys.argv[1] if len(sys.argv) > 1 else "dump-user-start3.log"
lines = open(path, errors="replace").read().splitlines()
print(f"total lines: {len(lines)}")

pat_q = re.compile(r"Draw queued prim=(\d+) count=(\d+) rt=([0-9A-F]{8})")
pat_t = re.compile(r"vulkan: Draw target rt=(0x[0-9a-f]+) rtw=(\d+) rth=(\d+)")
pat_c = re.compile(r"vulkan: Clear flags=([0-9A-F]+) color=([0-9A-F]+) rt=([0-9A-F]{8}) rtT=(0x[0-9a-f]+)")
pat_p = re.compile(r"vulkan: Present front=([0-9A-F]{8}) t=(0x[0-9a-f]+) tw=(\d+) th=(\d+) drawn=(-?\d+) shown=(\d+)")
pat_u = re.compile(r"usmdraw quad=([0-9A-F]{8})")

q_rt = collections.Counter()
q_cnt = collections.Counter()
t_rt = collections.Counter()
c_rt = collections.Counter()
c_flags = collections.Counter()
p_front = collections.Counter()
p_drawn = collections.Counter()
u_quad = collections.Counter()

for ln in lines:
    m = pat_q.search(ln)
    if m:
        q_rt[m.group(3)] += 1
        q_cnt[m.group(2)] += 1
    m = pat_t.search(ln)
    if m:
        t_rt[(m.group(1), m.group(2), m.group(3))] += 1
    m = pat_c.search(ln)
    if m:
        c_rt[(m.group(3), m.group(4))] += 1
        c_flags[m.group(1)] += 1
    m = pat_p.search(ln)
    if m:
        p_front[(m.group(1), m.group(2), m.group(3), m.group(4))] += 1
        p_drawn[m.group(5)] += 1
    m = pat_u.search(ln)
    if m:
        u_quad[m.group(1)] += 1

def dump(title, ctr, n=12):
    print(f"\n--- {title} ({len(ctr)} unik) ---")
    for k, v in ctr.most_common(n):
        print(f"  {v:6d}  {k}")

dump("Draw queued rt (guest)", q_rt)
dump("Draw queued count (vertex count)", q_cnt)
dump("vulkan Draw target (rt ptr, w, h)", t_rt)
dump("vulkan Clear (guest rt, host target)", c_rt)
dump("vulkan Clear flags", c_flags)
dump("vulkan Present (front, t, w, h)", p_front)
dump("vulkan Present drawn flag", p_drawn)
dump("usmdraw quad item ptr", u_quad)
