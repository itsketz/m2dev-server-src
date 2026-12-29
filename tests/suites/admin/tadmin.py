#!/usr/bin/env python3
"""[2d-12] Admin-Port (Variante B) - Laufzeittests. [R2-15] im Repo; Ports +M2T_PORT_OFFSET, Passwort aus m2t.
Erwartet: Kerne/Auth mit ADMIN_PORT (13000 auth, 13011..13013 Kerne, jeweils + M2T_PORT_OFFSET) gestartet.
Usage: tadmin.py [adminport|gameport|limits|bind|all]"""
import sys, time, socket, struct, re, os, subprocess
import m2t
import t2d as T
C, G, m = T.C, T.G, T.m
CORE1, AUTH = m2t.CORE1, m2t.AUTH_PORT
ADM1, ADMAUTH = m2t.admin_port(1), m2t.ADMIN_AUTH
RT = m2t.CH
results = []

def say(s): print(s, flush=True)
def check(name, ok, detail=''):
    results.append((name, ok)); say('%-72s %s %s' % (name, 'OK' if ok else 'FEHLER', '' if ok else detail))

PW = m2t.admin_password()

def frame(line):
    b = line.encode() if isinstance(line, str) else line
    return struct.pack('<HH', C('TEXT'), 4 + len(b)) + b

def parse(buf):
    txt = re.findall(rb'(YES|NO|UNKNOWN|OK|EVENT FLAG[^\n]*|Sent to DB cache[^\n]*|P2P CONNECTION NUMBER[^\n]*|[0-9]+ [0-9]+ [0-9]+ [0-9]+ [0-9]+)\n', buf)
    return [t.decode() for t in txt]

def lines(port, lst, wait=2.5, src='127.0.0.1', host='127.0.0.1'):
    """Send all lines at once, collect text answers until EOF or `wait` seconds of silence."""
    s = socket.create_connection((host, port), timeout=5, source_address=(src, 0))
    s.sendall(b''.join(frame(l) for l in lst))
    s.settimeout(wait); buf = b''; closed = False
    try:
        while True:
            d = s.recv(65536)
            if not d: closed = True; break
            buf += d
    except socket.timeout: pass
    except OSError: closed = True
    s.close()
    return parse(buf) + (['<closed>'] if closed else [])

class Sess:
    """Interactive admin session (one line at a time)."""
    def __init__(self, port=ADM1):
        self.s = socket.create_connection(('127.0.0.1', port), timeout=5); self.buf = b''
    def ask(self, line, wait=1.5):
        self.s.sendall(frame(line)); self.s.settimeout(wait); end = time.time() + wait
        try:
            while time.time() < end:
                d = self.s.recv(65536)
                if not d: return parse(self.buf) + ['<closed>']
                self.buf += d
                if re.search(rb'\n$', self.buf) and parse(self.buf): break
        except socket.timeout: pass
        r = parse(self.buf); self.buf = b''; return r
    def closed(self, wait):
        self.s.settimeout(wait)
        try:
            while True:
                d = self.s.recv(65536)
                if not d: return True
        except socket.timeout: return False
        except OSError: return True
    def close(self): self.s.close()

def logtext(proc, f='syslog.log'):
    return open('%s/%s/%s' % (RT, proc, f), encoding='latin1').read()

