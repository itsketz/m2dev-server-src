#!/usr/bin/env python3
"""[B4-09] Zeiten eines Gildenkriegs und Wetten im Fenster (Vorbereitung: guildwar/setup.py).
'/war' und Annahme -> Reservierung (30 s, conf/db.txt GUILD_WAR_RESERVE_SECONDS) -> Warten (5 s) -> Start.
Gewettet wird wie im Spiel beim Kampfbeobachter (NPC 11001, Quest guild_war_bet): einmal sofort, einmal kurz vor
Ende; nach Ablauf bietet der NPC den Krieg nicht mehr an.
[B4-10] Kampfleiter A spielt Englisch, B Deutsch ([F-04a]): die Menuepunkte des Wettdialogs enthalten keine
woertlichen Platzhalter; Kriegsliste und Betraege stehen wie erwartet da.
[B4-11] Gildenwahl: zwei verschiedene Gildennamen (Reihenfolge wie in der Kriegsliste) und "Abbrechen"; der Satz davor
nennt beide Gilden und das Handicap; Knopf 2 wettet auf Gilde 2, Knopf 1 auf Gilde 1, "Abbrechen" wettet nicht."""
import re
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

def menus(text):
    """Alle Menues der Dialogtexte -> Liste von Listen der Eintraege."""
    return [[part.partition(';')[2] for part in q.split('|')] for q in re.findall(r'\[QUESTION ([^\]]*)\]', text)]

def check_menus(name, dlg, war_word, cancel):
    """[B4-10] Wettdialog: Kriegsliste, Gildenwahl, Betraege ohne %d/%s und mit den erwarteten Texten."""
    m_ = menus(dlg)
    wars = [x for x in m_ if x and 'B402' in x[0] and len(x) == 2 and x[1].strip() == cancel]
    amounts = [x for x in m_ if any('Yang' in e for e in x)]
    rec(name + '1 keine woertlichen Platzhalter im Dialog', len(m_) >= 4 and not re.search(r'%[-+#0-9.]*[dsi]', dlg),
        repr((len(m_), re.findall(r'%[-+#0-9.]*[dsi]', dlg))))
    rec(name + '2 Kriegsliste "<Gilde> %s <Gilde>"' % war_word, len(wars) == 1
        and re.fullmatch(r'B402([AB]) %s B402(?!\1)[AB]' % war_word, wars[0][0].strip()) is not None, repr(wars))
    rec(name + '3 Betragsknoepfe', len(amounts) == 1 and [e.strip() for e in amounts[0]]
        == ['10000 Yang', '30000 Yang', '50000 Yang', '100000 Yang', cancel], repr(amounts))

def guild_menu(dlg):
    """Eintraege der Gildenwahl (beginnt mit einem Gildennamen, ohne Leerzeichen davor/danach im Namen)."""
    return [x for x in menus(dlg) if x and re.fullmatch(r'B402[AB]', x[0].strip())]

def check_guild_choice(name, dlg, sentence, cancel):
    """[B4-11] Gildenwahl und der Satz davor. Rueckgabe: Gildennamen der Knoepfe 1 und 2."""
    g_ = guild_menu(dlg)
    names = [e.strip() for e in g_[0]] if g_ else []
    ok = len(names) == 3 and sorted(names[:2]) == ['B402A', 'B402B'] and names[2] == cancel
    war = [x for x in menus(dlg) if x and len(x) == 2 and 'B402' in x[0]]
    rec(name + '4 Gildenwahl: zwei verschiedene Gilden + ' + cancel, ok
        and bool(war) and re.match(names[0] + r' \S+ ' + names[1], war[0][0]) is not None, repr((war, g_)))
    hc = m2t.sql('SELECT handicap FROM guild_war_reservation WHERE id=%s' % wid)
    plain = re.sub(r'\s+', ' ', dlg.replace('[ENTER]', ' '))
    want = sentence % (names[0], names[1], int(hc)) if ok else sentence
    rec(name + '5 Satz mit beiden Gilden und Handicap', ok and want in plain, repr((want, plain[-400:])))
    return names[:2]

def bet_row(guild_index):
    """(Gilde, Gold) der Wette auf die Gilde des Knopfs (A=101, B=102)."""
    return '%d\t10000' % {'B402A': A, 'B402B': B}[guild_index]

def bet(ch, npc, choice=0, entry='Guild war bet'):
    """Dialog beim Kampfbeobachter: ersten Krieg, Gildenknopf choice (0, 1; 2 = Abbrechen), ersten Betrag (10000).
    Rueckgabe: alle Dialogtexte."""
    seen = []
    t = ch.click(npc)
    for _ in range(12):
        if not t: break
        seen.append(t)
        # das Menue des NPC hat mehrere Quest-Eintraege, ihre Reihenfolge haengt von der Quest-Uebersetzung ab
        if '[QUESTION ' in t: t = ch.answer(choice if guild_menu(t) else (menu_index(t, entry) or 0))
        elif '[NEXT]' in t: t = ch.nxt()
        else: t = ch.script()
    return '\n'.join(seen)

a = W(0, lang='en'); a.pump(0.5)
b = W(1, lang='de'); b.pump(0.5)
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

SENT_EN = 'Guild %s has a decent chance to defeat guild %s by at least %d point(s).'
SENT_DE = 'Wie es scheint, besiegt die Gilde %s die Gilde %s mit mindestens %d Punkt(en) Vorsprung.'
dlg = bet(a, npc, 2)
check_guild_choice('C', dlg, SENT_EN, 'Cancel')
a.pump(1.0)
rec('B0 "Abbrechen" in der Gildenwahl: keine Wette, kein Gold, kein Betragsmenue', bets(wid) == '' and a.gold == gold_a
    and not any('Yang' in e for x in menus(dlg) for e in x), repr((bets(wid), a.gold, dlg[-300:])))
dlg = bet(a, npc, 1)
names = check_guild_choice('M', dlg, SENT_EN, 'Cancel')
rec('B1 Englisch, Knopf 2: Wette auf die zweite Gilde', len(names) == 2 and wait_for(lambda: bets(wid) == bet_row(names[1]), 5),
    repr((names, bets(wid), dlg[-300:])))
check_menus('M', dlg, 'against', 'Cancel')
while time.time() < t0 + 22: a.pump(0.5); b.pump(0.5)
dlg = bet(b, npc, 0, 'Gildenkrieg-Wette')
check_menus('D', dlg, 'gegen', 'Abbrechen')
names_d = check_guild_choice('D', dlg, SENT_DE, 'Abbrechen')
rec('B2 Deutsch, Knopf 1 gegen Ende des Fensters: Wette auf die erste Gilde', len(names_d) == 2 and names_d == names
    and wait_for(lambda: sorted(bets(wid).split('\n')) == sorted([bet_row(names[1]), bet_row(names[0])]), 3)
    and time.time() < t0 + 30, repr((names_d, bets(wid), round(time.time() - t0, 1), dlg[-300:])))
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
