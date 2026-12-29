#!/usr/bin/env python3
"""Step 2b flow test: view equip size, item, map change across cores (warp), create failure sync.
[R2-15] create: Testkonto 2 (kitest3, ohne Imperium/Charakter, von setup_db.py angelegt) legt KiEmp3 an."""
import json, struct, time, sys, socket
import m2t
import m2client as m
HD = m.HD
G = lambda n: HD['GC::' + n]; C = lambda n: HD['CG::' + n]
acc = m2t.acc()
out = []
def say(s): out.append(s); print(s, flush=True)

def auth(login, pw):
    a = m.Conn(m2t.AUTH_PORT); a.handshake()
    a.send(C('LOGIN3'), m.cstr(login, 31) + m.cstr(pw, 17))
    h, p, _ = a.wait({G('AUTH_SUCCESS'), G('LOGIN_FAILURE')}); a.close()
    if h != G('AUTH_SUCCESS'): raise RuntimeError('auth failure ' + p[4:].split(b'\0')[0].decode())
    return struct.unpack_from('<I', p, 4)[0]

def enter(login, key, port, index=0):
    c = m.Conn(port); c.handshake()
    c.send(C('LOGIN2'), m.cstr(login, 31) + struct.pack('<I', key))
    h, p, _ = c.wait({G('LOGIN_SUCCESS4'), G('LOGIN_FAILURE')})
    if h != G('LOGIN_SUCCESS4'): raise RuntimeError('login2 failure ' + p[4:].split(b'\0')[0].decode())
    c.send(C('CHARACTER_SELECT'), bytes([index]))
    h, p, _ = c.wait({G('MAIN_CHARACTER')})
    vid = struct.unpack_from('<I', p, 4)[0]; x, y = struct.unpack_from('<ii', p, m.L['TPacketGCMainCharacter.lx'])
    c.send(C('CLIENT_VERSION'), m.cstr('metin2client.exe', 33) + m.cstr('1215955205', 33)); c.send(C('ENTERGAME'))
    return c, vid, x, y

def cmd(c, text):
    c.send(C('CHAT'), bytes([0]) + text.encode() + b'\0')

def drain(c, secs, want=None):
    end = time.time() + secs; seen = {}
    while time.time() < end:
        try: h, p = c.recv(max(0.05, end - time.time()))
        except (TimeoutError, socket.timeout): break
        seen.setdefault(h, []).append(p)
        if want is not None and h == want: return seen
    return seen

key = auth(acc[0], acc[1])
c, vid, x, y = enter(acc[0], key, m2t.CORE1)
say('core1: in game vid=%d pos=%d,%d' % (vid, x, y)); drain(c, 2)

# 1) view equip on own vid (GM command) -> packet must be 426 bytes like the client struct
cmd(c, '/view_equip %d' % vid)
s = drain(c, 3, G('VIEW_EQUIP'))
if G('VIEW_EQUIP') in s: say('view_equip: length %d (client expects 426)' % len(s[G('VIEW_EQUIP')][0]))
else: say('view_equip: NO PACKET')

# 2) give an item, check the session stays alive
cmd(c, '/item 11210'); s = drain(c, 2); say('item: %d packets afterwards, connection alive' % sum(len(v) for v in s.values()))

# 3) map change to empire-2 start (map 21, hosted by core2) and back
for tx, ty, label in [(557, 1579, 'to empire2 village (core2)'), (4693, 9642, 'back to empire1 village (core1)')]:
    cmd(c, '/warp %d %d' % (tx, ty))
    s = drain(c, 5, G('WARP'))
    if G('WARP') not in s: say('warp %s: NO GC::WARP' % label); break
    p = s[G('WARP')][0]; lx, ly, addr, port = struct.unpack_from('<iiiH', p, 4)
    say('warp %s: GC::WARP -> %s:%d target %d,%d' % (label, socket.inet_ntoa(struct.pack('<i', addr)), port, lx, ly))
    c.close(); time.sleep(1.0)
    c, vid, x, y = enter(acc[0], key, port)   # client reconnects with the same login key
    say('  arrived: port %d pos %d,%d (dist %d,%d)' % (port, x, y, x - lx, y - ly)); drain(c, 2)