# ------------------------------------------------------------------ tests
def t_adminport():
    r = lines(ADM1, ['IS_SERVER_UP\n'])
    check('Admin-Port: IS_SERVER_UP ohne Passwort -> YES', r[:1] == ['YES'], r)
    for cmd in ('USER_COUNT', 'DELETE_AWARDID 1', 'NOTICE kitest', 'CHECK_P2P_CONNECTIONS', 'PACKET_INFO'):
        r = lines(ADM1, [cmd + '\n', 'IS_SERVER_UP\n'])
        check('Admin-Port: %s ohne Passwort -> UNKNOWN, Rest ignoriert, getrennt' % cmd.split()[0], r == ['UNKNOWN', '<closed>'], r)
    r = lines(ADM1, ['falsches-passwort-2d12\n', 'USER_COUNT\n'])
    check('Admin-Port: falsches Passwort -> UNKNOWN + getrennt', r == ['UNKNOWN', '<closed>'], r)
    r = lines(ADM1, [PW + '\n', 'USER_COUNT\n'])
    check('Admin-Port: Passwort + USER_COUNT -> Zahlen', len(r) >= 2 and r[0] == 'UNKNOWN' and re.match(r'\d+ \d+ \d+ \d+ \d+$', r[1]) is not None, r)
    r = lines(ADM1, [PW + '\n', 'DELETE_AWARDID 999999\n'])
    check('Admin-Port: Passwort + DELETE_AWARDID -> an DB gesendet', len(r) >= 2 and r[1].startswith('Sent to DB cache'), r)
    r = lines(ADM1, [PW + '\n', 'CHECK_P2P_CONNECTIONS\n'])
    check('Admin-Port: Passwort + CHECK_P2P_CONNECTIONS', len(r) >= 2 and r[1].startswith('P2P CONNECTION NUMBER'), r)
    r = lines(ADM1, [PW + '\n', 'EVENT kitest_2d12 1\n', 'EVENT kitest_2d12 0\n'])
    check('Admin-Port: Passwort + EVENT', r[1:3] == ['EVENT FLAG CHANGE kitest_2d12'] * 2, r)
    r = lines(ADMAUTH, [PW + '\n', 'USER_COUNT\n'])
    check('Admin-Port Auth (%d): Passwort + USER_COUNT' % ADMAUTH, len(r) >= 2 and re.match(r'\d+ \d+ \d+ \d+ \d+$', r[1]) is not None, r)
    # NOTICE visible to a logged-in client
    key = T.auth(T.acc[0], T.acc[1]); c, vid, x, y = T.enter(T.acc[0], key, CORE1)
    msg = 'kitest-2d12-notice-%d' % int(time.time())
    r = lines(ADM1, [PW + '\n', 'NOTICE ' + msg + '\n'], wait=1.0)
    seen = False; end = time.time() + 4
    while time.time() < end and not seen:
        try:
            h, p = c.recv(max(0.05, end - time.time()))
            if h == G('CHAT') and msg.encode() in p: seen = True
        except (TimeoutError, socket.timeout): break
    check('Admin-Port: NOTICE mit Passwort beim eingeloggten Client sichtbar', seen, r)
    check('Spiellogin bei gesetztem ADMIN_PORT normal (Kanal 1 Kern 1)', not T.is_closed(c, 1.0))
    c.close()
    # long session (> HANDSHAKE_TIMEOUT 5 s)
    s = Sess()
    a = s.ask(PW + '\n'); time.sleep(7); b = s.ask('USER_COUNT\n')
    check('Admin-Port: Sitzung > 5 s (HANDSHAKE_TIMEOUT gilt nicht)', a == ['UNKNOWN'] and len(b) == 1 and re.match(r'\d+ \d+ \d+ \d+ \d+$', b[0]) is not None, (a, b))
    time.sleep(7); b2 = s.ask('IS_SERVER_UP\n')
    check('Admin-Port: Sitzung nach 14 s weiter offen, Zeilen setzen Leerlauf zurueck', b2 == ['YES'], b2)
    s.close()
    # binary packet on the admin port -> closed
    so = socket.create_connection(('127.0.0.1', ADM1), timeout=5)
    so.sendall(struct.pack('<HH', C('PONG'), 4));
    check('Admin-Port: Nicht-TEXT-Paket (PONG) -> getrennt', T.raw_closed(so, 3.0)); so.close()
    so = socket.create_connection(('127.0.0.1', ADM1), timeout=5)
    so.sendall(struct.pack('<HH', C('TEXT'), 3000) + b'x' * 2996)
    check('Admin-Port: TEXT-Frame > 1024 Bytes -> getrennt', T.raw_closed(so, 3.0)); so.close()
    logs = ''.join(open('%s/%s/%s' % (RT, d, f), encoding='latin1').read() for d in ('auth', 'channel1/core1', 'channel1/core2', 'channel1/core3') for f in ('syslog.log', 'syserr.log'))
    check('Passwort steht in keinem Log', PW not in logs)
    check('syslog: Admin-Port-Zeilen gekennzeichnet', '(admin port)' in logtext('channel1/core1'))

def t_gameport():
    r = lines(CORE1, ['IS_SERVER_UP\n'])
    check('Spielport (ADMIN_PORT gesetzt): IS_SERVER_UP -> YES', r[:1] == ['YES'], r)
    r = lines(AUTH, ['IS_SERVER_UP\n'])
    check('Auth-Port (ADMIN_PORT gesetzt): IS_SERVER_UP -> YES', r[:1] == ['YES'], r)
    for cmd in ('USER_COUNT', 'DELETE_AWARDID 1', 'CHECK_P2P_CONNECTIONS', 'PACKET_INFO'):
        r = lines(CORE1, [cmd + '\n', 'IS_SERVER_UP\n'])
        check('Spielport: %s von 127.0.0.1 -> UNKNOWN + getrennt' % cmd.split()[0], r == ['UNKNOWN', '<closed>'], r)
    r = lines(CORE1, [PW + '\n', 'EVENT kitest_2d12 1\n'])
    check('Spielport: richtiges Passwort -> kein Admin-Modus, getrennt', r == ['UNKNOWN', '<closed>'], r)
    r = lines(AUTH, [PW + '\n', 'USER_COUNT\n'])
    check('Auth-Port: richtiges Passwort -> kein Admin-Modus, getrennt', r == ['UNKNOWN', '<closed>'], r)
    sl = logtext('channel1/core1')
    check('syslog: Spielport-Zeilen "(game port, ADMIN_PORT set)"', '(game port, ADMIN_PORT set)' in sl)
    check('Spiellogin ueber Spielport weiter moeglich', T.session_ok(None))

