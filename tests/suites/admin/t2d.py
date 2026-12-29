#!/usr/bin/env python3
"""Step 2d runtime tests (flood/abuse protection). [R2-15] im Repo; Pfade/Ports/Konten/Admin-Passwort aus m2t.
Usage: t2d.py <test> [...]   tests: connflood maxip handshake incomplete preauth padding pktflood byteflood
                                    burst p2p admin answer loginspam login2spam all"""
import sys, time, socket, struct, re, os, subprocess
import m2t
import m2client as m
import json
HD = m.HD
G = lambda n: HD['GC::' + n]; C = lambda n: HD['CG::' + n]
acc = m2t.acc()
RT = m2t.CH
CORE1 = m2t.CORE1; AUTH = m2t.AUTH_PORT
results = []

def say(s): print(s, flush=True)
def check(name, ok, detail=''):
    results.append((name, ok)); say('%-60s %s %s' % (name, 'OK' if ok else 'FEHLER', detail))

def conn(port, src=None, timeout=10, host='127.0.0.1'):
    c = m.Conn.__new__(m.Conn)
    c.s = socket.create_connection((host, port), timeout=timeout, source_address=(src, 0) if src else None)
    c.buf = b''; c.active = False; c.txc = 0; c.rxc = 0; c.last = (0, 0)
    return c

def is_closed(c, wait=3.0):
    """True if the server closes the connection within `wait` seconds (answers pings meanwhile)."""
    end = time.time() + wait
    try:
        while time.time() < end:
            try: c.recv(max(0.05, end - time.time()))
            except (TimeoutError, socket.timeout): pass
    except (ConnectionError, OSError, ValueError): return True
    return False

def raw_closed(s, wait=3.0):
    """Plain socket: read until EOF/timeout."""
    s.settimeout(wait); end = time.time() + wait
    try:
        while time.time() < end:
            d = s.recv(65536)
            if not d: return True
    except socket.timeout: return False
    except OSError: return True
    return False

def logpos(proc, f='syserr.log'):
    with open('%s/%s/%s' % (RT, proc, f), encoding='latin1') as fh: return len(fh.readlines())
def logsince(proc, pos, f='syserr.log'):
    time.sleep(1.2)
    with open('%s/%s/%s' % (RT, proc, f), encoding='latin1') as fh: return [l.rstrip() for l in fh.readlines()[pos:]]

def auth(login, pw, src=None):
    a = conn(AUTH, src); a.handshake()
    a.send(C('LOGIN3'), m.cstr(login, 31) + m.cstr(pw, 17))
    h, p, _ = a.wait({G('AUTH_SUCCESS'), G('LOGIN_FAILURE')}); a.close()
    if h != G('AUTH_SUCCESS'): raise RuntimeError('auth failure ' + p[4:].split(b'\0')[0].decode())
    return struct.unpack_from('<I', p, 4)[0]

def enter(login, key, port=CORE1, src=None):
    c = conn(port, src); c.handshake()
    c.send(C('LOGIN2'), m.cstr(login, 31) + struct.pack('<I', key))
    h, p, _ = c.wait({G('LOGIN_SUCCESS4'), G('LOGIN_FAILURE')})
    if h != G('LOGIN_SUCCESS4'): raise RuntimeError('login2 failure ' + p[4:].split(b'\0')[0].decode())
    c.send(C('CHARACTER_SELECT'), bytes([0]))
    h, p, _ = c.wait({G('MAIN_CHARACTER')})
    vid = struct.unpack_from('<I', p, 4)[0]; x, y = struct.unpack_from('<ii', p, m.L['TPacketGCMainCharacter.lx'])
    c.send(C('CLIENT_VERSION'), m.cstr('metin2client.exe', 33) + m.cstr('1215955205', 33)); c.send(C('ENTERGAME'))
    drain(c, 2)
    return c, vid, x, y

def drain(c, secs):
    end = time.time() + secs; n = 0
    while time.time() < end:
        try: c.recv(max(0.05, end - time.time())); n += 1
        except (TimeoutError, socket.timeout): break
    return n

