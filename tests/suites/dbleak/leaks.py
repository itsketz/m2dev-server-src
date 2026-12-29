#!/usr/bin/env python3
"""[R2-05]/[G-16a] Speicherwege der db, die LeakSanitizer beim Beenden pruefen soll (Konten acc[0..2]):
Item-Award laden -> in der Mall abholen -> DELETE_AWARDID (Admin-Port); ein Eintrag bleibt bis zum Beenden im Cache.
LOGIN_BY_KEY mit SQL-Fehler. Zuletzt: Kern endet (kill -9), waehrend SAFEBOX/MALL_LOAD und LOGIN_BY_KEY noch in
der db-Warteschlange stehen (Ergebnis ohne Peer). Die Leak-Pruefung selbst macht harness/check_san.py."""
import socket, struct, subprocess, os, time
import m2t, f03lib
from gcommon import C, G, m, acc, auth, check, collect, summary, syslog

def wait_log(text, secs=20):
    end = time.time() + secs
    while time.time() < end:
        if text in syslog('db'): return True
        time.sleep(0.5)
    return False

def admin(line):
    s = socket.create_connection(('127.0.0.1', m2t.admin_port(1)), timeout=5)
    for t in (m2t.admin_password(), line):
        b = (t + '\n').encode(); s.sendall(struct.pack('<HH', C('TEXT'), 4 + len(b)) + b)
    s.settimeout(3); buf = b''
    try:
        while b'Sent to DB cache' not in buf:
            d = s.recv(4096)
            if not d: break
            buf += d
    except socket.timeout: pass
    s.close()
    return b'Sent to DB cache' in buf

def award(mall):
    m2t.sql("INSERT INTO item_award (login,vnum,count,given_time,mall) VALUES ('%s',27001,1,NOW(),%d)" % (acc[0], mall))
    return int(m2t.sql('SELECT MAX(id) FROM item_award'))

# 1) Item-Award: claimed wird abgeholt, unclaimed (Lager statt Mall) nicht; beide werden geloescht, kept bleibt
claimed, unclaimed, kept = award(1), award(0), award(0)
check('db laedt 3 Item-Awards', wait_log('ITEM_AWARD: load id %d ' % kept))
s = f03lib.S(0)
s.cmd('/mall_password 000000', 3.0)
check('Mall: Award abgeholt', [v for v, n in s.mall.values()] == [27001]
      and m2t.sql('SELECT taken_time IS NOT NULL FROM item_award WHERE id=%d' % claimed) == '1', s.mall)
for aid in (claimed, unclaimed):
    check('DELETE_AWARDID %d -> aus dem Cache' % aid, admin('DELETE_AWARDID %d' % aid)
          and wait_log('erase ItemAward id: %d from cache' % aid))
    check('DELETE_AWARDID %d erneut -> unbekannt' % aid, admin('DELETE_AWARDID %d' % aid)
          and wait_log('could not find the id: %d' % aid))

def login_by_key(idx):
    """Verbindung zum Kern mit frischem Schluessel, LOGIN2 noch nicht gesendet."""
    login = acc[idx * 2]; key = auth(login, acc[idx * 2 + 1])
    c = m.Conn(m2t.CORE1); c.handshake()
    return c, m.cstr(login, 31) + struct.pack('<I', key)

# 2) LOGIN_BY_KEY: SQL-Fehler nach dem Anlegen von Kontodaten
c, p = login_by_key(2)
m2t.sql('RENAME TABLE player_index TO player_index_off')
try:
    c.send(C('LOGIN2'), p)
    h = c.wait({G('LOGIN_SUCCESS4'), G('LOGIN_FAILURE')})[0]
finally:
    m2t.sql('RENAME TABLE player_index_off TO player_index')
check('LOGIN_BY_KEY mit SQL-Fehler -> LOGIN_FAILURE', h == G('LOGIN_FAILURE'), h)
c.close()

# 3) Ergebnis ohne Peer: Tabellen sperren, Anfragen absetzen, Kern hart beenden, entsperren
c, p = login_by_key(1)
lock = subprocess.Popen(['mariadb', '--defaults-extra-file=' + os.path.join(m2t.SECRETS, 'admin.cnf'), '-N', '-n', 'player'],
                        stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
lock.stdin.write("LOCK TABLES safebox WRITE, player_index WRITE;\nSELECT 'locked';\n"); lock.stdin.flush()
check('Tabellen gesperrt', lock.stdout.readline().strip() == 'locked')
time.sleep(8)   # seit dem letzten /mall_password: Kern erlaubt eine Anfrage je 10 s
s.cmd('/safebox_close', 0.5); s.cmd('/mall_close', 0.5)
time.sleep(10)
s.cmd('/mall_password 000000', 0.5)
c.send(C('LOGIN2'), p)
time.sleep(1)
waiting = m2t.sql("SELECT COUNT(*) FROM information_schema.processlist WHERE state LIKE '%%lock%%' AND info LIKE '%%safebox%%'")
check('db-Abfrage wartet auf die Sperre', waiting == '1', waiting)
m2t.kill9('channel1_core1')
time.sleep(2)
lock.communicate('UNLOCK TABLES;\n', timeout=30)
time.sleep(3)
check('db laeuft weiter', m2t.alive('db', 'game_auth'))
summary()
