#!/usr/bin/env python3
"""[F-16] (Server gestoppt) KiTest-Inventar per SQL auffuellen: fill.py <bis_feld> - freie Felder 0..bis-1 mit 27002 x1."""
import sys; from flib import *
import m2t
upto = int(sys.argv[1]); pid = pid_of('KiTest')
rows = sql("select i.pos, coalesce(p.size,1) from item i left join item_proto p on p.vnum=i.vnum where i.owner_id=%d and i.window='INVENTORY' and i.pos < 180" % pid)
used = set()
for line in rows.splitlines():
    pos, size = map(int, line.split('\t'))
    for k in range(size): used.add(pos + 5 * k)
free = [c for c in range(upto) if c not in used]
mid = int(sql("select coalesce(max(id),0) from item")) + 1000
vals = ','.join("(%d,%d,'INVENTORY',%d,1,27002)" % (mid + i, pid, c) for i, c in enumerate(free))
if vals: sql("insert into item (id, owner_id, window, pos, count, vnum) values " + vals)
print('gefuellt', len(free))
