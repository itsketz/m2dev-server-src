#!/usr/bin/env python3
"""Step 2c quest test helpers: login, NPC click, dialog handling, item use. [R2-15] Pfade/Konten aus m2t."""
import json, struct, time, socket, re
import m2t
import m2client as m
HD = m.HD
G = lambda n: HD['GC::' + n]; C = lambda n: HD['CG::' + n]
acc = m2t.acc()

def auth(login, pw):
    a = m.Conn(m2t.AUTH_PORT); a.handshake()
    a.send(C('LOGIN3'), m.cstr(login, 31) + m.cstr(pw, 17))
    h, p, _ = a.wait({G('AUTH_SUCCESS'), G('LOGIN_FAILURE')}); a.close()
    if h != G('AUTH_SUCCESS'): raise RuntimeError('auth failure')
    return struct.unpack_from('<I', p, 4)[0]

class S:
    def __init__(self, idx=0, port=m2t.CORE1):
        self.key = auth(acc[idx * 2], acc[idx * 2 + 1]); self.login = acc[idx * 2]
        c = m.Conn(port); c.handshake()
        c.send(C('LOGIN2'), m.cstr(self.login, 31) + struct.pack('<I', self.key))
        h, p, _ = c.wait({G('LOGIN_SUCCESS4'), G('LOGIN_FAILURE')})
        c.send(C('CHARACTER_SELECT'), bytes([0]))
        h, p, _ = c.wait({G('MAIN_CHARACTER')})
        self.vid = struct.unpack_from('<I', p, 4)[0]
        c.send(C('CLIENT_VERSION'), m.cstr('metin2client.exe', 33) + m.cstr('1215955205', 33)); c.send(C('ENTERGAME'))
        self.c = c; self.chars = {}; self.items = {}; self.scripts = []; self.chats = []
        self.pump(3)

    def handle(self, h, p):
        if h == G('CHARACTER_ADD'):
            vid = struct.unpack_from('<I', p, 4)[0]; race = struct.unpack_from('<H', p, 25)[0]
            self.chars[vid] = race
        elif h == G('ITEM_SET'):
            win, cell = struct.unpack_from('<BH', p, 4); vnum = struct.unpack_from('<I', p, 7)[0]
            if win == 1:
                if vnum: self.items[cell] = vnum
                else: self.items.pop(cell, None)
        elif h == G('ITEM_DEL'):
            pass
        elif h == G('SCRIPT'):
            n = struct.unpack_from('<H', p, 5)[0]
            self.scripts.append(p[7:7 + n].split(b'\0')[0].decode('latin1'))
        elif h == G('CHAT'):
            self.chats.append(p[4:].decode('latin1', 'replace'))

    def pump(self, secs, until=None):
        end = time.time() + secs
        while time.time() < end:
            try: h, p = self.c.recv(max(0.05, end - time.time()))
            except (TimeoutError, socket.timeout): break
            self.handle(h, p)
            if until and until(h): break

    def cmd(self, text, secs=1.0):
        self.c.send(C('CHAT'), bytes([0]) + text.encode() + b'\0'); self.pump(secs)

    def script(self, secs=1.5):
        n = len(self.scripts)
        self.pump(secs, until=lambda h: h == G('SCRIPT'))
        self.pump(0.3)
        return '\n'.join(self.scripts[n:]) if len(self.scripts) > n else None

    def spawn(self, race):
        before = set(v for v, r in self.chars.items() if r == race)
        self.cmd('/mob %d' % race, 0.8)
        new = [v for v, r in self.chars.items() if r == race and v not in before]
        return new[0] if new else (sorted(before)[-1] if before else None)

    def click(self, vid):
        self.c.send(C('ON_CLICK'), struct.pack('<I', vid)); return self.script()

    def answer(self, i):  # 0-based for menus/select, 254 = next
        self.c.send(C('SCRIPT_ANSWER'), bytes([i])); return self.script()

    def nxt(self): return self.answer(254)

    def input(self, text):
        self.c.send(C('QUEST_INPUT_STRING'), m.cstr(text, 65)); return self.script()

    def use(self, vnum):
        cells = [c for c, v in self.items.items() if v == vnum]
        if not cells:
            self.cmd('/item %d' % vnum, 1.5); cells = [c for c, v in self.items.items() if v == vnum]
        if not cells: return None
        self.c.send(C('ITEM_USE'), struct.pack('<BH', 1, cells[0])); return self.script()

    def close(self): self.c.close()

def menu_index(text, needle):
    m_ = re.search(r'\[QUESTION ([^\]]*)\]', text or '')
    if not m_: return None
    for part in m_.group(1).split('|'):
        n, _, t = part.partition(';')
        if needle in t: return int(n) - 1
    return None

def errlog(path=m2t.logfile('channel1/core1'), start=0):
    with open(path, encoding='latin1') as f: lines = f.readlines()
    return lines[start:]

def errpos(path=m2t.logfile('channel1/core1')):
    with open(path, encoding='latin1') as f: return len(f.readlines())
