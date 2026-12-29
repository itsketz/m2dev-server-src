#!/usr/bin/env python3
"""[F-03] Schnelle Doppel-Pakete: jedes Item-/Gold-Paket zweimal (bzw. dreimal) in EINEM TCP-Segment.
Prueft je Fall: Anzahl der vnum (Inventar + Lager, Spielstand) und Gold - es darf nichts entstehen.
Am Ende /phase_select und Vergleich Spiel <-> DB. [R2-15] im Repo (tests/suites)."""
import sys, time, struct, re
import m2t
from f03lib import *
VN = 27001
res = []
def rec(n, ok, info=''):
    res.append((n, ok)); print('%-40s %s %s' % (n, 'PASS' if ok else 'FAIL', info), flush=True)

s = S(0); s.pid = pid_of('KiTest'); s.pump(1)
def tot(): return sum(n for (w, c), (v, n) in s.inv.items() if v == VN) + sum(n for p, (v, n) in s.sb.items() if v == VN)
def ground_vids():
    return [struct.unpack_from('<I', p, 16)[0] for h, p in s.allpk if h == G('ITEM_GROUND_ADD')]
def mk(hdr, fmt, *a): return struct.pack('<HH' + fmt, hdr, 4 + struct.calcsize('<' + fmt), *a)
def stack(n):
    s.cmd('/item %d %d' % (VN, n), 1.0)
    cs = [c for (w, c), (v, k) in s.inv.items() if w == 1 and v == VN and k == n]
    return cs[-1]

