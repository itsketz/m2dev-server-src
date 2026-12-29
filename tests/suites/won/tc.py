#!/usr/bin/env python3
"""[F-15c] Handel mit Won: KiTest (a, GM) <-> KiEmp2 (b). Prueft Won-Summe, Spiel und DB."""
import sys, subprocess; from wlib import *
import m2t
XS = lambda sub, arg1=0, arg2=0, win=0, cell=0: struct.pack('<HHBIBBH', C('EXCHANGE'), 13, sub, arg1, arg2, win, cell)
START, ADD, DEL, ELK, ACC, CANCEL, WON = 0, 1, 2, 3, 4, 5, 6
GC_WON_ADD, GC_LESS_WON, GC_END = 8, 9, 5
def pair():
    a = W(0); b = W(1); a.pump(0.5); b.pump(0.5); return a, b
def setb(a, b, wa, wb, ga=None, gb=None):
    a.pump(0.2); b.pump(0.2)
    if a.won != wa: a.cmd('/set KiTest won %d' % (wa - a.won), 0.5)
    if b.won != wb: a.cmd('/set KiEmp2 won %d' % (wb - b.won), 0.5)
    if ga is not None and a.gold != ga: a.cmd('/set KiTest gold %d' % (ga - a.gold), 0.5)
    if gb is not None and b.gold != gb: a.cmd('/set KiEmp2 gold %d' % (gb - b.gold), 0.5)
    b.pump(0.5); a.pump(0.2)
    assert (a.won, b.won) == (wa, wb), (a.won, b.won)
def pumpboth(a, b, t=0.6):
    a.pump(t); b.pump(t)
def start(a, b):
    a.exch.clear(); b.exch.clear(); a.c.send_raw(XS(START, b.vid)); pumpboth(a, b)
    return any(p[4] == 0 for p in b.exch)
def cancel(a, b):
    a.c.send_raw(XS(CANCEL)); pumpboth(a, b)
def subs(s, sub): return [(p[5], struct.unpack_from('<I', p, 6)[0]) for p in s.exch if p[4] == sub]
def dbw(): return dbwon('KiTest'), dbwon('KiEmp2')
a, b = pair()
print('vids', a.vid, b.vid, flush=True)
# C1 Won + Item gegen Yang
setb(a, b, 20, 10, 100000, 50000)
cell = None
before = set(k for k, (v, c) in a.inv.items() if v == 11210); a.cmd('/item 11210', 1.0)
new = [k for k, (v, c) in a.inv.items() if v == 11210 and k not in before]; cell = new[0][1]
ok = start(a, b)
a.c.send_raw(XS(ADD, 0, 0, 1, cell)); a.c.send_raw(XS(WON, 5)); pumpboth(a, b)
b.c.send_raw(XS(ELK, 1000)); pumpboth(a, b)
rec('C0 Partner sieht WON_ADD 5 (is_me 0), Geber is_me 1', ok and (0, 5) in subs(b, GC_WON_ADD) and (1, 5) in subs(a, GC_WON_ADD), str(subs(b, GC_WON_ADD)))
a.c.send_raw(XS(ACC)); a.pump(0.3); b.c.send_raw(XS(ACC)); pumpboth(a, b, 1)
rec('C1 Won 5 + Waffe gegen 1000 Yang', (a.won, b.won) == (15, 15) and (a.gold, b.gold) == (101000, 49000), 'won %s/%s gold %s/%s' % (a.won, b.won, a.gold, b.gold))
rec('C1b sofort in DB [F-03]', dbw() == (15, 15), str(dbw()))
lg = sql("select who,what,how from log where how like 'EXCHANGE_WON%%' order by time desc limit 2", 'log')
rec('C1c log.log EXCHANGE_WON_GIVE/TAKE', 'EXCHANGE_WON_GIVE' in lg and 'EXCHANGE_WON_TAKE' in lg, lg.replace('\n', ' | '))
# C2 beide bieten Won
setb(a, b, 10, 20); start(a, b)
a.c.send_raw(XS(WON, 3)); b.c.send_raw(XS(WON, 4)); pumpboth(a, b)
a.c.send_raw(XS(ACC)); b.c.send_raw(XS(ACC)); pumpboth(a, b, 1)
rec('C2 beide bieten (3 gegen 4)', (a.won, b.won) == (11, 19) and dbw() == (11, 19), 'won %s/%s db %s' % (a.won, b.won, dbw()))
# C3 mehr als vorhanden
setb(a, b, 10, 20); start(a, b); a.exch.clear()
a.c.send_raw(XS(WON, 11)); pumpboth(a, b)
rec('C3 WON_ADD 11 bei 10 -> LESS_WON', any(p[4] == GC_LESS_WON for p in a.exch) and not subs(b, GC_WON_ADD), str([p[4] for p in a.exch]))
for v in (0, 1000000, 0xFFFFFFFF, 0x80000000):
    b.exch.clear(); a.c.send_raw(XS(WON, v)); pumpboth(a, b, 0.4)
    rec('C4 WON_ADD %d abgelehnt' % v, not subs(b, GC_WON_ADD), '')
