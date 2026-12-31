#!/usr/bin/env python3
"""[G-16] Charakter loeschen: Archiv player_deleted, falscher Code zaehlt, Archivfehler zaehlt nicht. Konto acc[0] (id 3), Platz 2."""
import sys, time, struct, os
import m2t
from gcommon import *
assert m2t.account_id(0) == 3 and m2t.account_id(1) == 4, "Testkonten-IDs passen nicht (tests/harness/setup_db.py)"
src = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'g05.py')).read()
exec(src[src.index('CODE = m2t.delete_code'):src.index("if sys.argv[1:] == ['cleanup']")])
CODE = m2t.delete_code(0)   # id 3; nie ausgeben ([G-11] Teil 3: in der DB steht nur der Hash)
WRONG = [w for w in ['1234567', '7654321', '1111111', '2222222', '3333333'] if w != CODE]
def select_phase():
    k = auth(acc[0], acc[1]); c, p = login2(acc[0], k, m2t.CORE1); return c
NAME = 'KiDel16'
def pid(): return sql("SELECT id FROM player.player WHERE name='%s'" % NAME)
def arch(cols, p): return sql('SELECT %s FROM player.player_deleted WHERE id=%s' % (cols, p))
def err(): return syserr('db').count('CANNOT INSERT TO player_deleted')
sql('TRUNCATE player.player_deleted')
c = select_phase()
check('Charakter angelegt', create(c, NAME))
p = pid()
for w, pos, q in (('INVENTORY', 0, 'item'),):
    sql("INSERT INTO player.item (id,owner_id,window,pos,count,vnum) VALUES (1999999901,%s,'INVENTORY',40,1,27001)" % p)
sql("INSERT INTO player.quest (dwPID,szName,szState,lValue) VALUES (%s,'g16test','x',1)" % p)
# Spiel betreten, Verbindung hart schliessen: Stand liegt nur im db-Cache
c.send(C('CHARACTER_SELECT'), bytes([SLOT])); c.wait({G('MAIN_CHARACTER')})
c.send(C('CLIENT_VERSION'), m.cstr('metin2client.exe', 33) + m.cstr('1215955205', 33)); c.send(C('ENTERGAME'))
collect(c, 3); c.close(); time.sleep(3)
before = sql('SELECT last_play FROM player.player WHERE id=%s' % p)
c = select_phase()

# 1) Archivfehler: richtiger Code, Tabelle fehlt -> abgelehnt, zaehlt nicht
sql('RENAME TABLE player.player_deleted TO player.player_deleted_off')
n = err(); res = []
for i in range(6):
    time.sleep(1.1); res.append(delete(c, CODE))
check('6x richtiger Code ohne Archivtabelle: Ablehnung, keine Trennung/Sperre', all(r == ('wrong', False) for r in res), res)
time.sleep(1)
check('syserr db: 6x CANNOT INSERT', err() - n == 6, err() - n)
check('Charakter, Platz, Item, Quest unveraendert', pid() == p and sql('SELECT pid3 FROM player.player_index WHERE id=3') == p
      and sql('SELECT COUNT(*) FROM player.item WHERE id=1999999901') == '1' and sql("SELECT COUNT(*) FROM player.quest WHERE dwPID=%s AND szName='g16test'" % p) == '1')
# 2) falscher Code zaehlt: 4 falsche Codes danach noch ohne Sperre (Archivfehler nicht mitgezaehlt)
res = []
for i in range(4):
    time.sleep(1.1); res.append(delete(c, WRONG[i]))
check('4x falscher Code nach 6 Archivfehlern: nicht gesperrt', all(r == ('wrong', False) for r in res), res)
sql('RENAME TABLE player.player_deleted_off TO player.player_deleted')
# 3) Erfolg; vorhandener Archiveintrag mit gleicher id blockiert nicht
sql("INSERT INTO player.player_deleted (id,name) VALUES (%s,'alt')" % p)
time.sleep(1.1); r, closed = delete(c, CODE)
check('richtiger Code (nach 4 falschen) -> geloescht', (r, closed) == ('ok', False), (r, closed))
time.sleep(2)
check('player: Zeile weg, Platz frei', pid() == '' and sql('SELECT pid3 FROM player.player_index WHERE id=3') == '0')
check('player_deleted: neue Zeile neben altem Eintrag', arch('COUNT(*)', p) == '2' and sql("SELECT COUNT(*) FROM player.player_deleted WHERE id=%s AND name='%s' AND account_id=3" % (p, NAME)) == '1')
a = sql("SELECT last_play, level, x>0, LENGTH(skill_level), LENGTH(quickslot) FROM player.player_deleted WHERE name='%s'" % NAME).split('\t')
check('Archiv enthaelt Cache-Stand (last_play neuer als Tabelle vor dem Loeschen)', a[0] > before and a[1] == '1' and a[2] == '1', (before, a))
check('Item und Quest-Flags geloescht (nicht archiviert)', sql('SELECT COUNT(*) FROM player.item WHERE owner_id=%s' % p) == '0' and sql('SELECT COUNT(*) FROM player.quest WHERE dwPID=%s' % p) == '0')
c.close()
sql('TRUNCATE player.player_deleted')
summary()
