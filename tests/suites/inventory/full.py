#!/usr/bin/env python3
"""[F-16] Volle Seiten: full.py a (Seiten 1+2 voll) | b (alle 4 Seiten voll)"""
import sys; from flib import *
import m2t
XS = lambda sub, arg1=0, arg2=0, win=0, cell=0: struct.pack('<HHBIBBH', C('EXCHANGE'), 13, sub, arg1, arg2, win, cell)
def mk(hdr, fmt, *a): return struct.pack('<HH' + fmt, hdr, 4 + struct.calcsize('<' + fmt), *a)
s = F(0); b = F(1); s.pump(1); b.pump(0.5)
SZ = {10: 2, 11200: 2, 11210: 2}
def free():
    used = set()
    for (w, cc), (v, n) in s.inv.items():
        for k in range(SZ.get(v, 1)): used.add(cc + 5 * k)
    return [c for c in range(180) if c not in used]
if sys.argv[1] == 'a':
    rec('F0 Seiten 1+2 voll', all(any(c == cc for (w, cc) in s.inv) or any(cc < c and c - cc in (5, 10) and s.inv[(w, cc)][0] in (10, 11200, 11210) for (w, cc) in s.inv) for c in range(90)), '')
    c = s.give(27004, 3)
    rec('F1 /item bei vollen Seiten 1+2 -> Seite 3/4', c is not None and 90 <= c < 180, str(c))
    c = s.give(11210)
    rec('F2 Groesse-2-Gegenstand -> Seite 3/4, nicht ueber Seitengrenze', c is not None and 90 <= c < 180 and (c % 45) < 40, str(c))
    h = [k for k, v in b.inv.items() if v[0] == 27002]
    hb = h[0][1] if h else None
    s.exch.clear(); b.exch.clear(); b.c.send_raw(XS(0, s.vid)); s.pump(0.6); b.pump(0.6)
    b.c.send_raw(XS(1, 0, 0, 1, hb)); s.pump(0.6); b.pump(0.6)
    n0 = sum(n for v, n in s.inv.values() if v == 27002)
    b.c.send_raw(XS(4)); b.pump(0.3); s.c.send_raw(XS(4)); s.pump(1); b.pump(1)
    got = [c for (w, c), (v, n) in s.inv.items() if v == 27002 and c >= 90]
    rec('F3 Handel an KiTest (Seiten 1+2 voll) -> landet auf Seite 3/4', hb is not None and sum(n for v, n in s.inv.values() if v == 27002) > n0, str(got))
    tgt = [c for (w, c), (v, n) in s.inv.items() if v == 27004][0]
    s.allpk.clear(); s.c.send_raw(mk(C('ITEM_DROP2'), 'BHIB', 1, tgt, 0, 3)); s.pump(1.2)
    vids = [struct.unpack_from('<I', p, 16)[0] for h_, p in s.allpk if h_ == G('ITEM_GROUND_ADD')]
    for v in vids: s.c.send_raw(mk(C('ITEM_PICKUP'), 'I', v))
    s.pump(1.2)
    c = [c for (w, c), (v, n) in s.inv.items() if v == 27004]
    rec('F4 Fallenlassen + Aufheben -> wieder Seite 3/4', len(vids) == 1 and len(c) == 1 and 90 <= c[0] < 180, str(c))
else:
    rec('F5 alle 180 Felder belegt', not free(), str(free()[:10]))
    h = [k for k, v in b.inv.items() if v[0] == 27002]
    hb = h[0][1] if h else None
    s.exch.clear(); b.exch.clear(); b.c.send_raw(XS(0, s.vid)); s.pump(0.6); b.pump(0.6)
    b.c.send_raw(XS(1, 0, 0, 1, hb)); s.pump(0.6); b.pump(0.6)
    b.c.send_raw(XS(4)); b.pump(0.3); s.c.send_raw(XS(4)); s.pump(1); b.pump(1)
    still = [k for k, v in b.inv.items() if v[0] == 27002]
    rec('F6 Handel an KiTest (alles voll) abgelehnt, Gegenstand bleibt beim Geber', hb is not None and (1, hb) in still, str(still))
    b.c.send_raw(XS(5)); b.pump(0.3)
    n0 = len(s.inv); s.allpk.clear(); s.cmd('/item 27005 1', 1.2)
    rec('F7 /item bei vollem Inventar: nicht im Inventar', not any(v[0] == 27005 for v in s.inv.values()), '')
b.close(); logout(s); summary()
