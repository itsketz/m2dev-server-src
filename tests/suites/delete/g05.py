#!/usr/bin/env python3
"""[G-05] Loeschcode: Sperre nach 5 Fehlversuchen je Konto, richtiger Code vorher gueltig, Code nicht im syslog.
Konto acc[2] (id 4), Wegwerf-Charakter auf Platz 2. Phase 'cleanup' loescht ihn nach Server-Neustart."""
import sys, time, struct
import m2t
from gcommon import *
assert m2t.account_id(0) == 3 and m2t.account_id(1) == 4, "Testkonten-IDs passen nicht (tests/harness/setup_db.py)"
CODE = m2t.delete_code(1)   # id 4; nie ausgeben ([G-11] Teil 3: in der DB steht nur der Hash)
WRONG = ['1234567', '7654321', '1111111', '2222222', '3333333', '4444444', '5555555', '6666666', '0000001']
WRONG = [w for w in WRONG if w != CODE]
SLOT = 2
def select_phase():
    k = auth(acc[2], acc[3]); c, p = login2(acc[2], k, m2t.CORE1); return c
def create(c, name):
    c.send(C('CHARACTER_CREATE'), bytes([SLOT]) + m.cstr(name, 65) + struct.pack('<HBBBBB', 0, 0, 0, 0, 0, 0))
    h, p, _ = c.wait({G('PLAYER_CREATE_FAILURE'), G('PLAYER_CREATE_SUCCESS')}); return h == G('PLAYER_CREATE_SUCCESS')
def delete(c, code, wait=5):
    c.send(C('CHARACTER_DELETE'), bytes([SLOT]) + m.cstr(code, 8))
    pk, closed = collect(c, wait, lambda h, p: h in (G('PLAYER_DELETE_SUCCESS'), G('PLAYER_DELETE_WRONG_SOCIAL_ID')))
    hs = [h for h, p in pk]
    return ('ok' if G('PLAYER_DELETE_SUCCESS') in hs else 'wrong' if G('PLAYER_DELETE_WRONG_SOCIAL_ID') in hs else 'none'), closed
def tries():
    time.sleep(2); return syslog('db').count('PLAYER_DELETE TRY') + syslog('db').count('PLAYER_DELETE FAILED')

if sys.argv[1:] == ['cleanup']:
    c = select_phase(); r, _ = delete(c, CODE); print('cleanup:', r); c.close()
    print('player_deleted Zeilen:', sql('SELECT COUNT(*) FROM player.player_deleted')); sql('DROP TABLE player.player_deleted'); sys.exit(0)

# Test-DB: player_deleted fehlt seit [1e-01] (Befund, nicht Teil von G-05) -> nur fuer den Test anlegen
sql('CREATE TABLE IF NOT EXISTS player.player_deleted LIKE player.player')
c = select_phase()
check('Wegwerf-Charakter KiDelA angelegt', create(c, 'KiDelA'), '')
for i in range(3):
    time.sleep(1.1); r, closed = delete(c, WRONG[i])
    check('falscher Code %d -> abgelehnt, verbunden' % (i + 1), r == 'wrong' and not closed, (r, closed))
time.sleep(1.1); n = tries(); r1, _ = delete(c, WRONG[3], 0.5); r2, _ = delete(c, WRONG[4], 2)
check('falscher Code 4 + zweite Anfrage innerhalb 1 s -> beide abgelehnt, nur 1 DB-Abfrage', r1 == 'wrong' and r2 == 'wrong' and tries() - n == 1, (r1, r2, tries() - n))
time.sleep(1.1); r, closed = delete(c, CODE)
check('richtiger Code nach 4 Fehlern (vor der Sperre) -> geloescht', r == 'ok' and not closed, (r, closed))
time.sleep(31)   # db: hoechstens ein neuer Charakter je 30 s und Konto
check('Wegwerf-Charakter KiDelB angelegt', create(c, 'KiDelB'), '')
for i in range(5):
    time.sleep(1.1); r, closed = delete(c, WRONG[i], 5 if i < 4 else 6)
    if i < 4: check('KiDelB falscher Code %d -> abgelehnt (Zaehler nach Erfolg zurueckgesetzt)' % (i + 1), r == 'wrong' and not closed, (r, closed))
if not closed: _, closed = collect(c, 5)
check('5. falscher Code -> abgelehnt und Verbindung getrennt', r == 'wrong' and closed, (r, closed))
check('syserr core1: NETGUARD account 4 ... locked', 'account 4: character delete code locked for 600 s after 5 wrong entries' in syserr(), '')
check('hack_log: DELETE_CODE_LOCK', sql("SELECT COUNT(*) FROM log.hack_log WHERE why='DELETE_CODE_LOCK' AND time > NOW() - INTERVAL 2 MINUTE") != '0', '')
time.sleep(1)
c = select_phase(); n = tries(); r, closed = delete(c, CODE)
check('nach Neuverbindung gesperrt: richtiger Code -> abgelehnt, keine DB-Abfrage', r == 'wrong' and tries() - n == 0, (r, tries() - n))
check('syslog core1: "locked for ... (wrong delete codes)"', 'locked for' in syslog() and '(wrong delete codes)' in syslog(), '')
c.close()
logs = syslog() + syslog('db') + syslog('channel1/core2') + syslog('auth')
check('kein eingegebener/gespeicherter Loeschcode im syslog (core1, core2, db, auth)', not any(w in logs for w in WRONG[:5] + [CODE]) and 'social_id' not in logs, '')
summary()
