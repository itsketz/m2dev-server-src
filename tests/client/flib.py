#!/usr/bin/env python3
"""[F-16] Testhelfer: wlib.W + Schnellleiste + Fensterbezug. [R2-15] im Repo."""
import sys, time, struct
import m2t
from wlib import *
INV, EQUIP = 1, 2
class F(W):
    def __init__(self, idx=0, port=m2t.CORE1, lang=None):
        self.qs = {}
        super().__init__(idx, port, lang)
    def handle(self, h, p):
        super().handle(h, p)
        if h == G('QUICKSLOT_ADD'):
            pos, t, cp = struct.unpack_from('<BBB', p, 4); self.qs[pos] = (t, cp)
        elif h == G('QUICKSLOT_DEL'):
            self.qs.pop(p[4], None)
    def give(self, vnum, n=1, secs=1.0):
        before = {k for k, v in self.inv.items() if v[0] == vnum}
        self.cmd('/item %d %d' % (vnum, n), secs)
        new = [k for k, v in self.inv.items() if v[0] == vnum and k not in before]
        return new[0][1] if new else None
    def use_cell(self, cell, win=INV, secs=0.8):
        self.c.send(C('ITEM_USE'), struct.pack('<BH', win, cell)); self.pump(secs)
    def qs_add(self, slot, typ, pos):
        self.c.send(C('QUICKSLOT_ADD'), struct.pack('<BBB', slot, typ, pos)); self.pump(0.5)
    def at(self, cell, win=INV):
        return self.inv.get((win, cell))
def dbitems(name):
    pid = int(sql("select id from player where name='%s'" % name))
    out = sql("select window,pos,vnum,count from item where owner_id=%d and window in ('INVENTORY','EQUIPMENT','BELT_INVENTORY') order by window,pos" % pid)
    return [tuple(x.split('\t')) for x in out.splitlines() if x]
def dbqs(name):
    return sql("select hex(quickslot) from player where name='%s'" % name)