def t_limits():
    # idle timeout (ADMIN_IDLE_TIMEOUT from runtime CONFIG, test value 12 s on core1)
    s = Sess(); t0 = time.time(); a = s.ask('IS_SERVER_UP\n')
    cl = s.closed(40); dt = time.time() - t0
    check('Admin-Port: Leerlauf-Zeitlimit trennt (Test: 12 s)', a == ['YES'] and cl and 11 <= dt <= 20, '%.1f s %r' % (dt, a))
    s.close()
    # max connections (test value 3 on core1)
    socks = [socket.create_connection(('127.0.0.1', ADM1), timeout=5) for _ in range(3)]
    time.sleep(0.5)
    extra = socket.create_connection(('127.0.0.1', ADM1), timeout=5)
    check('Admin-Port: 4. Verbindung bei ADMIN_MAX_CONNECTIONS 3 abgewiesen', T.raw_closed(extra, 2.0)); extra.close()
    for so in socks: so.close()
    time.sleep(1.5)
    r = lines(ADM1, ['IS_SERVER_UP\n'])
    check('Admin-Port: nach Schliessen wieder erreichbar', r[:1] == ['YES'], r)
    # connect rate (test value 20 per 10 s on core1): wait for a fresh window
    time.sleep(10.5)
    ok = 0; refused = 0
    for i in range(26):
        so = socket.create_connection(('127.0.0.1', ADM1), timeout=5)
        if T.raw_closed(so, 0.4): refused += 1
        else: ok += 1
        so.close(); time.sleep(0.05)
    check('Admin-Port: ADMIN_CONNECT_RATE_LIMIT 20/10 s greift', refused >= 5 and ok <= 21, 'ok %d refused %d' % (ok, refused))
    time.sleep(1.5); se = logtext('channel1/core1', 'syserr.log')
    check('syserr: ADMIN_MAX_CONNECTIONS und ADMIN_CONNECT_RATE_LIMIT protokolliert', 'ADMIN_MAX_CONNECTIONS' in se and 'ADMIN_CONNECT_RATE_LIMIT' in se)
    time.sleep(10.5)

def t_bind():
    out = subprocess.run(['ss', '-ltnp'], capture_output=True, text=True).stdout
    ports = {ADMAUTH} | {m2t.admin_port(n) for n in range(1, 4)}
    adm = [l for l in out.splitlines() if any(re.search(r':%d\b' % pt, l) for pt in ports)]
    say('   ss -ltnp (Admin-Ports):'); [say('     ' + l) for l in adm]
    check('ss: Admin-Ports nur auf 127.0.0.1', len(adm) >= 4 and all('127.0.0.1:' in l for l in adm), adm)
    ip = subprocess.run(['hostname', '-I'], capture_output=True, text=True).stdout.split()
    ip = [a for a in ip if not a.startswith('127.') and ':' not in a]
    if ip:
        try:
            so = socket.create_connection((ip[0], ADM1), timeout=3); so.close(); reach = True
        except OSError: reach = False
        check('Admin-Port ueber %s (Nicht-Loopback) nicht erreichbar' % ip[0], not reach)
        try:
            so = socket.create_connection((ip[0], CORE1), timeout=3); so.close(); reach = True
        except OSError: reach = False
        check('Spielport ueber %s weiter erreichbar (Gegenprobe)' % ip[0], reach)

TESTS = dict(adminport=t_adminport, gameport=t_gameport, limits=t_limits, bind=t_bind)
if __name__ == '__main__':
    names = sys.argv[1:] or ['all']
    if names == ['all']: names = ['bind', 'gameport', 'adminport', 'limits']
    elif names == ['rest']: names = ['adminport', 'limits']
    for n in names:
        say('== ' + n); TESTS[n]()
    bad = [n for n, ok in results if not ok]
    say('ERGEBNIS: %d/%d OK' % (len(results) - len(bad), len(results)))
    sys.exit(1 if bad else 0)
