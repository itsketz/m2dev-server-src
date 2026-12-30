#!/usr/bin/env python3
"""[B4-01] Preisliste laden bei SQL-Fehler: db darf nicht abstuerzen (vorher mysql_fetch_row(NULL) in
RESULT_PRICELIST_LOAD / RESULT_PRICELIST_LOAD_FOR_UPDATE). Die Abfrage scheitert, weil myshop_pricelist waehrenddessen
umbenannt ist (nur Testdatenbank, am Ende immer zurueck). Konto KiTest (GM). Aufruf: pl.py [all|update|load]
  update: Laden mit Seidenbuendel oeffnen (CG::MYSHOP), ohne dass die Liste im db-Cache ist -> ..._LOAD_FOR_UPDATE
  load:   Seidenbuendel benutzen -> ..._LOAD: leere Liste, Laden-Fenster oeffnet trotzdem
  all:    beides, danach: Tabelle unveraendert und nach neuem Login die alte Liste (Fehler nicht im Cache)"""
import sys, struct, time, re
import m2t
from wlib import *

MODE = sys.argv[1] if len(sys.argv) > 1 else 'all'
SILK, VN = 71049, 30000
TABLE, AWAY = 'myshop_pricelist', 'myshop_pricelist_b401'
SEED = [(30000, 1234), (30001, 5678)]

def cell_of(s, vnum):
    c = [k[1] for k, (v, n) in s.inv.items() if v == vnum and k[0] == 1]
    return c[0] if c else None
def ensure(s, vnum):
    if cell_of(s, vnum) is None: s.cmd('/item %d 1' % vnum, 0.8)
    assert cell_of(s, vnum) is not None, 'Gegenstand %d fehlt' % vnum
    return cell_of(s, vnum)
def send_shop(s, entries):
    """entries: [(vnum, count, window, cell, price, disp, won)]; [] schliesst den Laden"""
    body = b''.join(struct.pack('<IBBHIBI', *e) for e in entries)
    s.c.send_raw(struct.pack('<HH', C('MYSHOP'), 4 + 33 + 1 + len(body)) + m.cstr('B401', 33) + bytes([len(entries)]) + body)
    s.pump(1.5)
def db_errs():
    with open(m2t.logfile('db'), errors='replace') as f: return f.read()
def db_says(text, secs=10):
    end = time.time() + secs
    while time.time() < end:
        if text in db_errs(): return True
        if not m2t.alive('db'): return False
        time.sleep(0.5)
    return False
def use_silk(s):
    n0 = len(s.chats)
    s.c.send(C('ITEM_USE'), struct.pack('<BH', 1, cell_of(s, SILK))); s.pump(2.5)
    new = ''.join(s.chats[n0:])
    return [tuple(map(int, x)) for x in re.findall(r'MyShopPriceList (\d+) (\d+)', new)], 'OpenPrivateShop' in new
def stored(pid): return m2t.sql('SELECT item_vnum, price FROM %s WHERE owner_id=%d ORDER BY item_vnum' % (TABLE, pid))
def db_alive(name):
    time.sleep(1)
    rec(name, m2t.alive('db'), '' if m2t.alive('db') else 'db beendet')

pid = int(m2t.sql("SELECT id FROM player WHERE name='KiTest'"))
m2t.sql('DELETE FROM %s WHERE owner_id=%d' % (TABLE, pid))
m2t.sql('INSERT INTO %s (owner_id, item_vnum, price) VALUES %s' % (TABLE, ','.join('(%d,%d,%d)' % (pid, v, p) for v, p in SEED)))
before = stored(pid)

a = W(0); a.pump(0.5)
a.cmd('/eventflag personal_shop 0', 0.4)
ensure(a, SILK); cell = ensure(a, VN)

m2t.sql('RENAME TABLE %s TO %s' % (TABLE, AWAY))
try:
    if MODE in ('all', 'update'):
        send_shop(a, [(VN, 1, 1, cell, 999, 0, 0)])
        rec('U1 SQL-Fehler beim Laden vor dem Aktualisieren gemeldet', db_says('PRICELIST_LOAD_FOR_UPDATE: '))
        db_alive('U2 db laeuft weiter (LOAD_FOR_UPDATE)')
        send_shop(a, [])
    if MODE in ('all', 'load') and m2t.alive('db'):
        cmds, opened = use_silk(a)
        rec('L1 SQL-Fehler beim Laden gemeldet', db_says('PRICELIST_LOAD: '))
        db_alive('L2 db laeuft weiter (LOAD)')
        rec('L3 leere Preisliste, Laden-Fenster oeffnet', cmds == [(1, 0)] and opened, 'cmds=%s open=%s' % (cmds, opened))
finally:
    m2t.sql('RENAME TABLE %s TO %s' % (AWAY, TABLE))

# update/load einzeln (von Hand): nach dem Fehler bei vorhandener Tabelle einen Laden oeffnen; was beim Beenden
# der db in der Tabelle steht, zeigt, ob der Fehler alte Preise geloescht hat
if MODE == 'load' and m2t.alive('db'):
    send_shop(a, [(VN, 1, 1, cell, 999, 0, 0)]); send_shop(a, [])

if MODE == 'all' and m2t.alive('db'):
    rec('R1 gespeicherte Preise unveraendert', stored(pid) == before, repr(stored(pid)))
    logout(a, 4); a = W(0); a.pump(0.8)   # neuer Login: Kern fragt die Liste wieder an
    cmds, opened = use_silk(a)
    rec('R2 alte Preisliste wieder geladen (kein leerer Cache)', sorted(cmds) == SEED and opened, 'cmds=%s' % cmds)
    rec('R3 db laeuft am Ende', m2t.alive('db'))
summary()
