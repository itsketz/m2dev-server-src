#!/usr/bin/env python3
"""[B4-09] Zeiten eines Gildenkriegs und Wetten im Fenster (Vorbereitung: guildwar/setup.py).
'/war' und Annahme -> Reservierung (30 s, conf/db.txt GUILD_WAR_RESERVE_SECONDS) -> Warten (5 s) -> Start.
Gewettet wird wie im Spiel beim Kampfbeobachter (NPC 11001, Quest guild_war_bet): einmal sofort, einmal kurz vor
Ende; nach Ablauf bietet der NPC den Krieg nicht mehr an."""
import time
import m2t
from wlib import *
from qlib import menu_index

A, B = 101, 102

def dblog():
    with open(m2t.logfile('db', 'syslog.log'), errors='replace') as f: return f.read()
def wait_for(cond, secs=10, step=0.2):
    end = time.time() + secs
    while time.time() < end:
        if cond(): return True
        time.sleep(step)
    return False
def res_row():
    return m2t.sql('SELECT id, started, bet_from, bet_to, UNIX_TIMESTAMP(time)-UNIX_TIMESTAMP(NOW()) '
                   'FROM guild_war_reservation WHERE guild1=%d AND guild2=%d ORDER BY id DESC LIMIT 1' % (A, B)).split('\t')
def bets(wid): return m2t.sql('SELECT guild, gold FROM guild_war_bet WHERE war_id=%s ORDER BY guild' % wid)

def bet(ch, npc):
    """Dialog beim Kampfbeobachter: ersten Krieg, erste Gilde, ersten Betrag (10000). Rueckgabe: alle Dialogtexte."""
    seen = []
    t = ch.click(npc)
    for _ in range(12):
        if not t: break
        seen.append(t)
        # das Menue des NPC hat mehrere Quest-Eintraege, ihre Reihenfolge haengt von der Quest-Uebersetzung ab
        if '[QUESTION ' in t: t = ch.answer(menu_index(t, 'Guild war bet') or 0)
        elif '[NEXT]' in t: t = ch.nxt()
        else: t = ch.script()
    return '\n'.join(seen)

a = W(0); a.pump(0.5)
b = W(1); b.pump(0.5)
a.cmd('/eventflag guild_war_test 1', 1.0)
a.cmd('/set KiTest gold %d' % (100000 - a.gold), 0.8)
a.pump(0.3); b.pump(0.3); gold_a, gold_b = a.gold, b.gold
npc = a.spawn(11001); a.pump(0.5); b.pump(1.0)

n = dblog().count('GuildWar: AddDeclare(')
a.cmd('/war B402B 1', 1.0); b.pump(0.5)
wait_for(lambda: dblog().count('GuildWar: AddDeclare(') > n, 5)
b.cmd('/war B402A 1', 0.1)
ok = wait_for(lambda: res_row()[0] != '', 5, 0.05)
t0 = time.time()
wid, started, _, _, left = res_row() if ok else ('0', '', '', '', '0')
rec('T1 Reservierung angelegt, Ablauf in der DB in 30 s', ok and started == '0' and 28 <= int(left) <= 30, repr(left))

dlg = bet(a, npc)
rec('B1 Wette sofort nach der Annahme', wait_for(lambda: bets(wid) == '%d\t10000' % A or bets(wid) == '%d\t10000' % B, 5),
    repr((bets(wid), dlg[-300:])))
while time.time() < t0 + 22: a.pump(0.5); b.pump(0.5)
dlg = bet(b, npc)
rec('B2 zweite Wette gegen Ende des Fensters', wait_for(lambda: len(bets(wid).split('\n')) == 2, 3)
    and time.time() < t0 + 30, repr((bets(wid), round(time.time() - t0, 1), dlg[-300:])))
row = res_row()
rec('B3 Reservierung fuehrt beide Einsaetze, Gold abgezogen', int(row[2]) + int(row[3]) == 20000
    and (a.pump(0.3) or a.gold) == gold_a - 10000 and (b.pump(0.3) or b.gold) == gold_b - 10000,
    repr((row, gold_a, a.gold, gold_b, b.gold)))

ok = wait_for(lambda: res_row()[1] == '1', 20, 0.1)
t1 = time.time()
rec('T2 Reservierung dauert 30 s (+-2)', ok and 28 <= t1 - t0 <= 32, '%.1f s' % (t1 - t0))
a.pump(0.5); na = len(a.scripts)
dlg = bet(a, npc)
rec('B4 nach Ablauf bietet der NPC keinen Krieg mehr an', 'no guild war' in dlg and 'B402' not in dlg and len(a.scripts) > na
    and len(bets(wid).split('\n')) == 2, repr(dlg[-300:]))
ok = wait_for(lambda: 'GUILD sending start of wait start war %d %d' % (A, B) in dblog(), 10, 0.1)
t2 = time.time()
rec('T3 Warten dauert 5 s (+-2), dann Start', ok and 3 <= t2 - t1 <= 7, '%.1f s' % (t2 - t1))
na = len(a.chats); a.cmd('/gwlist', 1.0)
rec('R1 Krieg laeuft', any('B402A' in c and 'B402B' in c for c in a.chats[na:]), repr(a.chats[na:]))
rec('R2 db und Kern laufen', m2t.alive('db') and m2t.alive('channel1_core1'))
summary()
