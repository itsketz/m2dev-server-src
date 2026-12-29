#!/usr/bin/env python3
"""[F-15] Testhelfer: f03lib.S + Won (POINT_WON 138). [R2-15] im Repo."""
import sys, time, struct, re
import m2t
from f03lib import *
import qlib
POINT_WON = 138
class W(S):
    def __init__(self, idx=0, port=m2t.CORE1, lang=None):
        self.won = None; self.wonchg = []
        self.sb = {}; self.mall = {}; self.inv = {}; self.gold = None; self.exch = []; self.shop = []; self.allpk = []
        self.key = qlib.auth(qlib.acc[idx * 2], qlib.acc[idx * 2 + 1]); self.login = qlib.acc[idx * 2]
        c = m.Conn(port); c.handshake()
        payload = m.cstr(self.login, 31) + struct.pack('<I', self.key)
        if lang is not None: payload += m.cstr(lang, 8)
        c.send(C('LOGIN2'), payload)
        h, p, _ = c.wait({G('LOGIN_SUCCESS4'), G('LOGIN_FAILURE')})
        c.send(C('CHARACTER_SELECT'), bytes([0]))
        h, p, _ = c.wait({G('MAIN_CHARACTER')})
        self.vid = struct.unpack_from('<I', p, 4)[0]
        c.send(C('CLIENT_VERSION'), m.cstr('metin2client.exe', 33) + m.cstr('1215955205', 33)); c.send(C('ENTERGAME'))
        self.c = c; self.chars = {}; self.items = {}; self.scripts = []; self.chats = []
        self.pump(3)
    def handle(self, h, p):
        super().handle(h, p)
        if h == G('PLAYER_POINT_CHANGE'):
            vid, typ = struct.unpack_from('<IB', p, 4); amt, val = struct.unpack_from('<ii', p, 9)
            if typ == POINT_WON and vid == getattr(self, 'vid', vid): self.won = val; self.wonchg.append((amt, val))
        elif h == G('PLAYER_POINTS'):
            self.won = struct.unpack_from('<i', p, 4 + 4 * POINT_WON)[0]
            self.gold = struct.unpack_from('<i', p, 4 + 4 * 11)[0]
def dbwon(name): return int(sql("select won from player where name='%s'" % name))
def dbgold(name): return int(sql("select gold from player where name='%s'" % name))
res = []
def rec(n, ok, info=''):
    res.append((n, ok)); print('%-52s %s %s' % (n, 'PASS' if ok else 'FAIL', info), flush=True)
def summary():
    print('--- %d Faelle, FAIL: %s' % (len(res), [n for n, ok in res if not ok]), flush=True)
def setwon(s, name, target):
    s.pump(0.3); cur = s.won
    if cur != target: s.cmd('/set %s won %d' % (name, target - cur), 0.8)
def setgold(s, name, target):
    s.pump(0.3); cur = s.gold
    if cur != target: s.cmd('/set %s gold %d' % (name, target - cur), 0.8)
def logout(s, secs=5):
    s.cmd('/phase_select', secs); s.close(); time.sleep(1.5)
