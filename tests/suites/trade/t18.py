#!/usr/bin/env python3
"""[F-18] Handel mit 4 x 6 Feldern je Seite: KiTest (a, GM) <-> KiEmp2 (b). [R2-15] im Repo (tests/suites).
Aufruf: t18.py main | full <frei> | k9
  main: Raster/Felder (Mehrfeld-Gegenstaende, Feld 12..23, ausserhalb abgelehnt), 24 Gegenstaende je Seite + Won + Yang,
        Doppel-Annahme, Trennen nach Annahme, Gegenstand waehrend des Handels verschoben
  full: KiTest hat nur noch <frei> 1er-Felder frei (vorher fill18.py): <frei>+1 Gegenstaende abgelehnt, <frei> angenommen,
        3-hoher Gegenstand bei verstreuten Einzelfeldern abgelehnt
  k9:   24 + 17 Gegenstaende + Won, kill -9 des Kerns direkt nach dem Abschluss -> DB beider Seiten aktuell"""
import sys, subprocess, time
import m2t
from flib import *
XS = lambda sub, arg1=0, arg2=0, win=0, cell=0: struct.pack('<HHBIBBH', C('EXCHANGE'), 13, sub, arg1, arg2, win, cell)
START, ADD, DEL, ELK, ACC, CANCEL, WON = 0, 1, 2, 3, 4, 5, 6
GC_START, GC_ITEM_ADD, GC_END = 0, 1, 5
SIZE = {3000: 3, 3010: 3, 11200: 2, 11210: 2, 10: 2}
SINGLES = (13000, 14000, 15000, 16000, 17000)
# a: 17 Gegenstaende fuellen alle 24 Felder (Spalte 0: zwei 3-hohe, Spalte 1: drei 2-hohe, Spalten 2/3: je 6 einzelne)
A_PLAN = [(0, 3000), (12, 3010), (1, 11210), (9, 11200), (17, 11210)] + \
         [(p, SINGLES[i % 5]) for i, p in enumerate((2, 6, 10, 14, 18, 22, 3, 7, 11, 15, 19, 23))]
B_PLAN = [(p, SINGLES[p % 5]) for p in range(24)]


def pumpboth(a, b, t=0.6):
    a.pump(t); b.pump(t)


def start(a, b):
    a.exch.clear(); b.exch.clear(); a.c.send_raw(XS(START, b.vid)); pumpboth(a, b)
    return any(p[4] == GC_START for p in b.exch)


def cancel(a, b):
    a.c.send_raw(XS(CANCEL)); pumpboth(a, b)


def adds(s, me):
    """(Feld, vnum) aller ITEM_ADD, die s gesehen hat (me=1: eigene, 0: vom Partner)."""
    return [(struct.unpack_from('<H', p, 11)[0], struct.unpack_from('<I', p, 6)[0]) for p in s.exch if p[4] == GC_ITEM_ADD and p[5] == me]


def ids(name):
    pid = pid_of(name)
    out = sql("select id from item where owner_id=%d and window in ('INVENTORY','EQUIPMENT','BELT_INVENTORY')" % pid)
    return set(int(x) for x in out.split()) if out else set()


def b_cells(b, plan):
    """Inventarfelder von b passend zum Plan (Gegenstaende hat setup18.py per SQL angelegt)."""
    free = {}
    for (w, c), (v, n) in sorted(b.inv.items()):
        if w == 1:
            free.setdefault(v, []).append(c)
    out = {}
    for pos, vnum in plan:
        out[pos] = free[vnum].pop(0)
    return out


def total_ok(before_a, before_b, after_a, after_b):
    u0, u1 = before_a | before_b, after_a | after_b
    return u0 == u1 and not (after_a & after_b)


mode = sys.argv[1] if len(sys.argv) > 1 else 'main'
a = F(0); b = F(1); a.pump(0.5); b.pump(0.5)
print('vids', a.vid, b.vid, flush=True)

