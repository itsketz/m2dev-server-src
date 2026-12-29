#!/usr/bin/env python3
"""[F-18] (Server gestoppt) setup18.py <frei|-> : Inventar (INVENTORY) von KiTest und KiEmp2 leeren, KiEmp2 bekommt
24 einzelne Gegenstaende (13000..17000) an Feld 0..23; bei <frei> wird KiTest bis auf <frei> Felder mit 27002 gefuellt.
Figuren nebeneinander. [R2-15] im Repo (tests/suites)."""
import sys; from f03lib import sql, pid_of
import m2t
SINGLES = (13000, 14000, 15000, 16000, 17000)
pa, pb = pid_of('KiTest'), pid_of('KiEmp2')
sql("delete from item where owner_id in (%d,%d) and window='INVENTORY'" % (pa, pb))
sql("update player set map_index=1, x=469700, y=964200 where name='KiEmp2'; update player set map_index=1, x=469416, y=964200 where name='KiTest'")
mid = int(sql("select coalesce(max(id),0) from item")) + 1000
sql("insert into item (id, owner_id, window, pos, count, vnum) values " + ','.join("(%d,%d,'INVENTORY',%d,1,%d)" % (mid + p, pb, p, SINGLES[p % 5]) for p in range(24)))
n = 0
if len(sys.argv) > 1 and sys.argv[1] != '-':
    keep = int(sys.argv[1])
    cells = list(range(180))
    # freie Felder verstreut (je eines pro Spalte/Reihe auseinander), damit kein 3-hoher Gegenstand passt
    free = set(cells[7::17][:keep])
    vals = ','.join("(%d,%d,'INVENTORY',%d,1,27002)" % (mid + 100 + c, pa, c) for c in cells if c not in free)
    sql("insert into item (id, owner_id, window, pos, count, vnum) values " + vals)
    n = 180 - len(free)
print('KiEmp2 24 Gegenstaende, KiTest gefuellt', n)