def session_ok(src):
    try:
        key = auth(acc[0], acc[1], src); c, vid, x, y = enter(acc[0], key, CORE1, src)
        c.send(C('CHAT'), bytes([0]) + b'hallo 2d\0'); alive = not is_closed(c, 1.5); c.close(); return alive
    except Exception as e:
        say('   session from %s: %r' % (src, e)); return False

# ---------------------------------------------------------------- tests
def t_connflood():
    p = logpos('channel1/core1')
    socks = []; refused = 0
    for i in range(40):
        s = socket.create_connection(('127.0.0.1', CORE1), timeout=5, source_address=('127.0.0.3', 0)); socks.append(s)
    time.sleep(0.5)
    for s in socks:
        s.settimeout(0.5)
        try:
            d = s.recv(4096)
            if not d: refused += 1
        except socket.timeout: pass
        except OSError: refused += 1
    check('connflood: 40 Verbindungen in <1 s von 127.0.0.3 -> 10 abgewiesen', refused == 10, '(abgewiesen %d)' % refused)
    check('connflood: andere IP (127.0.0.4) spielt normal waehrenddessen', session_ok('127.0.0.4'))
    for s in socks: s.close()
    new = [l for l in logsince('channel1/core1', p) if 'NETGUARD' in l]
    check('connflood: genau 1 syserr-Zeile fuer den Vorfall', len(new) == 1, new[:1])
    time.sleep(11.5)
    newl = [l for l in logsince('channel1/core1', 0, 'syslog.log') if 'connections refused in the last window' in l and '127.0.0.3' in l]
    check('connflood: Zusammenfassung im syslog nach Fensterende', len(newl) >= 1, newl[-1:] if newl else '')
    s = socket.create_connection(('127.0.0.1', CORE1), timeout=5, source_address=('127.0.0.3', 0))
    check('connflood: nach Fensterende wieder zugelassen', not raw_closed(s, 1.0)); s.close()

def t_maxip():
    # 32 handshaked (= long-living) connections from one IP, spread over two windows
    conns = []
    for i in range(25):
        c = conn(CORE1, '127.0.0.6'); c.handshake(); conns.append(c)
    time.sleep(10.5)
    for i in range(7):
        c = conn(CORE1, '127.0.0.6'); c.handshake(); conns.append(c)
    s = socket.create_connection(('127.0.0.1', CORE1), timeout=5, source_address=('127.0.0.6', 0))
    check('maxip: 33. gleichzeitige Verbindung von 127.0.0.6 abgewiesen', raw_closed(s, 1.5)); s.close()
    alive = sum(1 for c in conns if not is_closed(c, 0.05))
    check('maxip: die 32 offenen Verbindungen bleiben bestehen', alive == 32, '(%d)' % alive)
    conns[0].close(); time.sleep(0.5)
    c = conn(CORE1, '127.0.0.6')
    try: c.handshake(); ok = True
    except Exception: ok = False
    check('maxip: nach Schliessen einer Verbindung wieder Platz', ok)
    for x in conns[1:] + [c]: x.close()

def t_handshake():
    s = socket.create_connection(('127.0.0.1', CORE1), timeout=10); t0 = time.time()
    closed = raw_closed(s, 9.0); dt = time.time() - t0
    check('handshake: Verbindung ohne Schluesselaustausch nach ~5 s getrennt', closed and 4.0 <= dt <= 7.5, '(%.1f s)' % dt); s.close()

def t_incomplete():
    p = logpos('channel1/core1')
    c = conn(CORE1); c.handshake(); t0 = time.time()       # PHASE_LOGIN, encrypted
    c.send_raw(struct.pack('<HH', C('PONG'), 60000) + b'x' * 100)
    closed = False
    c.s.settimeout(30)
    try:
        while time.time() - t0 < 30:
            d = c.s.recv(65536)
            if not d: closed = True; break
    except OSError: closed = True
    dt = time.time() - t0
    check('incomplete: unvollstaendiger Frame (60000) nach ~20 s getrennt', closed and 19 <= dt <= 23, '(%.1f s)' % dt); c.close()
    new = [l for l in logsince('channel1/core1', p) if 'incomplete packet' in l]
    check('incomplete: syserr-Eintrag', len(new) == 1, new[:1])
    # trickle: a complete frame every 5 s keeps the connection (progress)
    c = conn(CORE1); c.handshake()
    for i in range(6):
        c.send(C('PONG')); time.sleep(5)
    check('incomplete: langsamer, aber vollstaendiger Verkehr (30 s) bleibt verbunden', not is_closed(c, 0.5)); c.close()