a.c.send_raw(XS(ACC)); b.c.send_raw(XS(ACC)); pumpboth(a, b, 1)
rec('C4b Abschluss ohne gueltiges Angebot: nichts bewegt', (a.won, b.won) == (10, 20), 'won %s/%s' % (a.won, b.won))
# C5 Partner nahe Grenze beim Eintragen
setb(a, b, 10, 999998); start(a, b); b.exch.clear(); n0 = len(a.chats)
a.c.send_raw(XS(WON, 5)); pumpboth(a, b)
rec('C5 Partner 999.998 + 5 -> WON_ADD abgelehnt', not subs(b, GC_WON_ADD) and any('more than 999999 Won' in c for c in a.chats[n0:]), str(a.chats[n0:])[-90:])
cancel(a, b)
# C6 Grenze erst beim Abschluss
setb(a, b, 10, 10); start(a, b)
a.c.send_raw(XS(WON, 5)); pumpboth(a, b)
a.cmd('/set KiEmp2 won 999986', 0.8); b.pump(0.3)
n0, m0 = len(a.chats), len(b.chats)
a.c.send_raw(XS(ACC)); b.c.send_raw(XS(ACC)); pumpboth(a, b, 1)
rec('C6 Empfaenger inzwischen 999.996 -> Abschluss abgelehnt', (a.won, b.won) == (10, 999996) and dbw()[0] in (10,), 'won %s/%s chats %s' % (a.won, b.won, (a.chats[n0:] + b.chats[m0:])[-2:]))
# C7 Geber hat beim Abschluss zu wenig
setb(a, b, 10, 10); start(a, b)
a.c.send_raw(XS(WON, 8)); pumpboth(a, b)
a.cmd('/set KiTest won -5', 0.8)
a.c.send_raw(XS(ACC)); b.c.send_raw(XS(ACC)); pumpboth(a, b, 1)
rec('C7 Geber inzwischen 5 < 8 -> abgelehnt', (a.won, b.won) == (5, 10), 'won %s/%s' % (a.won, b.won))
# C8 Abbruch
setb(a, b, 10, 10); start(a, b)
a.c.send_raw(XS(WON, 7)); pumpboth(a, b); b.c.send_raw(XS(CANCEL)); pumpboth(a, b)
rec('C8 Abbruch durch Partner -> nichts bewegt', (a.won, b.won) == (10, 10) and any(p[4] == GC_END for p in a.exch), 'won %s/%s' % (a.won, b.won))
# C9 Annahme mehrfach in einem Segment
setb(a, b, 10, 10); start(a, b)
a.c.send_raw(XS(WON, 4)); pumpboth(a, b)
a.c.send_raw(XS(ACC) * 3); b.c.send_raw(XS(ACC) * 3 + XS(WON, 1) * 2); pumpboth(a, b, 1.2)
rec('C9 ACCEPT 3x beide Seiten -> genau einmal', (a.won, b.won) == (6, 14) and dbw() == (6, 14), 'won %s/%s db %s' % (a.won, b.won, dbw()))
# C10 WON_ADD nach Annahme des Partners wird ignoriert
setb(a, b, 10, 10); start(a, b)
b.c.send_raw(XS(ACC)); pumpboth(a, b); b.exch.clear()
a.c.send_raw(XS(WON, 3)); pumpboth(a, b)
a.c.send_raw(XS(ACC)); pumpboth(a, b, 1)
rec('C10 WON_ADD nach Partner-Annahme ignoriert', not subs(b, GC_WON_ADD) and (a.won, b.won) == (10, 10), 'won %s/%s' % (a.won, b.won))
# C11 Won-Angebot aendern (zweites WON_ADD) - gleiche Regel wie Yang
setb(a, b, 10, 10, 100000, 50000); start(a, b)
a.c.send_raw(XS(WON, 3)); pumpboth(a, b); a.c.send_raw(XS(WON, 5)); pumpboth(a, b)
a.c.send_raw(XS(ELK, 300)); pumpboth(a, b); a.c.send_raw(XS(ELK, 500)); pumpboth(a, b)
a.c.send_raw(XS(ACC)); b.c.send_raw(XS(ACC)); pumpboth(a, b, 1)
dw, dg = 10 - a.won, 100000 - a.gold
rec('C11 zweites Angebot: Won wie Yang behandelt', (dw, dg) in ((3, 300), (5, 500)) and a.won + b.won == 20, 'Won -%d Yang -%d (%s)' % (dw, dg, 'nur erstes Angebot gilt' if dw == 3 else 'letztes Angebot gilt'))
# C12 Abmelden des Gebers im selben Segment wie die Annahme
setb(a, b, 10, 10); start(a, b)
a.c.send_raw(XS(WON, 6)); pumpboth(a, b)
b.c.send_raw(XS(ACC)); b.pump(0.3)
a.c.send_raw(XS(ACC)); a.c.close(); time.sleep(3); b.pump(1)
wa, wb = dbw()
rec('C12 Geber trennt direkt nach Annahme: Summe erhalten', wa + b.won == 20 and wb == b.won, 'DB a %d, b Spiel %s DB %d' % (wa, b.won, wb))
b.close(); time.sleep(2)
# C13 Handel, dann kill -9 des Kerns: DB beider Seiten aktuell
a, b = pair(); setb(a, b, 10, 10); start(a, b)
a.c.send_raw(XS(WON, 9)); pumpboth(a, b)
a.c.send_raw(XS(ACC)); a.pump(0.2); b.c.send_raw(XS(ACC)); b.pump(0.15)
m2t.kill9('channel1_core1'); time.sleep(4)
rec('C13 kill -9 direkt nach Handel: DB 1/19', dbw() == (1, 19), str(dbw()))
summary()
