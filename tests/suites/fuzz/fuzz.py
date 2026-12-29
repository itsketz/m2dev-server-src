#!/usr/bin/env python3
"""Random-payload fuzzing of all registered CG headers in handshake, login and game phase.
Aufruf: fuzz.py <handshake|auth|login|game> [seed] [sekunden]   ([R2-15] Pfade/Ports/Konten aus m2t)"""
import json, os, random, struct, sys, time, socket
import m2t
import m2client as m
SZ = {k: v for k, v in m.L['CGSIZES'].items() if k != '_'}
acc = m2t.acc()
seed = int(sys.argv[2]) if len(sys.argv) > 2 else 1; rnd = random.Random(seed)
# [R2-15] Ursache "Phase game 0 Sitzungen" ([F-18]/Run 2): alle Phasen liefen von 127.0.0.1; die Fuzz-Phasen
# auth/login loesen die NETGUARD-Login-Sperre aus (10 Fehlversuche -> 60 s gesperrt), die direkt folgende
# game-Phase (45 s) bekam deshalb keine einzige Anmeldung ("closed by server"). Jede Phase nutzt jetzt
# eine eigene Quelladresse (ohne M2T_CLIENT_IP von tests/run.py: 127.0.2.<phase>).
PHASES = ('handshake', 'auth', 'login', 'game')
if not m.SOURCE_IP and sys.argv[1] in PHASES: m.SOURCE_IP = '127.0.2.%d' % (1 + PHASES.index(sys.argv[1]))
def pkt():
    name = rnd.choice(list(SZ)); hdr, size = SZ[name]
    extra = rnd.choice([0, 0, 0, rnd.randint(1, 64), rnd.randint(1, 600)])
    body = bytes(rnd.getrandbits(8) for _ in range(size - 4 + extra))
    return name, hdr, body
def ingame():
    a = m.Conn(m2t.AUTH_PORT); a.handshake()
    a.send(m.H('CG::LOGIN3'), m.cstr(acc[0], 31) + m.cstr(acc[1], 17))
    h, p, _ = a.wait({m.H('GC::AUTH_SUCCESS'), m.H('GC::LOGIN_FAILURE')}); a.close()
    if h != m.H('GC::AUTH_SUCCESS'): raise RuntimeError('auth ' + p[4:].split(b'\0')[0].decode())
    key = struct.unpack_from('<I', p, 4)[0]
    c = m.Conn(m2t.CORE1); c.handshake()
    c.send(m.H('CG::LOGIN2'), m.cstr(acc[0], 31) + struct.pack('<I', key))
    c.wait({m.H('GC::LOGIN_SUCCESS4')})
    c.send(m.H('CG::CHARACTER_SELECT'), bytes([0])); c.wait({m.H('GC::MAIN_CHARACTER')})
    c.send(m.H('CG::CLIENT_VERSION'), m.cstr('metin2client.exe', 33) + m.cstr('1215955205', 33)); c.send(m.H('CG::ENTERGAME'))
    return c
def alive(): return m2t.alive('channel1_core1', 'game_auth')
phase = sys.argv[1]; total = 0; sessions = 0; log = open(os.path.join(m2t.LOGS, 'fuzz_%s_%d.log' % (phase, seed)), 'w')
deadline = time.time() + float(sys.argv[3] if len(sys.argv) > 3 else 120)
while time.time() < deadline:
    try:
        if phase == 'game': c = ingame()
        elif phase == 'login':
            c = m.Conn(m2t.CORE1); c.handshake()
        elif phase == 'auth':
            c = m.Conn(m2t.AUTH_PORT); c.handshake()
        else:
            c = m.Conn(m2t.CORE1)
            while c.recv()[0] != m.H('GC::KEY_CHALLENGE'): pass
        sessions += 1
        for i in range(400):
            name, hdr, body = pkt(); log.write('%d %s %d\n' % (sessions, name, len(body))); log.flush()
            c.send(hdr, body); total += 1
            if i % 20 == 0:
                try: c.recv(0.05)
                except (TimeoutError, socket.timeout): pass
    except (ConnectionError, OSError, TimeoutError, RuntimeError, AssertionError, ValueError) as e:
        log.write('session end: %r\n' % e)
    try: c.close()
    except Exception: pass
    if not alive(): print('SERVER DOWN after', total, 'packets'); break
    time.sleep(1.2 if phase == 'game' else 0.05)
print(phase, 'seed', seed, 'sessions', sessions, 'packets', total, 'alive', alive())