def t_preauth():
    c = conn(CORE1)
    while c.recv()[0] != G('KEY_CHALLENGE'): pass
    c.s.sendall(struct.pack('<HH', C('TEXT'), 5000))
    check('preauth: 5000-Byte-Frame in der Handshake-Phase sofort getrennt', is_closed(c, 2.0)); c.close()
    a = conn(AUTH); a.handshake()
    a.send_raw(struct.pack('<HH', C('LOGIN3'), 4000))
    check('preauth: 4000-Byte-Frame in der Auth-Phase sofort getrennt', is_closed(a, 2.0)); a.close()

def t_padding():
    c = conn(CORE1); c.handshake()
    c.send_raw(b'\0\0' * 10 + struct.pack('<HH', C('PONG'), 4))
    check('padding: 10 Null-Header + Paket bleiben erlaubt', not is_closed(c, 1.5)); c.close()
    c = conn(CORE1); c.handshake()
    c.send_raw(b'\0\0' * 5000)
    check('padding: 5000 Null-Header -> getrennt', is_closed(c, 2.0)); c.close()

def t_pktflood():
    p = logpos('channel1/core1')
    c = conn(CORE1); c.handshake()
    c.send_raw(struct.pack('<HH', C('PONG'), 4) * 3000)
    check('pktflood: 3000 Pakete auf einmal -> getrennt', is_closed(c, 3.0)); c.close()
    new = [l for l in logsince('channel1/core1', p) if 'packets/s' in l]
    check('pktflood: 1 syserr-Zeile', len(new) == 1, new[:1])
    c = conn(CORE1); c.handshake()
    for i in range(10):                     # 250 packets/s for 10 s (below 300/s)
        c.send_raw(struct.pack('<HH', C('PONG'), 4) * 25); time.sleep(0.1)
    check('pktflood: 250 Pakete/s ueber 10 s bleiben erlaubt', not is_closed(c, 1.0)); c.close()

def t_byteflood():
    p = logpos('channel1/core1')
    c = conn(CORE1); c.handshake()
    big = struct.pack('<HH', C('PONG'), 60000) + b'\0' * 59996
    c.send_raw(big * 6)
    check('byteflood: 360 KB in einem Schub -> getrennt', is_closed(c, 3.0)); c.close()
    new = [l for l in logsince('channel1/core1', p) if 'bytes/s' in l]
    check('byteflood: 1 syserr-Zeile', len(new) == 1, new[:1])

def t_burst():
    key = auth(acc[0], acc[1]); c, vid, x, y = enter(acc[0], key)
    ts = lambda: (c.server_time + int((time.time() - c.t0) * 1000)) & 0xffffffff
    # combat-like burst: 300 move + 300 attack + 100 sync in one go
    data = b''
    for i in range(300):
        data += struct.pack('<HH', C('MOVE'), 19) + struct.pack('<BBBiiI', 1, 0, 0, x + (i % 5) * 10, y, ts())
    for i in range(300):
        pl = struct.pack('<BIBB', 0, vid, 0, 0)   # TPacketCGAttack: bType, dwVID, bCRCMagicCubeProcPiece, bCRCMagicCubeFilePiece
        data += struct.pack('<HH', C('ATTACK'), 4 + len(pl)) + pl
    c.send_raw(data)
    alive1 = not is_closed(c, 2.0)
    # sustained: 120 packets/s for 8 s
    for i in range(16):
        d = b''
        for j in range(60):
            d += struct.pack('<HH', C('MOVE'), 19) + struct.pack('<BBBiiI', 1, 0, 0, x + j, y, ts())
        c.send_raw(d); time.sleep(0.5)
    alive2 = not is_closed(c, 1.0)
    check('burst: 600 Bewegungs-/Angriffspakete auf einmal -> Verbindung bleibt', alive1)
    check('burst: 120 Pakete/s ueber 8 s -> Verbindung bleibt', alive2)
    c.close()

