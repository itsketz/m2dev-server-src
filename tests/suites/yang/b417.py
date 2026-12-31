#!/usr/bin/env python3
"""[B4-17] Loesch-Aufschub bei Schleifen ueber GetCharactersByRaceNum ausserhalb von CHARACTER_MANAGER::Update
(Vorbereitung: guildwar/setup.py, yang/setup.py). KiTest (GM) stellt zwei Santas auf und loescht sie mit
/xmas_santa 0: beide muessen erst NACH der Schleife geloescht werden (ein Sammel-Flush fuer 2 Figuren)."""
import os
import time
import m2t
from wlib import *

SANTA = 20031
SYSLOG = os.path.join(m2t.RT, 'channels', 'channel1', 'core1', 'syslog.log')

def lines():
    with open(SYSLOG, encoding='latin1') as fh: return fh.readlines()

def flushes(pos):
    time.sleep(1.2)
    return [int(l.split('FlushPendingDestroy size')[1].split()[0]) for l in lines()[pos:] if 'FlushPendingDestroy size' in l]

a = W(0, lang='en'); a.pump(0.5)
a.cmd('/xmas_santa 0', 2.0)          # Reste frueherer Suiten
pos = len(lines())
a.cmd('/mob %d 2' % SANTA, 2.0)
spawned = sum('RegisterRaceNumMap' in l and l.split()[-1] == str(SANTA) for l in lines()[pos:])
rec('A zwei Santas stehen', spawned == 2, str(spawned))
pos = len(lines())
a.cmd('/xmas_santa 0', 2.0)
got = flushes(pos)
rec('B Loeschen aufgeschoben: ein Flush fuer beide Santas', got == [2], repr(got))
pos = len(lines())
a.cmd('/xmas_santa 0', 2.0)          # leere Liste: nichts zu loeschen
got = flushes(pos)
rec('C zweiter Aufruf: nichts mehr zu loeschen', not got, repr(got))
# Aufschub wieder beendet: ein Santa wird sofort bzw. im naechsten Durchlauf geloescht, der Kern lebt
a.cmd('/mob %d' % SANTA, 1.0)
pos = len(lines())
a.cmd('/xmas_santa 0', 2.0)
got = flushes(pos)
rec('D erneut: ein Flush fuer einen Santa', got == [1], repr(got))
logout(a)
rec('R db und Kern laufen', m2t.alive('db') and m2t.alive('channel1_core1'))
summary()
