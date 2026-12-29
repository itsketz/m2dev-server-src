#!/usr/bin/env python3
"""[R2-02]/[G-11] Zweitgeheimnisse: Sperre ueber alle Kerne (db zaehlt), Lager-Passwort gehasht.

Konto acc 0 (kitest, KiTest, GM, Kern 1 <-> Kern 2 per /warp): Klartext-Altbestand -> Hash beim ersten
richtigen Eingeben, exakter Vergleich beim Aendern, Aendern -> Hash, Mall und Lager (NPC) mit demselben
Passwort, 4 Fehler auf Kern 1 + 1 auf Kern 2 -> Sperre, gesperrt auf beiden Kernen.
Konto acc 1 (kitest2, KiEmp2): leeres Passwort (= 000000) bleibt leer, Aendern -> Hash; Loeschcode:
4 Fehler auf Kern 1, der 5. auf Kern 2 sperrt, Kern 1 danach gesperrt (db), Ablauf nach der Sperrzeit.
Danach db-Neustart (ganzer Server): laufende Sperre bleibt, Hash prueft weiter, kein Klartext in DB/Logs.
Gruppe 'secret' setzt SAFEBOX_PASSWORD_BLOCK_TIME 300, _CHANGE_INTERVAL 2, DELETE_CODE_BLOCK_TIME 30.
Passwoerter/Codes/Hashes werden nie ausgegeben."""
import os, re, socket, struct, subprocess, sys, time
import m2t
import f03lib
from gcommon import check, summary, auth, login2, collect, G, C, m, acc

H = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), 'harness')
A0, A1 = m2t.account_id(0), m2t.account_id(1)
LEGACY, NEW0, EMPTYNEW = 'Ab12cd', 'Zz9876', 'Pp4321'
WRONGS = ['Bad001', 'Bad002', 'Bad003', 'Bad004', 'Bad005', 'Bad006']
CODE1 = m2t.delete_code(1)
WRONG_CODES = [w for w in ['1234567', '7654321', '1111111', '2222222', '3333333', '4444444', '5555555'] if w != CODE1]
LOCK_TEXT = 'Too many wrong passwords'


def sql(q): return m2t.sql(q)
def pw_col(aid): return sql('SELECT password FROM safebox WHERE account_id=%d' % aid)   # nur vergleichen, nie ausgeben
def is_hash(v): return len(v) == 110 and v.startswith('sb1$')
def log(proc, name='syslog.log'): return open(m2t.logfile(proc, name), errors='replace').read()


def session(idx, port):
    for i in range(15):   # Abmeldung der vorigen Sitzung laeuft ueber die db ("ALREADY")
        try:
            s = f03lib.S(idx, port)
            if s.vid: return s
        except Exception as e:   # noqa: BLE001 - neu versuchen
            err = e
        time.sleep(1.0)
    raise RuntimeError('Sitzung %d auf Port %d: %s' % (idx, port, err))


def since(s, n): return [h for h, p in s.allpk[n:]]
def chats(s, n0): return ' | '.join(s.chats[n0:])


def mall(s, pw, wait=2.0):
    """('open'|'wrong'|'none', Chat seitdem)"""
    n, c0 = len(s.allpk), len(s.chats)
    s.cmd('/mall_password %s' % pw, wait)
    hs = since(s, n)
    r = 'open' if G('MALL_OPEN') in hs else 'wrong' if G('SAFEBOX_WRONG_PASSWORD') in hs else 'none'
    if r == 'open': s.cmd('/mall_close', 0.5)
    return r, chats(s, c0)


def change(s, old, new, wait=2.0):
    c0 = len(s.chats); s.cmd('/safebox_change_password %s %s' % (old, new), wait); return chats(s, c0)


def warp(s, idx, tx, ty, port):
    n = len(s.allpk); s.cmd('/warp %d %d' % (tx, ty), 4.0)
    ok = G('WARP') in since(s, n)
    s.close(); time.sleep(1.5)
    return ok, session(idx, port)


# ---------------------------------------------------------------- Konto 0: Hash, Altbestand, Mall/Lager
sql('DELETE FROM secret_lock')
sql("REPLACE INTO safebox (account_id, size, password, gold) VALUES (%d, 1, '%s', 0)" % (A0, LEGACY))
s = session(0, m2t.CORE1); s.pump(1)
db0 = len(log('db'))
r, _ = mall(s, LEGACY)
check('Altbestand Klartext: Mall mit richtigem Passwort offen', r == 'open', r)
time.sleep(1)
h1 = pw_col(A0)
check('Altbestand nach dem Oeffnen als Hash gespeichert (sb1$, 110 Zeichen, kein Klartext)', is_hash(h1), len(h1))
check('db syslog: "safebox password converted to a hash"', 'account %d: safebox password converted to a hash' % A0 in log('db')[db0:], '')