def _host_ip():
    """[R2-15] eigene Adresse/Schnittstelle (vorher fest 192.0.2.2/eth0 der Arbeitsumgebung)."""
    r = subprocess.run(['ip', '-4', '-o', 'route', 'get', '192.0.2.1'], capture_output=True, text=True).stdout.split()
    return (r[r.index('src') + 1] if 'src' in r else None), (r[r.index('dev') + 1] if 'dev' in r else None)

def t_p2p():
    import random
    HOST, DEV = _host_ip()
    FOREIGN = '192.0.2.%d' % random.randint(50, 200)
    if not HOST or os.system('ip addr add %s/32 dev %s 2>/dev/null' % (FOREIGN, DEV)) != 0:
        say('p2p: SKIP (fremde Adresse nicht einrichtbar, braucht root fuer "ip addr add")'); return
    P2P1 = 12011 + m2t.OFF
    p = logpos('channel1/core1')
    s = socket.create_connection((HOST, P2P1), timeout=5, source_address=(FOREIGN, 0))
    check('p2p: Verbindung von fremder Adresse (192.0.2.50) zum P2P-Port abgewiesen', raw_closed(s, 1.5)); s.close()
    s = socket.create_connection((HOST, P2P1), timeout=5, source_address=(FOREIGN, 0)); raw_closed(s, 0.5); s.close()
    new = [l for l in logsince('channel1/core1', p) if 'P2P connection' in l]
    check('p2p: einmal protokolliert (2 Versuche)', len(new) == 1, new[:1])
    # client port from the same foreign address still works (only P2P is restricted)
    s = socket.create_connection((HOST, CORE1), timeout=5, source_address=(FOREIGN, 0))
    check('p2p: Spielport von derselben Adresse weiter erreichbar', not raw_closed(s, 1.0)); s.close()
    os.system('ip addr del %s/32 dev %s 2>/dev/null' % (FOREIGN, DEV))
    sl = open('%s/channel1/core1/syslog.log' % RT, encoding='latin1').read()
    check('p2p: Kerne 2 und 3 sind mit Kern 1 verbunden', sl.count('P2P Connector opened') + sl.count('P2P Acceptor opened') >= 2)

def admin_line(src, lines, port=CORE1):
    s = socket.create_connection(('127.0.0.1', port), timeout=5, source_address=(src, 0))
    out = []
    data = b''
    for ln in lines:
        b = ln.encode() if isinstance(ln, str) else ln
        data += struct.pack('<HH', C('TEXT'), 4 + len(b)) + b
    s.sendall(data)
    s.settimeout(2.5); buf = b''
    try:
        while True:
            d = s.recv(65536)
            if not d: out.append('<closed>'); break
            buf += d
    except socket.timeout: pass
    s.close()
    # strip binary GC packets (phase/key challenge): text replies are lines without header
    txt = re.findall(rb'(YES|NO|UNKNOWN|OK|EVENT FLAG[^\n]*|[0-9]+ [0-9]+ [0-9]+ [0-9]+ [0-9]+|WEBADMIN[^\n]*)\n', buf)
    return [t.decode() for t in txt] + out

