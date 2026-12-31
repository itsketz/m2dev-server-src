#!/usr/bin/env python3
"""[B4-13] GM-Abfrage "register again" (guild_manage) ueber einen ANDEREN Spieler (Vorbereitung: guildwar/setup.py,
yang/setup.py). KiTest (GM) fragt nach KiEmp2 (gleicher Kern): vor 1 Tag ausgetreten bei 3 Tagen Wartezeit ->
Austrittszeitpunkt, Wartezeit und Restzeit statt "Immediate registration possible". Die Flags des Fragenden bleiben
unberuehrt und duerfen das Ergebnis nicht bestimmen."""
import re
import time
import m2t
from wlib import *
from qlib import menu_index

def plain(t):
    return re.sub(r'\s+', ' ', re.sub(r'\[(?!QUESTION)[^\]]*\]', ' ', t or ''))

def ask(a, npc, who, label='register again'):
    """GM-Menue -> Name eingeben -> alle Seiten (roh, mit [ENTER])."""
    t, seen = a.click(npc), []
    for _ in range(10):
        if not t: break
        seen.append(t)
        if '[INPUT]' in t: t = a.input(who)
        elif '[QUESTION ' in t:
            i = menu_index(t, label)
            if i is None: break
            t = a.answer(i)
        elif '[NEXT]' in t: t = a.nxt()
        else: break
    return '\n'.join(seen)

a = W(0, lang='en'); a.pump(0.5)
b = W(1, lang='de'); b.pump(0.5)
a.cmd('/eventflag guild_withdraw_delay 3', 0.8); a.cmd('/eventflag guild_disband_delay 7', 0.8)
npc = a.spawn(11000); a.pump(0.8)

now = int(time.time())
a.cmd('/setqf guild_manage.new_withdraw_time %d KiEmp2' % (now - 86400), 0.8)
raw = ask(a, npc, 'KiEmp2'); d = plain(raw)
rec('A Austritt vor 1 Tag: Zeitpunkt + 3 Tage', re.search(r'Time of leaving: \S.*?Waiting time: 3 day\(s\)', d) is not None, repr(d[-300:]))
m = re.search(r'Remaining time (\S+) hour\(s\)', d)
rec('A Restzeit: 48 ganze Stunden (aufgerundet)', m is not None and m.group(1) == '48', repr(m and m.group(1)))   # [B4-16]
rec('A Umbruch vor "Remaining time"', '[ENTER]Remaining time' in raw, repr(raw[-200:]))
rec('A nicht "Immediate registration possible"', 'Immediate registration possible' not in d)
rec('A keine Aufloesung genannt', 'Time of disbanding' not in d)

a.cmd('/setqf guild_manage.new_withdraw_time 0 KiEmp2', 0.8)
a.cmd('/setqf guild_manage.new_disband_time %d KiEmp2' % (now - 86400), 0.8)
d = plain(ask(a, npc, 'KiEmp2'))
rec('B Aufloesung vor 1 Tag: Zeitpunkt + 7 Tage', re.search(r'Time of disbanding: \S.*?Waiting time: 7 day\(s\)', d) is not None
    and 'Immediate registration possible' not in d and 'Time of leaving' not in d, repr(d[-300:]))

# Flags des Fragenden duerfen nicht zaehlen
a.cmd('/setqf guild_manage.new_disband_time 0 KiEmp2', 0.8)
a.cmd('/setqf guild_manage.new_withdraw_time %d KiTest' % now, 0.8)
d = plain(ask(a, npc, 'KiEmp2'))
rec('C Spieler ohne Flags: sofort moeglich', 'Immediate registration possible' in d and 'Time of' not in d, repr(d[-300:]))
d = plain(ask(a, npc, 'KiTest'))
rec('D Abfrage ueber sich selbst', re.search(r'Time of leaving: \S.*?Waiting time: 3 day\(s\)', d) is not None, repr(d[-300:]))
a.cmd('/setqf guild_manage.new_withdraw_time 0 KiTest', 0.8)

# [B4-16] deutscher GM: Restzeit ebenfalls ganze Stunden, auf eigener Zeile
a.cmd('/setqf guild_manage.new_withdraw_time %d KiEmp2' % (now - 86400 - 5400), 0.8)   # noch 46,5 h -> 47
logout(a); a = W(0, lang='de'); a.pump(1.0)
npc = a.spawn(11000); a.pump(0.8)
raw = ask(a, npc, 'KiEmp2', 'Wiedereinschreibung')
rec('E de Restzeit 47 ganze Stunden auf eigener Zeile',
    re.search(r'\[ENTER\]Verbleibende Zeit:\s+47 Stunden', raw) is not None, repr(raw[-200:]))
a.cmd('/setqf guild_manage.new_withdraw_time 0 KiEmp2', 0.8)
rec('R db und Kern laufen', m2t.alive('db') and m2t.alive('channel1_core1'))
summary()