change(s, LEGACY.swapcase(), 'Xy3456')
check('Aendern mit anderer Gross-/Kleinschreibung -> abgelehnt (jetzt exakt)', pw_col(A0) == h1, '')
time.sleep(2.5)
change(s, LEGACY, NEW0)
h2 = pw_col(A0)
check('Aendern mit richtigem alten Passwort -> neuer Hash (neues Salz)', is_hash(h2) and h2 != h1, '')
time.sleep(8.5)   # Mall: hoechstens alle 10 s
r, _ = mall(s, LEGACY)
check('Mall mit altem Passwort -> falsch', r == 'wrong', r)
time.sleep(10.5)
r, _ = mall(s, NEW0)
check('Mall mit neuem Passwort (gleiches Passwort wie Lager) -> offen', r == 'open', r)
n = len(s.allpk)
opened = s.open_safebox(NEW0)
check('Lager (NPC) mit neuem Passwort -> offen', opened and G('SAFEBOX_SIZE') in since(s, n) and G('SAFEBOX_WRONG_PASSWORD') not in since(s, n),
      (opened, G('SAFEBOX_SIZE') in since(s, n)))
s.close_safebox()

# ---------------------------------------------------------------- Konto 0: Sperre ueber Kern 1 + Kern 2
for i in range(4):
    time.sleep(2.5)
    t = change(s, WRONGS[i], 'Xx1111')
    check('Kern 1: falsches Passwort %d -> abgelehnt, keine Sperre' % (i + 1), LOCK_TEXT not in t and pw_col(A0) == h2, t[-120:])
ok, s = warp(s, 0, 557, 1579, m2t.CORE2)
check('Warp nach Kern 2 (Karte 21)', ok, '')
c0 = len(s.chats); t = change(s, WRONGS[4], 'Xx1111', 3.0)
check('Kern 2: 5. falsches Passwort (4 davon auf Kern 1) -> Sperre beginnt', LOCK_TEXT in t, t[-160:])
check('syserr Kern 2: NETGUARD account %d: safebox password locked for 300 s after 5 wrong entries' % A0,
      'account %d: safebox password locked for 300 s after 5 wrong entries' % A0 in log('channel1/core2', 'syserr.log'), '')
check('syserr db: SECRETGUARD ... (all cores)',
      'SECRETGUARD: account %d: safebox password locked for 300 s after 5 wrong entries (all cores)' % A0 in log('db', 'syserr.log'), '')
check('hack_log: SAFEBOX_PASSWORD_LOCK', sql("SELECT COUNT(*) FROM log.hack_log WHERE why='SAFEBOX_PASSWORD_LOCK' AND time > NOW() - INTERVAL 5 MINUTE") != '0', '')
time.sleep(1)
r, t = mall(s, NEW0)
check('Kern 2 gesperrt: richtiges Passwort -> nicht offen, Sperrmeldung', r != 'open' and LOCK_TEXT in t, (r, t[-120:]))
check('secret_lock: Zeile fuer Konto %d / Lager-Passwort' % A0, sql('SELECT COUNT(*) FROM secret_lock WHERE account_id=%d AND secret=0 AND locked_until > NOW()' % A0) == '1', '')
ok, s = warp(s, 0, 4693, 9642, m2t.CORE1)
check('Warp zurueck nach Kern 1', ok, '')
r, t = mall(s, NEW0)
check('Kern 1 (kannte die Sperre nicht): richtiges Passwort -> von db abgelehnt, Sperrmeldung', r != 'open' and LOCK_TEXT in t, (r, t[-120:]))
s.close(); time.sleep(1.5)

# ---------------------------------------------------------------- Konto 1: leeres Passwort, Mall, Aendern
sql("REPLACE INTO safebox (account_id, size, password, gold) VALUES (%d, 1, '', 0)" % A1)
s1 = session(1, m2t.CORE1); s1.pump(1)
r, _ = mall(s1, '000000')
check('leeres Passwort: Mall mit 000000 -> offen', r == 'open', r)
check('leeres Passwort bleibt leer (kein Hash fuer "kein Passwort")', pw_col(A1) == '', '')
change(s1, '000000', EMPTYNEW)
h4 = pw_col(A1)
check('Aendern 000000 -> neues Passwort als Hash', is_hash(h4), '')
time.sleep(9)
r, _ = mall(s1, EMPTYNEW)
check('Mall mit neuem Passwort -> offen', r == 'open', r)
s1.close(); time.sleep(2)

# ---------------------------------------------------------------- Konto 1: Loeschcode ueber Kern 1 + Kern 2
def select_phase(port):
    k = auth(acc[2], acc[3])
    for i in range(15):
        try: c, p = login2(acc[2], k, port); return c
        except RuntimeError: time.sleep(1)
    raise RuntimeError('login2')
def delete(c, code, wait=5):
    c.send(C('CHARACTER_DELETE'), bytes([0]) + m.cstr(code, 8))   # Platz 0 = KiEmp2, nur falsche Codes
    pk, closed = collect(c, wait, lambda h, p: h in (G('PLAYER_DELETE_SUCCESS'), G('PLAYER_DELETE_WRONG_SOCIAL_ID')))
    hs = [h for h, p in pk]
    return ('ok' if G('PLAYER_DELETE_SUCCESS') in hs else 'wrong' if G('PLAYER_DELETE_WRONG_SOCIAL_ID') in hs else 'none'), closed