def t_admin():
    pw = m2t.admin_password()
    sp = logpos('channel1/core1', 'syslog.log')
    r = admin_line('127.0.0.2', ['IS_SERVER_UP\n'])
    check('admin: IS_SERVER_UP von beliebiger Adresse', r[:1] == ['YES'], r)
    r = admin_line('127.0.0.2', ['IS_SERVER_UP'])
    check('admin: Zeile ohne \\n wird innerhalb des Frames gelesen', r[:1] == ['YES'], r)
    r = admin_line('127.0.0.2', ['USER_COUNT\n', 'IS_SERVER_UP\n'])
    check('admin: USER_COUNT von fremder Adresse -> UNKNOWN, Rest ignoriert, getrennt', r == ['UNKNOWN', '<closed>'], r)
    r = admin_line('127.0.0.2', ['DELETE_AWARDID 1\n'])
    check('admin: DELETE_AWARDID von fremder Adresse abgelehnt', r[:1] == ['UNKNOWN'], r)
    r = admin_line('127.0.0.2', [pw + '\n', 'EVENT kitest_2d 1\n'])
    check('admin: richtiges Passwort von fremder Adresse -> kein Admin-Modus', r[:1] == ['UNKNOWN'] and len(r) <= 2, r)
    r = admin_line('127.0.0.1', ['USER_COUNT\n'])
    check('admin: USER_COUNT von ADMINPAGE_IP', len(r) >= 1 and re.match(r'\d+ \d+ \d+ \d+ \d+', r[0]) is not None, r)
    r = admin_line('127.0.0.1', ['falsches-passwort\n', 'EVENT kitest_2d 1\n'])
    check('admin: falsches Passwort -> UNKNOWN, Folgebefehl ignoriert, getrennt', r == ['UNKNOWN', '<closed>'], r)
    r = admin_line('127.0.0.1', [pw + '\n', 'EVENT kitest_2d 1\n'])
    check('admin: richtiges Passwort von ADMINPAGE_IP -> Admin-Befehl ausgefuehrt', r[:2] == ['UNKNOWN', 'EVENT FLAG CHANGE kitest_2d'], r)
    r = admin_line('127.0.0.1', [pw + '\n', 'EVENT kitest_2d 0\n'])
    logs = ''.join(open('%s/%s/%s' % (RT, d, f), encoding='latin1').read() for d in ('auth', 'channel1/core1', 'channel1/core2', 'channel1/core3') for f in ('syslog.log', 'syserr.log'))
    check('admin: Passwort steht in keinem Log', pw not in logs)
    new = logsince('channel1/core1', sp, 'syslog.log')
    check('admin: SOCKET_CMD-Zeilen ohne Klartext unbekannter Zeilen', any('CMD(<not logged>)' in l for l in new))

def t_answer():
    from qlib import S, errpos, errlog
    s = S(0)
    s.cmd('/ipurge', 1.5); s.items.clear()
    s.cmd('/set_state new_quest_lv75 usingbook', 1.0)
    p = errpos()
    t = s.use(30182)
    ok_dialog = t is not None and '[QUESTION' in t
    t2 = s.answer(5)          # 6th option of 5 -> manipulated
    time.sleep(1.2); new = [l for l in errlog(start=p) if 'pid_init' not in l]
    lua = [l for l in new if 'LUA' in l.upper() or 'attempt to' in l]
    check('answer: Auswahldialog (5 Optionen) geoeffnet', ok_dialog)
    check('answer: Antwort 6 von 5 -> kein Lua-Fehler', not lua, lua[:2])
    check('answer: Antwort auf letzte Option abgebildet (Dialog _160_5)', t2 is not None and len(t2) > 0, (t2 or '')[:80])
    check('answer: genau 1 Protokollzeile', len([l for l in new if 'out of range' in l]) == 1, new[:2])
    p = errpos(); t = s.use(30182); t3 = s.answer(200)
    time.sleep(1.2); new = [l for l in errlog(start=p) if 'pid_init' not in l]
    check('answer: Antwort 200 -> kein Lua-Fehler', not [l for l in new if 'LUA' in l.upper()], new[:2])
    p = errpos(); t = s.use(30182); t4 = s.answer(1)
    time.sleep(1.2); new = [l for l in errlog(start=p) if 'pid_init' not in l]
    check('answer: regulaere Antwort 2 unveraendert, ohne Log', t4 is not None and not new, new[:2])
    s.cmd('/set_state new_quest_lv75 start', 1.0)
    s.close()

