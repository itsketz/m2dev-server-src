#!/usr/bin/env python3
"""[F-03] Testhelfer: Sitzung mit Inventar-/Lager-Zustand, Lager oeffnen, SQL. [R2-15] im Repo, SQL ueber m2t."""
import sys, time, struct, subprocess, re, socket
import m2t, qlib
G, C, m = qlib.G, qlib.C, qlib.m

def sql(q, db='player'):
    return m2t.sql(q, db)

_SIZE = {}
class S(qlib.S):
    """qlib.S plus Lager (SAFEBOX_SET/DEL), Inventar mit Anzahl, Gold, Handel."""
    def __init__(self, idx=0, port=m2t.CORE1):
        self.sb = {}; self.mall = {}; self.inv = {}; self.gold = None; self.exch = []; self.shop = []; self.allpk = []
        super().__init__(idx, port)

    def handle(self, h, p):
        super().handle(h, p)
        self.allpk.append((h, p))
        if h in (G('SAFEBOX_SET'), G('MALL_SET')):
            win, cell = struct.unpack_from('<BH', p, 4); vnum = struct.unpack_from('<I', p, 7)[0]; cnt = p[11]
            (self.sb if h == G('SAFEBOX_SET') else self.mall)[cell] = (vnum, cnt)
        elif h in (G('SAFEBOX_DEL'), G('MALL_DEL')):
            win, cell = struct.unpack_from('<BH', p, 4)
            (self.sb if h == G('SAFEBOX_DEL') else self.mall).pop(cell, None)
        elif h == G('ITEM_SET'):
            win, cell = struct.unpack_from('<BH', p, 4); vnum = struct.unpack_from('<I', p, 7)[0]; cnt = p[11]
            if vnum: self.inv[(win, cell)] = (vnum, cnt)
            else: self.inv.pop((win, cell), None)
        elif h == G('ITEM_UPDATE'):
            win, cell = struct.unpack_from('<BH', p, 4); cnt = p[7]
            if (win, cell) in self.inv: self.inv[(win, cell)] = (self.inv[(win, cell)][0], cnt)
            if win == 3 and cell in self.sb: self.sb[cell] = (self.sb[cell][0], cnt)
        elif h == G('ITEM_DEL'):
            win, cell = struct.unpack_from('<BH', p, 4); self.inv.pop((win, cell), None)
        elif h == G('PLAYER_POINT_CHANGE'):
            vid, typ = struct.unpack_from('<IB', p, 4); val = struct.unpack_from('<i', p, 13)[0]
            if typ == 11 and vid == getattr(self, 'vid', vid): self.gold = val
        elif h == G('PLAYER_POINTS'):
            self.gold = struct.unpack_from('<i', p, 4 + 4 * 11)[0]
        elif h == G('EXCHANGE'):
            self.exch.append(p)
        elif h == G('SHOP'):
            self.shop.append(p)

    def open_safebox(self, pw='000000'):
        """Lagerverwalter 9005 ueber die Quest, Passwort. Gibt True zurueck, wenn das Lager offen ist."""
        for attempt in range(2):
            n0 = len(self.chats)
            vid = self.spawn(9005)
            t = self.click(vid)
            trace = [(vid, t)]	# Diagnose, falls das Lager nicht aufgeht
            for i in range(8):
                if not t: break
                mm = re.search(r'\[QUESTION ([^\]]*)\]', t)
                if mm:
                    opts = mm.group(1).split('|'); idx = 0
                    for k, o in enumerate(opts):
                        if ('Lager' in o or 'torage' in o or 'Storeroom' in o) and 'tem' not in o: idx = k
                    t = self.answer(idx)
                else:
                    t = self.nxt()
                trace.append(t)
            self.pump(1.5)
            if any('ShowMeSafeboxPassword' in c for c in self.chats[n0:]):
                self.sb.clear()
                self.cmd('/safebox_password %s' % pw, 2.0)
                return True
            print('open_safebox Versuch %d fehlgeschlagen: NPC %s, Dialog %r, Chat %r'
                  % (attempt + 1, trace[0][0], [trace[0][1]] + trace[1:], self.chats[n0:][-6:]), flush=True)
        return False

    def close_safebox(self):
        self.cmd('/safebox_close', 1.0)

    def checkin(self, inv_cell, sb_pos):
        self.c.send(C('SAFEBOX_CHECKIN'), struct.pack('<BBH', sb_pos, 1, inv_cell))

    def checkout(self, sb_pos, inv_cell):
        self.c.send(C('SAFEBOX_CHECKOUT'), struct.pack('<BBH', sb_pos, 1, inv_cell))

    def sb_move(self, src, dst, count=0):
        self.c.send(C('SAFEBOX_ITEM_MOVE'), struct.pack('<BHBHB', 2, src, 2, dst, count))

    def item_move(self, src, dst, count=0, win=1, dwin=1):
        self.c.send(C('ITEM_MOVE'), struct.pack('<BHBHB', win, src, dwin, dst, count))

    def free_inv(self, n=1):
        used = set()
        for (w, c), (v, k) in self.inv.items():
            if w != 1 or c >= 90: continue
            sz = _SIZE.get(v)
            if sz is None:
                try: sz = _SIZE[v] = int(sql('select size from item_proto where vnum=%d' % v) or 1)
                except Exception: sz = _SIZE[v] = 3
            for i in range(sz): used.add(c + 5 * i)
        return [c for c in range(90) if c not in used][:n]

