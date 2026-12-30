#!/usr/bin/env python3
"""[B4-08] Zwei gleichzeitig wartende Gildenkriege muessen beide starten (Vorbereitung: guildwar/setup_wait.py).
Vor dem Fix nutzte CGuildManager::Update nach m_pqWaitStart.pop() eine Referenz auf das entfernte Element: der zweite
Krieg startete doppelt, der erste nie."""
import time
import m2t
from wlib import *

def dblog():
    with open(m2t.logfile('db', 'syslog.log'), errors='replace') as f: return f.read()
def count(s): return dblog().count(s)
def wait_for(cond, secs=10, step=0.3):
    end = time.time() + secs
    while time.time() < end:
        if cond(): return True
        time.sleep(step)
    return False
def states():
    return m2t.sql('SELECT id, started, winner FROM guild_war_reservation WHERE id IN (911, 912) ORDER BY id')
PAIRS = ((101, 102), (103, 104))
START = 'GuildWar: GUILD sending start of wait start war %d %d'

rec('W1 beide Reservierungen beim db-Start geladen', count('BootReserveWar : step 1 id 911') == 1
    and count('BootReserveWar : step 1 id 912') == 1)
rec('W2 beide gleichzeitig wartend', wait_for(lambda: states() == '911\t1\t-1\n912\t1\t-1', 75, 0.2), repr(states()))
rec('W3 noch keiner gestartet', count('GUILD sending start of wait start war') == 0)
wait_for(lambda: count('GUILD sending start of wait start war') >= 2, 30)
time.sleep(2)
for n, (g1, g2) in enumerate(PAIRS):
    c = (count(START % (g1, g2)), count('GuildWar: StartWar(1,%d,%d)' % (g1, g2)))
    rec('W%d Krieg %d gegen %d genau einmal gestartet' % (4 + n, g1, g2), c == (1, 1), repr(c))
a = W(0); a.pump(0.5)
na = len(a.chats); a.cmd('/gwlist', 1.5)
rec('W6 Kern fuehrt den Krieg 101 gegen 102', any('B402A' in c and 'B402B' in c for c in a.chats[na:]), repr(a.chats[na:]))
rec('W7 db und Kern laufen', m2t.alive('db') and m2t.alive('channel1_core1'))
summary()