if mode == 'main':
    a.cmd('/set KiTest won %d' % (20 - (a.won or 0)), 0.5); a.cmd('/set KiEmp2 won %d' % (10 - (b.won or 0)), 0.5)
    a.cmd('/set KiTest gold %d' % (100000 - (a.gold or 0)), 0.5); a.cmd('/set KiEmp2 gold %d' % (50000 - (b.gold or 0)), 0.5)
    pumpboth(a, b, 0.5)
    rec('M0 Ausgangslage Won 20/10 Yang 100000/50000', (a.won, b.won, a.gold, b.gold) == (20, 10, 100000, 50000), str((a.won, b.won, a.gold, b.gold)))
    # --- R: Felder und Grenzen (eigener Handel, danach Abbruch)
    spear = a.give(3000); ring = a.give(17000); ring2 = a.give(16000)
    ok = start(a, b)
    a.c.send_raw(XS(ADD, 0, 16, 1, spear)); pumpboth(a, b, 0.5)
    r1 = adds(b, 0)
    a.c.send_raw(XS(ADD, 0, 20, 1, spear)); pumpboth(a, b, 0.5)
    r2 = adds(b, 0)
    rec('R1 3-hoher Gegenstand an Feld 16/20 (ragt unter Reihe 6) abgelehnt', ok and not r1 and not r2, str(r2))
    a.c.send_raw(XS(ADD, 0, 12, 1, spear)); pumpboth(a, b, 0.5)
    rec('R2 3-hoher Gegenstand an Feld 12 (Reihen 4-6) angenommen', adds(b, 0) == [(12, 3000)] and adds(a, 1) == [(12, 3000)], str(adds(b, 0)))
    for bad in (24, 25, 47, 100, 254, 255):
        a.c.send_raw(XS(ADD, 0, bad, 1, ring)); a.pump(0.25)
    pumpboth(a, b, 0.5)
    rec('R3 Feld 24/25/47/100/254/255 abgelehnt (kein ITEM_ADD)', adds(b, 0) == [(12, 3000)], str(adds(b, 0)))
    a.c.send_raw(XS(ADD, 0, 23, 1, ring)); pumpboth(a, b, 0.5)
    rec('R4 letztes Feld 23 angenommen (vorher Grenze 11)', (23, 17000) in adds(b, 0), str(adds(b, 0)))
    a.c.send_raw(XS(ADD, 0, 15, 1, ring2)); pumpboth(a, b, 0.5)
    rec('R5 Feld 15 (Reihe 4, Spalte 4) angenommen', (15, 16000) in adds(b, 0), str(adds(b, 0)))
    a.c.send_raw(XS(ADD, 0, 16, 1, ring2)); a.c.send_raw(XS(ADD, 0, 20, 1, ring2)); pumpboth(a, b, 0.5)
    rec('R6 schon angebotener Gegenstand nicht ein zweites Mal (Feld 16/20)', len(adds(b, 0)) == 3, str(adds(b, 0)))
    cancel(a, b)
    rec('R7 Abbruch: Gegenstaende wieder frei (nicht mehr im Handel)', any(p[4] == GC_END for p in b.exch), '')
    # --- H: 17 Gegenstaende (24 Felder) gegen 24 einzelne + Won + Yang
    ia0, ib0 = ids('KiTest'), ids('KiEmp2')
    acells = {}
    for pos, vnum in A_PLAN:
        acells[pos] = a.give(vnum, 1, 0.7)
    rec('H0 a hat 17 neue Gegenstaende', all(v is not None for v in acells.values()), str(sorted(acells.items())))
    bcells = b_cells(b, B_PLAN)
    ia0, ib0 = ids('KiTest'), ids('KiEmp2')
    ok = start(a, b)
    for pos, vnum in A_PLAN:
        a.c.send_raw(XS(ADD, 0, pos, 1, acells[pos])); a.pump(0.1)
    for pos, vnum in B_PLAN:
        b.c.send_raw(XS(ADD, 0, pos, 1, bcells[pos])); b.pump(0.1)
    pumpboth(a, b, 1.0)
    rec('H1 alle 17 Gegenstaende von a an ihren Feldern (Partner sieht Feld + vnum)', sorted(adds(b, 0)) == sorted(A_PLAN), '%d/17' % len(adds(b, 0)))
    rec('H2 alle 24 Gegenstaende von b an Feld 0..23', sorted(adds(a, 0)) == sorted(B_PLAN), '%d/24' % len(adds(a, 0)))
    extra = a.give(15000)
    ia0 = ids('KiTest')  # inkl. des 18. Gegenstands (bleibt bei a)
    n = len(adds(b, 0))
    for pos in (4, 5, 13, 21):
        a.c.send_raw(XS(ADD, 0, pos, 1, extra)); a.pump(0.2)
    pumpboth(a, b, 0.5)
    rec('H3 Raster voll: 18. Gegenstand an belegten Feldern abgelehnt', len(adds(b, 0)) == n, '')
    a.c.send_raw(XS(WON, 3)); a.c.send_raw(XS(ELK, 1000)); b.c.send_raw(XS(WON, 2)); pumpboth(a, b, 0.6)
    a.c.send_raw(XS(ACC) * 3); b.c.send_raw(XS(ACC) * 3); pumpboth(a, b, 1.5)
    ia1, ib1 = ids('KiTest'), ids('KiEmp2')
    moved_ab = len(ib1 - ib0); moved_ba = len(ia1 - ia0)
    # a-eigene /item-Gegenstaende, die vor dem Handel noch nicht in der DB standen (verzoegertes Speichern), zaehlen nicht:
    # b->a = was b verloren hat und jetzt a gehoert, a->b = was b neu hat und vorher a gehoerte (bzw. eben angeboten war)
    moved_ba = len(ib0 - ib1) if (ib0 - ib1) <= ia1 else -1
    rec('H4 Abschluss (je 3x ACCEPT): 17 Gegenstaende a->b, 24 b->a, sofort in DB', moved_ab == 17 and moved_ba == 24 and not (ia1 & ib1) and ib0 - (ib0 - ib1) <= ib1,
        'a->b %d b->a %d (b->a laut b: %d) extra %s' % (moved_ab, moved_ba, len(ib0 - ib1), sql('select vnum from item where id in (%s)' % ','.join(map(str, ia1 - ia0 - (ib0 - ib1)))) .replace(chr(10), ' ') if ia1 - ia0 - (ib0 - ib1) else '-'))
    rec('H5 Won 20-3+2=19 / 10+3-2=11, Yang 99000 / 51000', (a.won, b.won, a.gold, b.gold) == (19, 11, 99000, 51000) and (dbwon('KiTest'), dbwon('KiEmp2')) == (19, 11),
        str((a.won, b.won, a.gold, b.gold, dbwon('KiTest'), dbwon('KiEmp2'))))
    vn = lambda name: sorted(int(x) for x in sql("select vnum from item where id in (%s)" % ','.join(map(str, (ib1 - ib0) if name == 'b' else (ia1 - ia0)))).split())
    rec('H6 b hat genau die angebotenen vnums (2x3er, 3x2er, 12x1er)', vn('b') == sorted(v for p, v in A_PLAN), '')
    lg = sql("select count(*) from log where how='EXCHANGE_TAKE' and time > now() - interval 2 minute", 'log')
    rec('H7 log.log 41 EXCHANGE_TAKE-Zeilen (24+17)', int(lg) >= 41, lg)
    # --- D1: Gegenstand an Feld 23 waehrend des Handels verschieben/fallen lassen/benutzen -> vom Server gesperrt
    a.pump(0.3); b.pump(0.3)
    bc = b_cells(b, A_PLAN)  # b hat jetzt die 17 Gegenstaende von a
    ia0, ib0 = ids('KiTest'), ids('KiEmp2')
    start(a, b)
    for pos, vnum in A_PLAN:
        b.c.send_raw(XS(ADD, 0, pos, 1, bc[pos])); b.pump(0.1)
    pumpboth(a, b, 0.8)
    free = b.free_inv(1)[0]
    pk = struct.pack('<HHBHBHB', C('ITEM_MOVE'), 11, 1, bc[23], 1, free, 0) + struct.pack('<HHBHIB', C('ITEM_DROP2'), 12, 1, bc[23], 0, 1) + \
        struct.pack('<HHBH', C('ITEM_USE'), 7, 1, bc[23])
    b.c.send_raw(pk); b.pump(0.8)
    still = b.inv.get((1, bc[23]))
    rec('D1a Gegenstand an Feld 23: Verschieben/Fallenlassen/Benutzen im Handel gesperrt', still is not None and (1, free) not in b.inv, str(still))
    b.c.send_raw(XS(ACC) * 2); a.c.send_raw(XS(ACC) * 2); pumpboth(a, b, 1.5)
    ia1, ib1 = ids('KiTest'), ids('KiEmp2')
    rec('D1b danach Abschluss: genau 17 b->a, keine Kopie', len(ia1 - ia0) == 17 and len(ib0 - ib1) == 17 and total_ok(ia0, ib0, ia1, ib1), 'a +%d b -%d' % (len(ia1 - ia0), len(ib0 - ib1)))
    # --- D2: Geber trennt direkt nach der eigenen Annahme (Partner hatte schon angenommen)
    ac = {}
    for pos, vnum in A_PLAN:
        ac[pos] = [c for (w, c), (v, n) in sorted(a.inv.items()) if w == 1 and v == vnum and c not in ac.values()][0]
    ia0, ib0 = ids('KiTest'), ids('KiEmp2')
    start(a, b)
    for pos, vnum in A_PLAN:
        a.c.send_raw(XS(ADD, 0, pos, 1, ac[pos])); a.pump(0.1)
    pumpboth(a, b, 0.8)
    rec('D2a 17 Gegenstaende erneut angeboten', len(adds(b, 0)) == 17, '%d' % len(adds(b, 0)))
    b.c.send_raw(XS(ACC)); b.pump(0.3)
    a.c.send_raw(XS(ACC)); a.c.close(); time.sleep(4); b.pump(1)
    ia1, ib1 = ids('KiTest'), ids('KiEmp2')
    rec('D2b a trennt im Annahme-Segment: keine Kopie, alle 17 auf genau einer Seite', total_ok(ia0, ib0, ia1, ib1) and len(ib1 - ib0) in (0, 17),
        'b +%d a -%d' % (len(ib1 - ib0), len(ia0 - ia1)))
    a.close(); logout(b)
    rec('D3 nach dem Abmelden: DB-Summe unveraendert', total_ok(ia0, ib0, ids('KiTest'), ids('KiEmp2')), '')
