#!/usr/bin/env python3
"""[R2-15] Sanitizer-Berichte einer Suitengruppe auswerten und wegsortieren.

check_san.py <gruppe>
  - liest $M2T_SAN/asan.* und ubsan.* (log_path aus env.sh)
  - Fund = "ERROR: AddressSanitizer", "runtime error:" (UBSan), "ERROR: LeakSanitizer" (nicht unterdrueckter Leak)
  - M2T_LSAN_REPORT_ONLY=1: Leaks nur melden, nicht als Fehler werten
  - verschiebt die Berichte nach $M2T_LOGS/<gruppe>/sanitizer/ und haengt eine Zeile an $M2T_LOGS/sanitizer_summary.txt
Exit 0 = sauber, 1 = Fund.
"""
import glob, os, re, shutil, sys

SAN = os.environ['M2T_SAN']; LOGS = os.environ['M2T_LOGS']
group = sys.argv[1] if len(sys.argv) > 1 else 'lauf'
report_only = os.environ.get('M2T_LSAN_REPORT_ONLY') == '1'
dest = os.path.join(LOGS, group, 'sanitizer'); os.makedirs(dest, exist_ok=True)
asan = ubsan = leaks = 0; supp = 0; lines = []
for f in sorted(glob.glob(os.path.join(SAN, 'asan.*')) + glob.glob(os.path.join(SAN, 'ubsan.*'))):
    text = open(f, errors='replace').read()
    a = text.count('ERROR: AddressSanitizer'); u = len(re.findall(r'runtime error:', text))
    lk = text.count('ERROR: LeakSanitizer'); s = len(re.findall(r'^\s*\d+\s+\d+\s+\S', text.split('Suppressions used:')[1], re.M)) if 'Suppressions used:' in text else 0
    asan += a; ubsan += u; leaks += lk; supp += s
    if a or u or lk:
        first = next((l for l in text.splitlines() if 'ERROR:' in l or 'runtime error:' in l), '')
        lines.append('  %s: %s' % (os.path.basename(f), first.strip()[:200]))
    shutil.move(f, os.path.join(dest, os.path.basename(f)))
fail = asan or ubsan or (leaks and not report_only)
summary = '%-14s ASan %d, UBSan %d, LSan %d%s, unterdrueckte Exit-Reste %d Muster -> %s' % (
    group, asan, ubsan, leaks, ' (nur gemeldet)' if report_only and leaks else '', supp, 'FEHLER' if fail else 'sauber')
print('Sanitizer:', summary)
for l in lines: print(l)
with open(os.path.join(LOGS, 'sanitizer_summary.txt'), 'a') as f:
    f.write(summary + '\n' + ''.join(l + '\n' for l in lines))
sys.exit(1 if fail else 0)
