#!/usr/bin/env python3
"""[R2-01]/[R2-04] Regression: Privatladen-Paket (CG::MYSHOP) mit ungueltigen Eintraegen wird abgelehnt, Kern laeuft,
legitimer Laden mit 40 Sorten + Seidenbuendel (71049) oeffnet und die Preisliste (40 Eintraege) wird gespeichert und
beim naechsten Oeffnen wiedergegeben. KiTest (a, Verkaeufer, GM) / KiEmp2 (b, Besucher).
Nur Testumgebung. Aufruf: t_b1.py [main|restore]  ([R2-15] von B1 aus /tmp/b1 uebernommen; Pfade/Prozesspruefung ueber m2t;
restore braucht einen Neustart nur der db zwischen main und restore und ist deshalb nicht in tests/run.py)"""
import sys, struct, time, re, subprocess
import m2t
from wlib import *
SYSERR = m2t.logfile('channel1/core1')
MODE = sys.argv[1] if len(sys.argv) > 1 else 'main'
SILK, BUNDLE = 71049, 50200
VN = [30000 + i for i in range(45)]

def give(s, vnum, n=1):
    before = set(k for k, (v, c) in s.inv.items() if v == vnum)
    s.cmd('/item %d %d' % (vnum, n), 0.4)
    new = [k for k, (v, c) in s.inv.items() if v == vnum and k not in before]
    return new[0][1] if new else None
def cell_of(s, vnum):
    c = [k[1] for k, (v, n) in s.inv.items() if v == vnum and k[0] == 1]
    return c[0] if c else None
def ensure(s, vnum):
    return cell_of(s, vnum) if cell_of(s, vnum) is not None else give(s, vnum)
def send_shop(a, entries, sign='B1 Test'):
    """entries: [(vnum, count, window, cell, price, disp, won)]"""
    body = b''.join(struct.pack('<IBBHIBI', *e) for e in entries)
    a.c.send_raw(struct.pack('<HH', C('MYSHOP'), 4 + 33 + 1 + len(body)) + m.cstr(sign, 33) + bytes([len(entries)]) + body)
    a.pump(1.2)
def close_shop(a):
    a.c.send_raw(struct.pack('<HH', C('MYSHOP'), 4 + 33 + 1) + m.cstr('B1 Test', 33) + bytes([0])); a.pump(0.6)
def visit(a, b):
    b.shop.clear(); b.c.send(C('ON_CLICK'), struct.pack('<I', a.vid)); b.pump(1.0)
    st = [p for p in b.shop if p[4] == 0]
    if not st: return None
    p = st[-1]; out = {}
    for i in range(40):
        o = 9 + i * 47
        vnum, price, cnt = struct.unpack_from('<IIB', p, o)
        if vnum: out[i] = (vnum, price, cnt)
    return out
def leave(b): b.c.send_raw(struct.pack('<HHB', C('SHOP'), 5, 0)); b.pump(0.4)
def syserr_tail(n0):
    with open(SYSERR, 'rb') as f: f.seek(n0); return f.read().decode('latin1', 'replace')
def syserr_size():
    try:
        import os; return os.path.getsize(SYSERR)
    except OSError: return 0
def core_alive():
    """laeuft channel1_core1 dieser Testlaufzeit (PID-Datei, Zombies zaehlen nicht)?"""
    return m2t.alive('channel1_core1')
def pricelist_cmds(s, n0): return [tuple(map(int, x)) for x in re.findall(r'MyShopPriceList (\d+) (\d+)', ''.join(s.chats[n0:]))]
def use_cell(s, cell): s.c.send(C('ITEM_USE'), struct.pack('<BH', 1, cell)); s.pump(1.5)

# Besucher neben den Verkaeufer setzen (beide offline; nur Test-DB), damit ON_CLICK den Laden erreicht
sql("update player p join player k on k.name='KiTest' set p.map_index=k.map_index, p.x=k.x+200, p.y=k.y, p.exit_map_index=k.map_index, p.exit_x=k.x+200, p.exit_y=k.y where p.name='KiEmp2'")
a = W(0); b = W(1); a.pump(0.5); b.pump(0.5)
a.cmd('/eventflag personal_shop 0', 0.4)
if MODE == 'restore':
    # nach Neustart von db: Preisliste kommt aus der Tabelle myshop_pricelist
    silk = ensure(a, SILK); n0 = len(a.chats); use_cell(a, silk)
    got = pricelist_cmds(a, n0)
    exp = sorted((v, 1000 + i) for i, v in enumerate(VN[:40]))
    rec('R1 Preisliste nach db-Neustart (40 Eintraege)', sorted(got) == exp, 'got %d' % len(got))
    summary(); sys.exit(0)

silk = ensure(a, SILK)
if cell_of(a, BUNDLE) is None: a.cmd('/item %d 5' % BUNDLE, 0.8)
cells = {}
for v in VN:
    c = ensure(a, v)
    if c is not None: cells[v] = c
