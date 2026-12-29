#!/usr/bin/env python3
"""[R2-15] Rauchtest: komplette Sitzung (Auth -> Kern -> Spiel, Laufen, Chat) mit Testkonto 0 und
Sonden mit kaputten Rahmen (zu kurz, Laenge < 4, unbekannte Kopfnummer, zu lang, Muell, Verbindungs-Churn).
Erwartet: Sitzung lebt, jede kaputte Sonde wird vom Server getrennt, STATE_CHECKER (4 Byte) beantwortet."""
import subprocess, sys, os
import m2client as m
out = subprocess.run([sys.executable, '-B', m.__file__, 'all'], capture_output=True, text=True, timeout=280)
print(out.stdout + out.stderr, end='')
probes = dict(l[len('probe: '):].split(' = ', 1) for l in out.stdout.splitlines() if l.startswith('probe: '))
bad = [k for k, v in probes.items() if k.endswith('_closed') and v != 'True']
if probes.get('state_checker_4byte_answered') != 'True': bad.append('state_checker_4byte_answered')
if out.returncode or len(probes) < 8 or bad:
    print('FAIL Sonden:', bad or 'unvollstaendig', 'Exit', out.returncode); sys.exit(1)
print('SMOKE OK (%d Sonden)' % len(probes))