def t_loginspam():
    p = logpos('auth')
    fails = 0; blocked = None
    for i in range(14):
        a = conn(AUTH, '127.0.0.7'); a.handshake()
        a.send(C('LOGIN3'), m.cstr(acc[0], 31) + m.cstr('falsch%d' % i, 17))
        h, pk, _ = a.wait({G('AUTH_SUCCESS'), G('LOGIN_FAILURE')}); a.close()
        st = pk[4:].split(b'\0')[0].decode()
        if st == 'BLOCK' and blocked is None: blocked = i
        fails += 1
    check('loginspam: nach 10 Fehlversuchen von 127.0.0.7 -> BLOCK', blocked == 10, '(BLOCK ab Versuch %s)' % blocked)
    a = conn(AUTH, '127.0.0.7'); a.handshake()
    a.send(C('LOGIN3'), m.cstr(acc[0], 31) + m.cstr(acc[1], 17))
    h, pk, _ = a.wait({G('AUTH_SUCCESS'), G('LOGIN_FAILURE')}); a.close()
    check('loginspam: auch richtiges Passwort waehrend der Sperre -> BLOCK', h == G('LOGIN_FAILURE'))
    check('loginspam: andere IP (127.0.0.8) meldet sich normal an', session_ok('127.0.0.8'))
    new = [l for l in logsince('auth', p) if 'NETGUARD' in l]
    check('loginspam: 1 syserr-Zeile fuer die Sperre', len(new) == 1, new[:1])
    # pipelined logins in one connection -> one DB query
    sp = logpos('auth', 'syslog.log')
    a = conn(AUTH, '127.0.0.9'); a.handshake()
    pkt = struct.pack('<HH', C('LOGIN3'), 4 + 48) + m.cstr(acc[0], 31) + m.cstr('x', 17)
    a.send_raw(pkt * 50)
    try: a.wait({G('LOGIN_FAILURE')}, 5)
    except Exception: pass
    a.close(); time.sleep(0.5)
    q = [l for l in logsince('auth', sp, 'syslog.log') if 'InputAuth::Login : key' in l]
    ign = [l for l in logsince('auth', sp, 'syslog.log') if 'one is pending' in l]
    check('loginspam: 50 LOGIN3 in einem Schub -> 1 DB-Abfrage', len(q) == 1, '(%d Abfragen, %d ignoriert)' % (len(q), len(ign)))

def t_login2spam():
    sp = logpos('channel1/core1', 'syslog.log')
    c = conn(CORE1, '127.0.0.10'); c.handshake()
    pkt = struct.pack('<HH', C('LOGIN2'), 4 + 35) + m.cstr(acc[0], 31) + struct.pack('<I', 12345)
    c.send_raw(pkt * 50)
    try: c.wait({G('LOGIN_FAILURE')}, 5)
    except Exception: pass
    c.close(); time.sleep(0.5)
    q = [l for l in logsince('channel1/core1', sp, 'syslog.log') if 'LOGIN_BY_KEY: ' in l and ' key ' in l]
    check('login2spam: 50 LOGIN2 in einem Schub -> 1 DB-Anfrage', len(q) == 1, '(%d)' % len(q))
    blocked = None
    for i in range(12):
        c = conn(CORE1, '127.0.0.10'); c.handshake()
        c.send(C('LOGIN2'), m.cstr(acc[0], 31) + struct.pack('<I', 1000 + i))
        h, pk, _ = c.wait({G('LOGIN_FAILURE'), G('LOGIN_SUCCESS4')}); c.close()
        if pk[4:].split(b'\0')[0] == b'BLOCK' and blocked is None: blocked = i
    check('login2spam: falsche Login-Keys -> BLOCK nach 10 Fehlern', blocked is not None and blocked <= 9, '(ab Versuch %s)' % blocked)
    check('login2spam: andere IP spielt normal', session_ok('127.0.0.11'))

TESTS = dict(connflood=t_connflood, maxip=t_maxip, handshake=t_handshake, incomplete=t_incomplete, preauth=t_preauth,
             padding=t_padding, pktflood=t_pktflood, byteflood=t_byteflood, burst=t_burst, p2p=t_p2p, admin=t_admin,
             answer=t_answer, loginspam=t_loginspam, login2spam=t_login2spam)
if __name__ == '__main__':
    names = sys.argv[1:] or ['all']
    if names == ['all']: names = list(TESTS)
    for n in names:
        say('--- ' + n)
        try: TESTS[n]()
        except Exception as e: check(n + ': Ausnahme', False, repr(e))
    bad = [n for n, ok in results if not ok]
    say('ERGEBNIS: %d/%d OK%s' % (len(results) - len(bad), len(results), '' if not bad else ' – Fehler: ' + '; '.join(bad)))
