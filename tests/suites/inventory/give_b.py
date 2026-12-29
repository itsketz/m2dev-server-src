#!/usr/bin/env python3
"""[R2-15] (Server gestoppt) KiEmp2 bekommt einen Gegenstand 27002 x1 in ein freies Inventarfeld - full.py
handelt ihn an KiTest (in der alten Test-DB lag er schon dort, die Wegwerf-DB startet leer)."""
from flib import *
pid = pid_of('KiEmp2')
used = {int(x) for x in sql("select pos from item where owner_id=%d and window='INVENTORY'" % pid).split()}
if not int(sql("select count(*) from item where owner_id=%d and vnum=27002" % pid)):
    cell = min(c for c in range(180) if c not in used)
    mid = int(sql("select coalesce(max(id),0) from item")) + 5000
    sql("insert into item (id, owner_id, window, pos, count, vnum) values (%d,%d,'INVENTORY',%d,1,27002)" % (mid, pid, cell))
print('KiEmp2: 27002 im Inventar')