elif mode == 'full':
    nfree = int(sys.argv[2])
    a.pump(0.5)
    rec('F0 KiTest hat %d freie Felder' % nfree, True, '')
    bc = b_cells(b, B_PLAN)
    ia0, ib0 = ids('KiTest'), ids('KiEmp2')
    start(a, b)
    for pos, vnum in B_PLAN[:nfree + 1]:
        b.c.send_raw(XS(ADD, 0, pos, 1, bc[pos])); b.pump(0.1)
    pumpboth(a, b, 0.8)
    n0, m0 = len(a.chats), len(b.chats)
    b.c.send_raw(XS(ACC)); a.c.send_raw(XS(ACC)); pumpboth(a, b, 1.2)
    ia1, ib1 = ids('KiTest'), ids('KiEmp2')
    rec('F1 %d Gegenstaende bei %d freien Feldern -> abgelehnt, nichts bewegt' % (nfree + 1, nfree), ia1 == ia0 and ib1 == ib0 and any(p[4] == GC_END for p in b.exch),
        str((a.chats[n0:] + b.chats[m0:])[-2:]))
    start(a, b)
    for pos, vnum in B_PLAN[:nfree]:
        b.c.send_raw(XS(ADD, 0, pos, 1, bc[pos])); b.pump(0.1)
    pumpboth(a, b, 0.8)
    b.c.send_raw(XS(ACC)); a.c.send_raw(XS(ACC)); pumpboth(a, b, 1.2)
    ia2, ib2 = ids('KiTest'), ids('KiEmp2')
    rec('F2 genau %d Gegenstaende -> angenommen' % nfree, len(ia2 - ia1) == nfree and total_ok(ia1, ib1, ia2, ib2), 'a +%d' % len(ia2 - ia1))
