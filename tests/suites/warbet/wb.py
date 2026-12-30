#!/usr/bin/env python3
"""[B4-06] Wett- und Kriegsgeld bei SQL-Fehlern (Vorbereitung: guildwar/setup.py, warbet/setup.py).
B: die db kann beim Start die Wetten der laufenden Reservierung 901 nicht lesen -> nicht abrechnen, melden; nach
   behobenem Fehler und db-Neustart wird die Wette erstattet.
K: Kriegsgeld eingezogen, INSERT der Reservierung schlaegt fehl -> beide Gilden erhalten es zurueck. Der Kern sendet
   heute Kriegspreis 0, deshalb schickt ein nachgebildeter Kern GD::GUILD_WAR (WAIT_START, Preis 1000) an die db."""
import os, re, socket, struct, subprocess, time
import m2t

GD_GUILD_WAR, WAIT_START = 0x9018, 4
SRV = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), 'harness', 'srv.sh')
res = []
def rec(n, ok, info=''):
    res.append((n, ok)); print('%-52s %s %s' % (n, 'PASS' if ok else 'FAIL', info), flush=True)
def logtext(name):
    with open(m2t.logfile('db', name), errors='replace') as f: return f.read()
def wait_for(cond, secs=10):
    end = time.time() + secs
    while time.time() < end:
        if cond(): return True
        time.sleep(0.5)
    return False
def winner(): return m2t.sql('SELECT winner FROM guild_war_reservation WHERE id=901')
def awards(): return m2t.sql("SELECT COUNT(*), IFNULL(SUM(socket0),0) FROM item_award WHERE login='b406bet'")
def gold(gid):
    """Gildenkasse laut letzter MoneyChange-Zeile der db (None = unveraendert)"""
    v = re.findall(r'GuildManager::MoneyChange %d (\d+)' % gid, logtext('syslog.log'))
    return int(v[-1]) if v else None

rec('B1 Lesefehler der Wetten gemeldet', 'cannot read bets of war 901' in logtext('syserr.log'))
rec('B2 Reservierung nicht abgerechnet (winner bleibt -1)', winner() == '-1', repr(winner()))
m2t.sql('RENAME TABLE guild_war_bet_b406 TO guild_war_bet')

m2t.sql('RENAME TABLE guild_war_reservation TO guild_war_reservation_b406')
try:
    s = socket.create_connection(('127.0.0.1', 15000 + m2t.OFF))
    body = struct.pack('<BBIIii', 1, WAIT_START, 101, 102, 1000, 0)
    s.sendall(struct.pack('<HII', GD_GUILD_WAR, 0, len(body)) + body)
    rec('K1 INSERT-Fehler gemeldet', wait_for(lambda: 'GuildWar: Cannot insert row' in logtext('syserr.log')))
    time.sleep(1)
    rec('K2 Kriegsgeld wurde eingezogen', re.search(r'MoneyChange 101 4000', logtext('syslog.log')) is not None
        and re.search(r'MoneyChange 102 4000', logtext('syslog.log')) is not None)
    rec('K3 Kriegsgeld an beide Gilden erstattet', (gold(101), gold(102)) == (5000, 5000), repr((gold(101), gold(102))))
    s.close()
finally:
    m2t.sql('RENAME TABLE guild_war_reservation_b406 TO guild_war_reservation')

# Ausgabe in eine Datei, nicht in eine Pipe: die gestarteten Server erben den Deskriptor
with open(os.path.join(m2t.LOGS, 'warbet_restart.log'), 'a') as rl:
    rc = [subprocess.run([SRV] + a, stdin=subprocess.DEVNULL, stdout=rl, stderr=subprocess.STDOUT).returncode
          for a in (['stop'], ['start', '1'])]
rec('R1 Server neu gestartet', rc == [0, 0], repr(rc))
rec('R2 Reservierung beim naechsten Start abgerechnet', wait_for(lambda: winner() == '0'), repr(winner()))
rec('R3 Wette genau einmal erstattet', wait_for(lambda: awards() == '1\t777'), repr(awards()))
print('--- %d Faelle, FAIL: %s' % (len(res), [n for n, ok in res if not ok]), flush=True)