assert len(cells) == len(VN), 'Inventar: %d von %d Testgegenstaenden' % (len(cells), len(VN))
close_shop(a) if visit(a, b) else None; leave(b)

def bad(name, entries, needle):
    n0 = syserr_size(); send_shop(a, entries); sh = visit(a, b); leave(b)
    log = syserr_tail(n0)
    ok = sh is None and needle in log and core_alive()
    rec(name, ok, 'shop=%s log=%r' % (None if sh is None else len(sh), log.strip().splitlines()[-1][-110:] if log.strip() else ''))
    if sh is not None: close_shop(a)

E = lambda i, v, disp=None, price=None, won=0, win=1, cell=None: (v, 1, win, cells[v] if cell is None else cell, 1000 + i if price is None else price, i if disp is None else disp, won)
bad('B1 45 Sorten (PoC) abgelehnt', [E(i, v) for i, v in enumerate(VN[:45])], 'MYSHOP: too many items 45')
bad('B2 41 Sorten abgelehnt', [E(i, v) for i, v in enumerate(VN[:41])], 'MYSHOP: too many items 41')
bad('B3 255 Eintraege (bCount 255) abgelehnt', [E(i % 45, VN[i % 45]) for i in range(255)], 'MYSHOP: too many items 255')
bad('B4 display_pos 40 abgelehnt', [E(0, VN[0], disp=40)], 'display_pos out of range')
bad('B5 display_pos 255 abgelehnt', [E(0, VN[0]), E(1, VN[1], disp=255)], 'display_pos out of range')
bad('B6 doppelte display_pos abgelehnt', [E(0, VN[0], disp=3), E(1, VN[1], disp=3)], 'duplicate display_pos')
bad('B7 doppelte Inventarposition abgelehnt', [E(0, VN[0], disp=0), E(1, VN[0], disp=1)], 'duplicate item position')
bad('B8 Zelle 180 (Ausruestung) abgelehnt', [E(0, VN[0], cell=180)], 'invalid item position')
bad('B9 Fenster 0 (RESERVED) abgelehnt', [E(0, VN[0], win=0)], 'invalid item position')
bad('B10 Fenster SAFEBOX abgelehnt', [E(0, VN[0], win=3, cell=0)], 'invalid item position')
bad('B11 Yang-Preis GOLD_MAX abgelehnt', [E(0, VN[0], price=2000000000)], 'yang price out of range')
bad('B12 Yang-Preis 2^32-1 abgelehnt', [E(0, VN[0], price=0xFFFFFFFF)], 'yang price out of range')
bad('B13 Won-Preis WON_MAX+1 abgelehnt', [E(0, VN[0], won=1000000)], 'won price out of range')
rec('B14 Kern laeuft, Verbindung lebt', core_alive() and a.vid is not None and (a.pump(0.3) or True))

# legitim: 40 Sorten, Feld 0..39, Seidenbuendel -> Laden offen, Preisliste an db
n0 = syserr_size()
send_shop(a, [E(i, v) for i, v in enumerate(VN[:40])])
sh = visit(a, b)
rec('L1 Laden mit 40 Sorten + Seidenbuendel offen', sh is not None and len(sh) == 40 and all(sh[i] == (VN[i], 1000 + i, 1) for i in range(40)), str(None if sh is None else len(sh)))
leave(b)
rec('L2 kein Fehler in syserr', 'MYSHOP' not in syserr_tail(n0) and 'count overflow' not in syserr_tail(n0), syserr_tail(n0).strip()[-160:])
rec('L3 Seidenbuendel nicht verbraucht', cell_of(a, SILK) is not None)
close_shop(a)
rec('L4 Laden geschlossen', visit(a, b) is None); leave(b)
# Wiedergabe: neu einloggen (m_bNoOpenedShop), Seidenbuendel benutzen -> 40 Preisbefehle aus dem db-Cache
logout(a, 4); a = W(0); a.pump(0.8)
n0 = len(a.chats); use_cell(a, cell_of(a, SILK))
got = pricelist_cmds(a, n0)
exp = sorted((v, 1000 + i) for i, v in enumerate(VN[:40]))
rec('L5 Preisliste wiedergegeben (40 Eintraege, Preise)', sorted(got) == exp, 'got %d' % len(got))
rec('L6 OpenPrivateShop-Befehl', 'OpenPrivateShop' in ''.join(a.chats[n0:]))
# Teilmenge: 3 Sorten, neue Preise -> Cache: 3 neue + 37 alte = 40
send_shop(a, [E(i, v, price=5000 + i) for i, v in enumerate(VN[:3])])
sh = visit(a, b); leave(b)
rec('L7 Laden mit 3 Sorten offen', sh is not None and len(sh) == 3, str(None if sh is None else len(sh)))
close_shop(a)
rec('L8 Kern laeuft am Ende', core_alive())
# Preise fuer den restore-Lauf wiederherstellen (alle 40 wie oben)
send_shop(a, [E(i, v) for i, v in enumerate(VN[:40])]); close_shop(a)
summary()