elif mode == 'k9':
    bc = b_cells(b, B_PLAN)
    ac = {}
    for pos, vnum in A_PLAN:
        ac[pos] = a.give(vnum, 1, 0.7)
    a.cmd('/set KiTest won %d' % (10 - (a.won or 0)), 0.5); a.cmd('/set KiEmp2 won %d' % (10 - (b.won or 0)), 0.5)
    pumpboth(a, b, 0.5)
    ia0, ib0 = ids('KiTest'), ids('KiEmp2')
    start(a, b)
    for pos, vnum in A_PLAN:
        a.c.send_raw(XS(ADD, 0, pos, 1, ac[pos])); a.pump(0.1)
    for pos, vnum in B_PLAN:
        b.c.send_raw(XS(ADD, 0, pos, 1, bc[pos])); b.pump(0.1)
    a.c.send_raw(XS(WON, 4)); pumpboth(a, b, 1.0)
    a.c.send_raw(XS(ACC)); a.pump(0.2); b.c.send_raw(XS(ACC)); b.pump(0.15)
    m2t.kill9('channel1_core1'); time.sleep(5)
    ia1, ib1 = ids('KiTest'), ids('KiEmp2')
    rec('K1 kill -9 direkt nach Handel (24 + 17 Gegenstaende): DB beider Seiten aktuell', len(ia1 - ia0) == 24 and len(ib1 - ib0) == 17 and len(ib0 - ib1) == 24 and (ib0 - ib1) <= ia1 and not (ia1 & ib1),
        'a +%d b +%d' % (len(ia1 - ia0), len(ib1 - ib0)))
    rec('K2 Won in DB 6/14', (dbwon('KiTest'), dbwon('KiEmp2')) == (6, 14), str((dbwon('KiTest'), dbwon('KiEmp2'))))
summary()