def pid_of(name):
    return int(sql("select id from player where name='%s'" % name))

def items(owner, window=None):
    w = (" and window='%s'" % window) if window else ''
    out = sql("select id,window,pos,vnum,count from item where owner_id=%d%s order by window,pos" % (owner, w))
    return [tuple(x.split('\t')) for x in out.splitlines() if x]

def vnum_total(owner_pid, account_id, vnum):
    a = sql("select coalesce(sum(count),0) from item where vnum=%d and ((owner_id=%d and window in ('INVENTORY','EQUIPMENT','BELT_INVENTORY','DRAGON_SOUL_INVENTORY')) or (owner_id=%d and window in ('SAFEBOX','MALL')))" % (vnum, owner_pid, account_id))
    return int(a)

def warp(s, x, y):
    """GM-/warp, GC::WARP abwarten, mit demselben Schluessel am Zielkern anmelden (wie flow2b)."""
    s.c.send(C('CHAT'), bytes([0]) + ('/warp %d %d' % (x, y)).encode() + b'\0')
    got = []
    s.pump(6, until=lambda h: h == G('WARP') and got.append(1) is None)
    wp = [p for h, p in s.allpk if h == G('WARP')]
    if not wp: raise RuntimeError('kein GC::WARP')
    lx, ly, addr, port = struct.unpack_from('<iiiH', wp[-1], 4)
    s.allpk.clear(); s.c.close(); time.sleep(1.0)
    c = m.Conn(port); c.handshake()
    c.send(C('LOGIN2'), m.cstr(s.login, 31) + struct.pack('<I', s.key))
    h, p, _ = c.wait({G('LOGIN_SUCCESS4'), G('LOGIN_FAILURE')}, 60)
    if h != G('LOGIN_SUCCESS4'): raise RuntimeError('login2 nach warp fehlgeschlagen')
    c.send(C('CHARACTER_SELECT'), bytes([0]))
    h, p, _ = c.wait({G('MAIN_CHARACTER')}, 60)
    s.vid = struct.unpack_from('<I', p, 4)[0]
    c.send(C('CLIENT_VERSION'), m.cstr('metin2client.exe', 33) + m.cstr('1215955205', 33)); c.send(C('ENTERGAME'))
    s.c = c; s.chars = {}; s.inv = {}; s.sb = {}; s.items = {}
    s.pump(3)
    return port