def db_failed(): time.sleep(1); return log('db').count('PLAYER_DELETE FAILED')

c = select_phase(m2t.CORE1)
for i in range(4):
    time.sleep(1.1); r, closed = delete(c, WRONG_CODES[i])
    check('Kern 1: falscher Loeschcode %d -> abgelehnt, verbunden' % (i + 1), r == 'wrong' and not closed, (r, closed))
c.close(); time.sleep(1)
c = select_phase(m2t.CORE2)
r, closed = delete(c, WRONG_CODES[4], 6)
if not closed: _, closed = collect(c, 5)
t_lock = time.time()
check('Kern 2: 5. falscher Code (4 auf Kern 1) -> abgelehnt und getrennt (Sperre)', r == 'wrong' and closed, (r, closed))
check('syserr Kern 2: account %d: character delete code locked for 30 s after 5 wrong entries' % A1,
      'account %d: character delete code locked for 30 s after 5 wrong entries' % A1 in log('channel1/core2', 'syserr.log'), '')
check('hack_log: DELETE_CODE_LOCK', sql("SELECT COUNT(*) FROM log.hack_log WHERE why='DELETE_CODE_LOCK' AND time > NOW() - INTERVAL 2 MINUTE") != '0', '')
time.sleep(1)
c = select_phase(m2t.CORE1); n = db_failed()
r, closed = delete(c, WRONG_CODES[5])
check('Kern 1 danach: Code von db ungeprueft abgelehnt (gesperrt)', r == 'wrong' and db_failed() == n and 'PLAYER_DELETE REFUSED: account %d locked' % A1 in log('db'),
      (r, db_failed() - n))
time.sleep(max(0, t_lock + 32 - time.time()))
n = db_failed(); r, closed = delete(c, WRONG_CODES[0])
check('nach 30 s Sperrzeit: Code wird wieder geprueft (falsch, keine neue Sperre)', r == 'wrong' and not closed and db_failed() == n + 1, (r, closed, db_failed() - n))
c.close()

# ---------------------------------------------------------------- kein Klartext (vor dem Neustart: Logs werden beim Start geleert)
procs = ('db', 'auth', 'channel1/core1', 'channel1/core2')
secrets_used = [LEGACY, NEW0, EMPTYNEW, m2t.secrets().get('safebox_pepper') or 'x' * 64]
def leaks():
    out = []
    for p in procs:
        for f in ('syslog.log', 'syserr.log'):
            txt = log(p, f)
            out += ['%s/%s' % (p, f) for v in secrets_used if v in txt]
    return out
check('Logs (db, Auth, Kern 1/2) ohne Lager-Passwoerter und ohne Pepper', not leaks(), leaks())
check('DB: kein Lager-Passwort mehr im Klartext (Laenge 1..6)', sql("SELECT COUNT(*) FROM safebox WHERE password <> '' AND LENGTH(password) <= 6") == '0', '')
check('DB: Hashes enthalten den Klartext nicht', not any(v in pw_col(a) for a in (A0, A1) for v in secrets_used[:3]), '')

# ---------------------------------------------------------------- db-Neustart (ganzer Server)
# Ausgabe in eine Datei, nicht in eine Pipe: die gestarteten Server erben den Deskriptor (subprocess wuerde ewig warten)
with open(os.path.join(m2t.LOGS, 'secret_restart.log'), 'a') as rl:
    rc1 = subprocess.run([os.path.join(H, 'srv.sh'), 'stop'], stdin=subprocess.DEVNULL, stdout=rl, stderr=subprocess.STDOUT).returncode
    rc2 = subprocess.run([os.path.join(H, 'srv.sh'), 'start', '2'], stdin=subprocess.DEVNULL, stdout=rl, stderr=subprocess.STDOUT).returncode
check('Server neu gestartet (db, Auth, 2 Kerne)', rc1 == 0 and rc2 == 0, (rc1, rc2))
check('db syslog: 1 laufende Sperre aus secret_lock uebernommen', '1 running lock(s) restored' in log('db'), '')
s = session(0, m2t.CORE1); s.pump(1)
r, t = mall(s, NEW0)
check('nach db-Neustart: Konto %d weiter gesperrt (richtiges Passwort abgelehnt)' % A0, r != 'open' and LOCK_TEXT in t, (r, t[-120:]))
s.close(); time.sleep(1.5)
s1 = session(1, m2t.CORE1); s1.pump(1)
r, _ = mall(s1, EMPTYNEW)
check('nach db-Neustart: gespeicherter Hash prueft weiter (Mall offen)', r == 'open', r)
s1.close()
check('Logs nach dem Neustart ohne Lager-Passwoerter und ohne Pepper', not leaks(), leaks())
summary()
