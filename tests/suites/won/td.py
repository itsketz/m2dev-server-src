#!/usr/bin/env python3
"""[F-15d] Privatladen mit Won+Yang-Preisen: KiTest (a, Verkaeufer, GM) / KiEmp2 (b, Kaeufer)."""
import sys, subprocess; from wlib import *
import m2t
SHOP_GC = {0: 'START', 1: 'END', 2: 'UPDATE_ITEM', 4: 'OK', 5: 'NOT_ENOUGH_MONEY', 7: 'INVENTORY_FULL', 12: 'NOT_ENOUGH_WON'}
ITEM = 47
def pair():
    a = W(0); b = W(1); a.pump(0.5); b.pump(0.5); return a, b
def pumpboth(a, b, t=0.6): a.pump(t); b.pump(t)
def setb(a, b, wa, wb, ga, gb):
    a.pump(0.2); b.pump(0.2)
    if a.won != wa: a.cmd('/set KiTest won %d' % (wa - a.won), 0.5)
    if b.won != wb: a.cmd('/set KiEmp2 won %d' % (wb - b.won), 0.5)
    if a.gold != ga: a.cmd('/set KiTest gold %d' % (ga - a.gold), 0.5)
    if b.gold != gb: a.cmd('/set KiEmp2 gold %d' % (gb - b.gold), 0.5)
    pumpboth(a, b, 0.4)
    assert (a.won, b.won, a.gold, b.gold) == (wa, wb, ga, gb), (a.won, b.won, a.gold, b.gold)
def give(s, vnum, n=1):
    before = set(k for k, (v, c) in s.inv.items() if v == vnum)
    s.cmd('/item %d %d' % (vnum, n), 1.0)
    return [k for k, (v, c) in s.inv.items() if v == vnum and k not in before][0][1]
def open_shop(a, items):
    """items: [(vnum, count, cell, price, disp, won)]"""
    if not any(v == 50200 for (w, c), (v, n) in a.inv.items()): a.cmd('/item 50200 5', 1.0)
    body = b''.join(struct.pack('<IBBHIBI', v, n, 1, c, p, d, w) for v, n, c, p, d, w in items)
    sign = m.cstr('F15 Won', 33)
    a.c.send_raw(struct.pack('<HH', C('MYSHOP'), 4 + 33 + 1 + len(body)) + sign + bytes([len(items)]) + body); a.pump(1)
def close_shop(a):
    a.c.send_raw(struct.pack('<HH', C('MYSHOP'), 4 + 33 + 1) + m.cstr('F15 Won', 33) + bytes([0])); a.pump(0.5)
def visit(a, b):
    b.shop.clear(); b.c.send(C('ON_CLICK'), struct.pack('<I', a.vid)); b.pump(1)
    st = [p for p in b.shop if p[4] == 0]
    if not st: return None
    p = st[-1]; out = {}
    for i in range(40):
        o = 9 + i * ITEM
        vnum, price, cnt = struct.unpack_from('<IIB', p, o); won = struct.unpack_from('<I', p, o + 43)[0]
        if vnum: out[i] = (vnum, price, cnt, won)
    return out
def buy(b, pos, times=1):
    b.shop.clear(); b.c.send_raw(struct.pack('<HHBBB', C('SHOP'), 7, 1, 0, pos) * times); b.pump(1.2)
    return [SHOP_GC.get(p[4], p[4]) for p in b.shop]
