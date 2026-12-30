#!/usr/bin/env python3
"""[B4-05] db mit einer gmlist-Zeile mAuthority = NULL: die Admin-Liste wird beim Boot-Paket des Kerns gelesen
(QUERY_BOOT -> __GetAdminInfo). Die db darf dabei nicht enden, die Zeile wird mit Meldung uebergangen und die
uebrigen GMs werden weiter geladen. Vorbereitung: setup.py."""
import m2t

def logtext(name):
    with open(m2t.logfile('db', name), errors='replace') as f: return f.read()

res = []
def rec(n, ok, info=''):
    res.append((n, ok)); print('%-52s %s %s' % (n, 'PASS' if ok else 'FAIL', info), flush=True)

alive = m2t.alive('db')
rec('G1 db laeuft nach dem Boot des Kerns', alive, '' if alive else 'db beendet')
rec('G2 NULL-Zeile gemeldet', 'B405NULL) has mAuthority NULL' in logtext('syserr.log'))
log = logtext('syslog.log')
rec('G3 uebrige GMs geladen', 'GM: PID ' in log and 'Character KiTest' in log)
rec('G4 NULL-Zeile ist kein GM', 'Login b405null' not in log)
print('--- %d Faelle, FAIL: %s' % (len(res), [n for n, ok in res if not ok]), flush=True)