# D1 Teilen doppelt
c = stack(100); f = s.free_inv(1)[0]; t0 = tot()
s.c.send_raw(mk(C('ITEM_MOVE'), 'BHBHB', 1, c, 1, f, 30) * 2); s.pump(1)
rec('D1 ITEM_MOVE teilen 2x', tot() == t0, 'vorher %d nachher %d' % (t0, tot()))
# D2 Zusammenlegen doppelt
t0 = tot(); s.c.send_raw(mk(C('ITEM_MOVE'), 'BHBHB', 1, f, 1, c, 0) * 2); s.pump(1)
rec('D2 ITEM_MOVE zusammenlegen 2x', tot() == t0, 'vorher %d nachher %d' % (t0, tot()))
# D3 Fallenlassen (Teilmenge) doppelt + D4 Aufheben doppelt
t0 = tot(); s.allpk.clear()
s.c.send_raw(mk(C('ITEM_DROP2'), 'BHIB', 1, c, 0, 10) * 2); s.pump(1.5)
vids = ground_vids(); dropped = 10 * len(vids)
rec('D3 ITEM_DROP2 10 Stueck 2x', tot() == t0 - dropped, 'vorher %d nachher %d, am Boden %d Stapel' % (t0, tot(), len(vids)))
t1 = tot()
for v in vids: s.c.send_raw(mk(C('ITEM_PICKUP'), 'I', v) * 3)
s.pump(1.5)
rec('D4 ITEM_PICKUP 3x je Stapel', tot() == t1 + dropped, 'vorher %d nachher %d (+%d erwartet)' % (t1, tot(), dropped))
# D5 Gold fallen lassen doppelt, aufheben 3x
g0 = s.gold; s.allpk.clear(); time.sleep(1)
s.c.send_raw(mk(C('ITEM_DROP'), 'BHI', 1, 0, 1000) * 2); s.pump(1.5)
gv = ground_vids(); g1 = s.gold
for v in gv: s.c.send_raw(mk(C('ITEM_PICKUP'), 'I', v) * 3)
s.pump(1.5)
rec('D5 Gold fallen 2x / aufheben 3x', s.gold == g0 and g0 - g1 == 1000 * len(gv), 'Gold %d -> %d -> %d, Haufen %d' % (g0, g1, s.gold, len(gv)))
# D6 Benutzen doppelt (Verbrauch)
t0 = tot(); s.c.send_raw(mk(C('ITEM_USE'), 'BH', 1, c) * 2); s.pump(1)
rec('D6 ITEM_USE 2x', tot() <= t0, 'vorher %d nachher %d' % (t0, tot()))
# D7 NPC-Laden kaufen/verkaufen doppelt
SV = 50100
def tv(): return sum(n for (w, c), (v, n) in s.inv.items() if v == SV)
vid = s.spawn(9004); s.shop.clear(); s.click(vid); s.pump(1)
started = any(p[4] == 0 for p in s.shop)
t0, g0 = tv(), s.gold
s.c.send_raw(mk(C('SHOP'), 'BBB', 1, 0, 0)); s.pump(1)          # 1x kaufen: Preis/Menge messen
dt1, dg1 = tv() - t0, g0 - s.gold
t0, g0 = tv(), s.gold
s.c.send_raw(mk(C('SHOP'), 'BBB', 1, 0, 0) * 2); s.pump(1)
dt2, dg2 = tv() - t0, g0 - s.gold
rec('D7 SHOP BUY 2x', started and dt1 > 0 and dt2 == 2 * dt1 and dg2 == 2 * dg1, 'einmal +%d/-%d Gold, doppelt +%d/-%d' % (dt1, dg1, dt2, dg2))
cs = [k for (w, k), (v, n) in s.inv.items() if w == 1 and v == SV]
t0, g0 = tv(), s.gold
s.c.send_raw(mk(C('SHOP'), 'BBB', 3, cs[0], dt1) * 3); s.pump(1)   # SELL2 3x dieselbe Zelle
rec('D8 SHOP SELL2 3x dieselbe Zelle', t0 - tv() == dt1 and s.gold >= g0, 'Menge -%d, Gold +%d' % (t0 - tv(), s.gold - g0))
s.c.send_raw(mk(C('SHOP'), 'B', 0)); s.pump(0.5)
# D9 Lager: einlagern 2x, verschieben/stapeln 2x, auslagern 2x
assert s.open_safebox()
c2 = stack(40); free = [p for p in range(45) if p not in s.sb]
t0 = tot(); s.c.send_raw(mk(C('SAFEBOX_CHECKIN'), 'BBH', free[0], 1, c2) + mk(C('SAFEBOX_CHECKIN'), 'BBH', free[1], 1, c2)); s.pump(1.5)
rec('D9 SAFEBOX_CHECKIN 2x', tot() == t0, 'vorher %d nachher %d' % (t0, tot()))
c3 = stack(40); s.checkin(c3, free[2]); s.pump(1)
t0 = tot(); s.c.send_raw(mk(C('SAFEBOX_ITEM_MOVE'), 'BHBHB', 2, free[2], 2, free[0], 0) * 2); s.pump(1.5)
rec('D10 SAFEBOX_ITEM_MOVE stapeln 2x', tot() == t0, 'vorher %d nachher %d, Lager %s' % (t0, tot(), {k: v for k, v in s.sb.items() if v[0] == VN}))
fi = s.free_inv(2); t0 = tot()
s.c.send_raw(mk(C('SAFEBOX_CHECKOUT'), 'BBH', free[0], 1, fi[0]) + mk(C('SAFEBOX_CHECKOUT'), 'BBH', free[0], 1, fi[1])); s.pump(1.5)
rec('D11 SAFEBOX_CHECKOUT 2x', tot() == t0, 'vorher %d nachher %d' % (t0, tot()))
s.close_safebox()
# D12 Itemshop-Lager: Auslagern 2x (Item per SQL ins MALL-Fenster des Kontos, Mall ist nicht geladen)
mid = int(sql("select coalesce(max(id),0)+1 from item")) + 500
sql("insert into item (id, owner_id, window, pos, count, vnum) values (%d, 3, 'MALL', 0, 7, %d)" % (mid, VN))
s.pump(10.5)
s.cmd('/mall_password 000000', 2.0)
inmall = sum(n for p, (v, n) in s.mall.items() if v == VN)
fi = s.free_inv(2); t0 = tot()
s.c.send_raw(mk(C('MALL_CHECKOUT'), 'BBH', 0, 1, fi[0]) + mk(C('MALL_CHECKOUT'), 'BBH', 0, 1, fi[1])); s.pump(1.5)
rec('D12 MALL_CHECKOUT 2x', tot() - t0 == inmall == 7, 'im Itemshop %d, Inventar +%d' % (inmall, tot() - t0))
s.cmd('/mall_close', 0.5)
# Abschluss: Spiel <-> DB
tg = sum(n for (w, c), (v, n) in s.inv.items() if v == VN); gg = s.gold
s.cmd('/phase_select', 6); s.close(); time.sleep(2)
td = int(sql("select coalesce(sum(count),0) from item where owner_id=%d and vnum=%d and window='INVENTORY'" % (s.pid, VN)))
gd = int(sql("select gold from player where id=%d" % s.pid))
rec('D13 Spielstand = DB', tg == td and gg == gd, 'Inventar Spiel %d DB %d, Gold Spiel %d DB %d' % (tg, td, gg, gd))
print('--- %d Faelle, FAIL: %s' % (len(res), [n for n, ok in res if not ok]))