def leave(b): b.c.send_raw(struct.pack('<HHB', C('SHOP'), 5, 0)); b.pump(0.5)
def cnt(s, vnum): return sum(n for (w, c), (v, n) in s.inv.items() if v == vnum and w == 1)
def dbs(): return (dbwon('KiTest'), dbgold('KiTest'), dbwon('KiEmp2'), dbgold('KiEmp2'))
def lognum(how): return int(sql("select count(*) from log where how='%s'" % how, 'log'))
a, b = pair()
a.cmd('/eventflag personal_shop 0', 0.5)
# D1 Preis 10 Won + 5.000.000 Yang
setb(a, b, 5, 50, 1000000, 20000000)
c1 = give(a, 27002, 20); c2 = give(a, 27003, 5); c3 = give(a, 27001, 7)
open_shop(a, [(27002, 20, c1, 5000000, 0, 10), (27003, 5, c2, 0, 1, 3), (27001, 7, c3, 1000, 2, 0)])
sh = visit(a, b)
rec('D0 Ladenfenster: Preise mit Won-Anteil', sh is not None and sh.get(0) == (27002, 5000000, 20, 10) and sh.get(1) == (27003, 0, 5, 3) and sh.get(2) == (27001, 1000, 7, 0), str(sh))
l0, l1 = lognum('SHOP_WON_BUY'), lognum('SHOP_WON_SELL')
r = buy(b, 0); a.pump(0.5)
rec('D1 Kauf 10 Won + 5.000.000 Yang', 'NOT_ENOUGH_WON' not in r and (a.won, a.gold, b.won, b.gold) == (15, 6000000, 40, 15000000) and cnt(b, 27002) >= 20, '%s won %s/%s gold %s/%s' % (r, a.won, b.won, a.gold, b.gold))
rec('D1b sofort in DB [F-03]', dbs() == (15, 6000000, 40, 15000000), str(dbs()))
rec('D1c log.log SHOP_WON_BUY/SELL', lognum('SHOP_WON_BUY') == l0 + 1 and lognum('SHOP_WON_SELL') == l1 + 1, sql("select how,what,hint from log where how like 'SHOP_WON%%' order by time desc limit 2", 'log').replace('\n', ' | '))
# D2 nur Won
r = buy(b, 1); a.pump(0.5)
rec('D2 Kauf nur Won (3 Won, 0 Yang)', (a.won, b.won) == (18, 37) and (a.gold, b.gold) == (6000000, 15000000), '%s won %s/%s' % (r, a.won, b.won))
# D3 nur Yang (Regression)
r = buy(b, 2); a.pump(0.5)
rec('D3 Kauf nur Yang (1000) unveraendert', (a.won, b.won) == (18, 37) and (a.gold, b.gold) == (6001000, 14999000), '%s gold %s/%s' % (r, a.gold, b.gold))
leave(b); close_shop(a)
# D4 zu wenig Won / zu wenig Yang / BUY 3x
setb(a, b, 0, 9, 1000000, 20000000)
c1 = give(a, 27002, 10); c2 = give(a, 27002, 11)
open_shop(a, [(27002, 10, c1, 1000000, 0, 10), (27002, 11, c2, 30000000, 1, 1)])
visit(a, b); n0 = cnt(b, 27002)
r = buy(b, 0); a.pump(0.3)
rec('D4 zu wenig Won -> NOT_ENOUGH_WON, nichts bewegt', 'NOT_ENOUGH_WON' in r and (a.won, b.won, a.gold, b.gold) == (0, 9, 1000000, 20000000) and cnt(b, 27002) == n0, str(r))
r = buy(b, 1); a.pump(0.3)
rec('D5 Won reicht, Yang nicht -> NOT_ENOUGH_MONEY', 'NOT_ENOUGH_MONEY' in r and (a.won, b.won, a.gold, b.gold) == (0, 9, 1000000, 20000000), str(r))
a.cmd('/set KiEmp2 won 1', 0.5); b.pump(0.3)
r = buy(b, 0, 3); a.pump(0.5)
rec('D6 BUY 3x in einem Segment -> genau einmal', (a.won, b.won, a.gold, b.gold) == (10, 0, 2000000, 19000000) and cnt(b, 27002) == n0 + 10, '%s won %s/%s gold %s/%s' % (r, a.won, b.won, a.gold, b.gold))
leave(b); close_shop(a)
# D7 Verkaeufer an der Won-Grenze
setb(a, b, 999995, 50, 1000000, 20000000)
c1 = give(a, 27002, 12)
open_shop(a, [(27002, 12, c1, 100, 0, 3)])
a.cmd('/set KiTest won 3', 0.5)   # nach dem Oeffnen auf 999.998
visit(a, b); n0 = cnt(b, 27002); na = len(a.chats)
r = buy(b, 0); a.pump(0.5)
rec('D7 Verkaeufer 999.998 + 3 -> Kauf abgelehnt, nichts bewegt', (a.won, b.won, a.gold, b.gold) == (999998, 50, 1000000, 20000000) and cnt(b, 27002) == n0 and any('more than 999999 Won' in c for c in a.chats[na:]), '%s %s' % (r, [c[-50:] for c in a.chats[na:]]))
leave(b); close_shop(a)
# D8 Oeffnen mit ungueltigen Won-Preisen
setb(a, b, 999990, 50, 1000000, 20000000)
c1 = give(a, 27002, 13); na = len(a.chats)
open_shop(a, [(27002, 13, c1, 100, 0, 20)])
rec('D8 Laden oeffnen: Bestand + Won-Preise > 999.999 -> abgelehnt', visit(a, b) is None and any('cannot open the shop' in c for c in a.chats[na:]), str([c[-60:] for c in a.chats[na:]]))
leave(b); close_shop(a)
setb(a, b, 0, 50, 1000000, 20000000)
open_shop(a, [(27002, 13, c1, 100, 0, 1000000)])
rec('D9 Won-Preis 1.000.000 (> WON_MAX) -> kein Laden', visit(a, b) is None, '')
leave(b); close_shop(a)
open_shop(a, [(27002, 13, c1, 100, 0, 0xFFFFFFFF)])
rec('D10 Won-Preis 0xFFFFFFFF -> kein Laden', visit(a, b) is None, '')
leave(b); close_shop(a)
# D11 Steuer (Ereignis-Flag personal_shop 10 %)
setb(a, b, 0, 50, 1000000, 20000000)
a.cmd('/eventflag personal_shop 10', 0.8)
open_shop(a, [(27002, 13, c1, 1000000, 0, 25)])
visit(a, b); r = buy(b, 0); a.pump(0.5)
rec('D11 Steuer 10 %%: Kaeufer -25 Won, Verkaeufer +23 (abgerundet), Yang +900.000', (a.won, b.won, a.gold, b.gold) == (23, 25, 1900000, 19000000), '%s won %s/%s gold %s/%s' % (r, a.won, b.won, a.gold, b.gold))
a.cmd('/eventflag personal_shop 0', 0.8)
leave(b); close_shop(a)
# D12 Verkaeufer bewegt das Item im selben Moment
setb(a, b, 0, 50, 1000000, 20000000)
c1 = give(a, 27002, 14)
open_shop(a, [(27002, 14, c1, 1000, 0, 5)])
visit(a, b)
a.c.send_raw(struct.pack('<HHBHBHB', C('ITEM_MOVE'), 11, 1, c1, 1, a.free_inv(1)[0], 4) + struct.pack('<HHBHIB', C('ITEM_DROP2'), 12, 1, c1, 0, 5))
b.c.send_raw(struct.pack('<HHBBB', C('SHOP'), 7, 1, 0, 0) * 3); b.pump(1.2); a.pump(0.8)
ok = a.won + b.won == 50 and a.gold + b.gold == 21000000 and (a.won, b.won) in ((0, 50), (5, 45))
rec('D12 Kauf + Verkaeufer bewegt Item: Summen erhalten', ok, 'won %s/%s gold %s/%s' % (a.won, b.won, a.gold, b.gold))
leave(b); close_shop(a)
# D13 kill -9 direkt nach dem Kauf
setb(a, b, 0, 50, 1000000, 20000000)
c1 = give(a, 27002, 15)
open_shop(a, [(27002, 15, c1, 2000, 0, 7)])
visit(a, b); b.c.send_raw(struct.pack('<HHBBB', C('SHOP'), 7, 1, 0, 0)); b.pump(0.15)
m2t.kill9('channel1_core1'); time.sleep(4)
rec('D13 kill -9 direkt nach Kauf: DB 7/1.002.000/43/19.998.000', dbs() == (7, 1002000, 43, 19998000), str(dbs()))
summary()
