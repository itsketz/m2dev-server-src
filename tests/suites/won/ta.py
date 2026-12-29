#!/usr/bin/env python3
"""[F-15a] Won speichern/laden/Punkte. Aufruf: ta.py [restart_check]"""
import sys; from wlib import *
import m2t
if len(sys.argv) > 1 and sys.argv[1] == 'after_restart':
    s = W(0); s.pump(1)
    rec('A9 nach Serverneustart: Won aus DB im Punkte-Paket', s.won == 4321 and dbwon('KiTest') == 4321, 'Spiel %s DB %d' % (s.won, dbwon('KiTest')))
    s.close(); summary(); sys.exit()
s = W(0); s.pump(1)
rec('A1 Punkte-Paket enthaelt Won (DB-Wert)', s.won == dbwon('KiTest'), 'Spiel %s DB %d' % (s.won, dbwon('KiTest')))
setwon(s, 'KiTest', 0)
s.wonchg.clear(); s.cmd('/set KiTest won 25', 1)
rec('A2 /set won +25 -> POINT_CHANGE 138', s.won == 25 and s.wonchg and s.wonchg[-1] == (25, 25), str(s.wonchg))
s.wonchg.clear(); s.cmd('/set KiTest won -30', 1)
rec('A3 /set won -30 (unter 0) abgelehnt', s.won == 25 and not s.wonchg, 'won %s' % s.won)
s.cmd('/set KiTest won %d' % (999999 - 25), 1)
rec('A4 auf WON_MAX 999999', s.won == 999999, 'won %s' % s.won)
s.wonchg.clear(); s.cmd('/set KiTest won 1', 1)
rec('A5 ueber WON_MAX abgelehnt', s.won == 999999 and not s.wonchg, 'won %s' % s.won)
s.cmd('/set KiTest won 5000000000', 1)
rec('A6 /set won 5e9 (int64) -> abgelehnt', s.won == 999999, 'won %s' % s.won)
s.cmd('/set KiTest won %d' % (4321 - 999999), 1)
g = s.gold
logout(s)
rec('A7 nach Abmelden in DB', dbwon('KiTest') == 4321 and dbgold('KiTest') == g, 'DB won %d gold %d (Spiel %d)' % (dbwon('KiTest'), dbgold('KiTest'), g))
s = W(0); s.pump(1)
rec('A8 Neu anmelden: Won 4321, Gold unveraendert', s.won == 4321 and s.gold == g, 'won %s gold %s' % (s.won, s.gold))
s.close(); summary()