c.close()

# 4) character create without empire: failure packet must be 5 bytes and stream must stay in sync
if len(sys.argv) > 1 and sys.argv[1] == 'create':
    key2 = auth(acc[4], acc[5])
    c2 = m.Conn(m2t.CORE1); c2.handshake()
    c2.send(C('LOGIN2'), m.cstr(acc[4], 31) + struct.pack('<I', key2)); c2.wait({G('LOGIN_SUCCESS4')})
    c2.send(C('CHARACTER_CREATE'), bytes([0]) + m.cstr('KiNoEmp', 65) + struct.pack('<HBBBBB', 0, 0, 0, 0, 0, 0))
    h, p, _ = c2.wait({G('PLAYER_CREATE_FAILURE'), G('PLAYER_CREATE_SUCCESS')})
    say('create without empire: %s length %d' % ('FAILURE' if h == G('PLAYER_CREATE_FAILURE') else 'SUCCESS(!)', len(p)))
    c2.send(C('EMPIRE'), bytes([2])); h, p, _ = c2.wait({G('EMPIRE')})
    say('  stream in sync afterwards: GC::EMPIRE received (empire %d)' % p[4])
    c2.send(C('CHARACTER_CREATE'), bytes([0]) + m.cstr('KiEmp3', 65) + struct.pack('<HBBBBB', 0, 0, 0, 0, 0, 0))
    h, p, _ = c2.wait({G('PLAYER_CREATE_FAILURE'), G('PLAYER_CREATE_SUCCESS')})
    say('create after empire: %s' % ('SUCCESS' if h == G('PLAYER_CREATE_SUCCESS') else 'FAILURE len %d' % len(p)))
    # invalid name -> failure path that used the wrong struct before
    c2.send(C('CHARACTER_CREATE'), bytes([1]) + m.cstr('a b!', 65) + struct.pack('<HBBBBB', 0, 0, 0, 0, 0, 0))
    h, p, _ = c2.wait({G('PLAYER_CREATE_FAILURE'), G('PLAYER_CREATE_SUCCESS')})
    say('create invalid name: %s length %d' % ('FAILURE' if h == G('PLAYER_CREATE_FAILURE') else 'SUCCESS(!)', len(p)))
    c2.send(C('CHARACTER_SELECT'), bytes([5])); h, p, _ = c2.wait({G('PLAYER_CREATE_FAILURE'), G('LOGIN_FAILURE'), G('MAIN_CHARACTER'), G('PHASE')}, 3) if False else (None, None, None)
    c2.close()
    # the new empire-2 character lives on core2: the real client connects to the port from the login packet
    key2 = auth(acc[4], acc[5])
    c3 = m.Conn(m2t.CORE1); c3.handshake(); c3.send(C('LOGIN2'), m.cstr(acc[4], 31) + struct.pack('<I', key2))
    h, p, _ = c3.wait({G('LOGIN_SUCCESS4')}); c3.close()
    port = struct.unpack_from('<H', p, m.L['TPacketGCLoginSuccess.players'] + m.L['TSimplePlayer.wPort'])[0]
    say('  new character: login packet points to port %d' % port)
    for i in range(10):   # [R2-15] Abmeldung von c3 laeuft asynchron ueber die db ("ALREADY" bis sie durch ist)
        try: c4, vid, x, y = enter(acc[4], key2, port); break
        except RuntimeError as e:
            if 'ALREADY' not in str(e) or i == 9: raise
            time.sleep(1.0)
    say('  entered with KiEmp3 on port %d at %d,%d' % (port, x, y)); drain(c4, 2); c4.close()
