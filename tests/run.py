#!/usr/bin/env python3
"""[R2-15] Testlauf: Einrichtung, Suitengruppen, Sanitizer-Auswertung. Aufruf ueber tests/run.sh.

  run.sh --setup                  Datenbank + Laufzeit + Charaktere + Ausgangszustand neu aufbauen
  run.sh [--setup] <auswahl...>   Gruppen oder Suiten ausfuehren (Standard: "ci")
  run.sh --list                   alle Gruppen/Suiten mit Inhalt
Auswahl: Gruppenname (z. B. trade), Suitenname (z. B. f18_main) oder Sammlung (ci, all).
Jede Gruppe: Ausgangszustand wiederherstellen -> Server starten -> Suiten -> Server stoppen ->
Sanitizer-Berichte pruefen. Ergebnis: $M2T_LOGS/summary.txt, Exit 0 nur wenn alles PASS und sauber.
"""
import os, re, subprocess, sys, time

TESTS = os.path.dirname(os.path.abspath(__file__))
H = os.path.join(TESTS, 'harness'); SUITES = os.path.join(TESTS, 'suites')
LOGS = os.environ['M2T_LOGS']; WORK = os.environ['M2T_WORK']
PY = [sys.executable, '-B']


class Suite:
    def __init__(self, name, script, args=(), timeout=300, need=(), fail=r'\bFAIL\b(?!: \[\])', expect_exit=0):
        self.name, self.script, self.args, self.timeout = name, script, list(args), timeout
        self.need = [need] if isinstance(need, str) else list(need)   # Pflicht-Regex in der Ausgabe
        self.fail = fail; self.expect_exit = expect_exit


class Group:
    def __init__(self, name, suites, cores=1, before=None, config=None, drop=None, desc=''):
        # config: Zeilen an CONFIG anhaengen; drop: Schluessel aus CONFIG entfernen (je Prozessordner)
        self.name, self.suites, self.cores, self.before, self.desc = name, suites, cores, before, desc
        self.config, self.drop = config or {}, drop or {}


FUZZ_NEED = lambda ph: r'^%s seed \d+ sessions [1-9]\d* packets [1-9]\d* alive True' % ph
CASES_OK = r'--- \d+ Faelle, FAIL: \[\]'          # f03/f15/f16/f18-Suiten
ERG_OK = r'ERGEBNIS: (\d+)/\1 OK'                  # t2d/tadmin/gfix-Suiten
NO_ADMIN = ('ADMIN_PORT', 'ADMIN_BIND_IP')
ALL_PROCS = ('auth', 'channel1/core1', 'channel1/core2', 'channel1/core3')
SECRET_CONF = 'SAFEBOX_PASSWORD_BLOCK_TIME: 300\nSAFEBOX_PASSWORD_CHANGE_INTERVAL: 2\nDELETE_CODE_BLOCK_TIME: 30\n'
GROUPS = [
    Group('basic', [
        Suite('smoke', 'basic/smoke.py', timeout=300, need=[r'core: moved \+ chatted, connection alive', r'^SMOKE OK']),
        Suite('flow2b', 'basic/flow2b.py', ['create'], timeout=240,
              need=[r'view_equip: length \d+', r'arrived: port \d+', r'create after empire: SUCCESS', r'entered with KiEmp3 on port'],
              fail=r'NO PACKET|NO GC::WARP|SUCCESS\(!\)'),
        Suite('actions', 'basic/actions.py', timeout=300, need=[r'alive after \d+ commands: True', r'^framing errors: \[\] \[\]']),
    ], cores=2, desc='Anmeldung, Sonden mit kaputten Rahmen, Kartenwechsel ueber Kerne, Charakter anlegen, 60+ GM-Befehle mit Rahmenpruefung'),
    Group('fuzz', [
        Suite('fuzz_handshake', 'fuzz/fuzz.py', ['handshake', '12', '20'], timeout=90, need=FUZZ_NEED('handshake')),
        Suite('fuzz_auth', 'fuzz/fuzz.py', ['auth', '12', '20'], timeout=90, need=FUZZ_NEED('auth')),
        Suite('fuzz_login', 'fuzz/fuzz.py', ['login', '12', '20'], timeout=90, need=FUZZ_NEED('login')),
        Suite('fuzz_game', 'fuzz/fuzz.py', ['game', '12', '45'], timeout=150, need=FUZZ_NEED('game')),
    ], desc='Zufallspakete aller angemeldeten CG-Kopfnummern je Phase (Schluesseltausch, Auth, Login, im Spiel)'),
    Group('netguard', [
        Suite('t2d', 'admin/t2d.py', ['all'], timeout=600, need=ERG_OK, fail=r'\bFEHLER\b'),
    ], cores=3, drop={p: NO_ADMIN for p in ALL_PROCS},
       desc='[2d] Flut-/Missbrauchsschutz: Verbindungs-/Paket-/Byte-Raten, Handshake-/Phasen-Zeitlimits, P2P-Absender, Admin-Zeilen am Spielport, Quest-Antworten'),
    Group('admin', [
        Suite('tadmin', 'admin/tadmin.py', ['all'], timeout=420, need=ERG_OK, fail=r'\bFEHLER\b'),
    ], cores=3, config={'channel1/core1': 'ADMIN_IDLE_TIMEOUT: 12\nADMIN_MAX_CONNECTIONS: 3\nADMIN_CONNECT_RATE_LIMIT: 20\n'},
       desc='[2d-12] Admin-Port (Passwort, Befehle, Grenzen, nur 127.0.0.1), u. a. DELETE_AWARDID'),
    Group('dupe', [
        Suite('f03_dup', 'dupe/dup.py', timeout=300, need=r'^D1 '),
    ], desc='[F-03] Doppel-/Dreifachpakete fuer Gegenstaende/Gold in einem TCP-Segment: nichts darf entstehen'),
    Group('trade', [
        Suite('f18_main', 'trade/t18.py', ['main'], timeout=300, need=CASES_OK),
    ], before='trade/setup18.py -', desc='[F-18] Handel 4 x 6 Felder, Mehrfeld-Gegenstaende, Won/Yang, Doppel-Annahme, Trennen'),
    Group('trade_full', [
        Suite('f18_full', 'trade/t18.py', ['full', '3'], timeout=200, need=CASES_OK),
    ], before='trade/setup18.py 3', desc='[F-18] Handel bei fast vollem Inventar (3 freie Einzelfelder)'),
    Group('trade_k9', [
        Suite('f18_k9', 'trade/t18.py', ['k9'], timeout=200, need=CASES_OK),
    ], before='trade/setup18.py -', desc='[F-18] kill -9 des Kerns direkt nach dem Handel: DB beider Seiten aktuell'),
    Group('won', [
        Suite('f15_ta', 'won/ta.py', timeout=200, need=CASES_OK),
        Suite('f15_tb', 'won/tb.py', timeout=400, need=CASES_OK),
    ], desc='[F-15] Won: Spalte/Punkte, Umtausch Yang <-> Won beim Lagerverwalter'),
    Group('won_trade', [
        Suite('f15_tc', 'won/tc.py', timeout=500, need=CASES_OK),
    ], desc='[F-15c] Handel mit Won (inkl. kill -9 am Ende)'),
    Group('won_shop', [
        Suite('f15_td', 'won/td.py', timeout=600, need=CASES_OK),
    ], desc='[F-15d] Privatladen mit Won- und Yang-Preisen, Steuer (inkl. kill -9 am Ende)'),
    Group('inventory', [
        Suite('f16_full_a', 'inventory/full.py', ['a'], timeout=200, need=CASES_OK),
    ], before='inventory/fill.py 90; inventory/give_b.py', desc='[F-16] Seiten 1+2 voll: Aufnehmen/Handel/Kauf landen auf Seite 3/4'),
    Group('inventory_full', [
        Suite('f16_full_b', 'inventory/full.py', ['b'], timeout=200, need=CASES_OK),
    ], before='inventory/fill.py 180; inventory/give_b.py', desc='[F-16] alle 4 Seiten voll: Ablehnung ohne Verlust'),
    Group('shop', [
        Suite('b1_myshop', 'shop/t_b1.py', ['main'], timeout=500, need=CASES_OK),
    ], desc='[R2-01]/[R2-04] Privatladen: kaputte CG::MYSHOP-Eintraege abgelehnt, Kern laeuft, 40 Sorten + Preisliste'),
    Group('pricelist', [
        Suite('b4_pricelist', 'pricelist/pl.py', ['all'], timeout=200, need=CASES_OK),
    ], desc='[B4-01] Preisliste laden bei SQL-Fehler (myshop_pricelist umbenannt): db laeuft weiter, leere Liste, alte Preise bleiben'),
    Group('guildwar', [
        Suite('b4_guildwar', 'guildwar/gw.py', timeout=200, need=CASES_OK),
    ], before='guildwar/setup.py', desc='[B4-02] Gildenkrieg anmelden bei SQL-Fehler (guild_member umbenannt): db laeuft weiter, Krieg abgesagt, danach normale Reservierung'),
    Group('gwforce', [
        Suite('b4_gwforce', 'guildwar/force.py', timeout=600, need=CASES_OK),
    ], cores=2, before='guildwar/setup_force.py', config={'channel1/core1': 'MAP_ALLOW: 110\n'},	# Kriegskarte
       desc='[B4-07] Notfall-Absage /gwforcecancel: nur IMPLEMENTOR, Vorschau + confirm, Erstattung, beide Meister, GM-Log'),
    Group('gwwait', [
        Suite('b4_gwwait', 'guildwar/wait.py', timeout=200, need=CASES_OK),
    ], before='guildwar/setup_wait.py', desc='[B4-08] Zwei gleichzeitig wartende Gildenkriege starten beide genau einmal'),
    Group('gwtime', [
        Suite('b4_gwtime', 'guildwar/timing.py', timeout=200, need=CASES_OK),
    ], before='guildwar/setup.py', desc='[B4-09] Gildenkrieg: 30 s Reservierung (Wetten ueber den NPC), 5 s Warten, dann Start'),
    Group('yang', [
        Suite('b4_yang', 'yang/b412.py', timeout=300, need=CASES_OK),
        Suite('b4_gmquery', 'yang/b413.py', timeout=200, need=CASES_OK),
        Suite('b4_counter', 'yang/b415.py', timeout=300, need=CASES_OK),
        Suite('b4_questtext', 'yang/b418.py', timeout=200, need=CASES_OK),
        Suite('b4_racedestroy', 'yang/b417.py', timeout=100, need=CASES_OK),
    ], before='guildwar/setup.py; yang/setup.py', desc='[B4-12] Texte mit %-Platzhaltern stehen formatiert in den Quest-Dialogen (en/de); [B4-13] GM-Abfrage ueber anderen Spieler; [B4-15] Zaehlertexte/dragon_soul; [B4-18] Textfelder in GC::QUEST_INFO; [B4-17] Loesch-Aufschub'),
    Group('warbet', [
        Suite('b4_warbet', 'warbet/wb.py', timeout=400, need=CASES_OK),
    ], before='guildwar/setup.py; warbet/setup.py', desc='[B4-06] Wett-/Kriegsgeld bei SQL-Fehlern: Erstattung nach INSERT-Fehler, keine Abrechnung ohne lesbare Wetten'),
    Group('dbboot', [
        Suite('b4_gmnull', 'dbboot/gmnull.py', timeout=100, need=CASES_OK),
    ], before='dbboot/setup.py', desc='[B4-05] db-Boot mit gmlist.mAuthority = NULL: db laeuft weiter, Zeile gemeldet und uebergangen'),
    Group('delete', [
        Suite('g16_delete', 'delete/t16.py', timeout=200, need=ERG_OK),
        Suite('g05_deletecode', 'delete/g05.py', timeout=200, need=ERG_OK),
        Suite('g11c_deletehash', 'delete/g11c.py', timeout=300, need=ERG_OK),
    ], desc='[G-16] Charakter loeschen mit Archiv player_deleted; [G-05] Sperre nach falschen Loeschcodes; [G-11] Teil 3 Loeschcode-Hash'),
    Group('dbleak', [
        Suite('db_leaks', 'dbleak/leaks.py', timeout=300, need=ERG_OK),
    ], desc='[R2-05]/[G-16a] db-Speicherwege: Item-Award abholen/DELETE_AWARDID, LOGIN_BY_KEY mit SQL-Fehler, Ergebnis ohne Peer (Leak-Pruefung beim Beenden)'),
    Group('secret', [
        Suite('b5_secret', 'secret/b5.py', timeout=900, need=ERG_OK),
    ], cores=2, config={c: SECRET_CONF for c in ('channel1/core1', 'channel1/core2')},
       desc='[R2-02]/[G-11] Sperre Lager-Passwort/Loeschcode ueber 2 Kerne (db zaehlt), Hash statt Klartext, Altbestand-Upgrade, db-Neustart'),
    Group('switch', [
        Suite('n6_switch', 'switch/sw.py', timeout=400, need=r'^PASS ', fail=r'^FAIL '),
    ], cores=2, desc='[2b-17] Charakterwechsel /phase_select, doppelte Auswahl, Speichern, Kanalwechsel'),
]
COLLECTIONS = {
    'ci': ['basic', 'fuzz', 'dupe', 'trade', 'won', 'inventory', 'shop', 'pricelist', 'guildwar', 'gwforce', 'gwwait', 'gwtime', 'yang', 'warbet', 'dbboot', 'delete', 'dbleak', 'secret'],
}


_IPS = {}
def client_ip(name):
    """Eigene Quelladresse je Suite (NETGUARD-Zaehler/Sperren je IP, siehe tests/client/m2client.py)."""
    return _IPS.setdefault(name, '127.0.1.%d' % (len(_IPS) + 10))


def run(cmd, log=None, timeout=None, env=None):
    with open(log, 'a') if log else open(os.devnull, 'w') as f:
        p = subprocess.run(cmd, stdout=f if log else None, stderr=subprocess.STDOUT if log else None,
                           timeout=timeout, env=env)
    return p.returncode


def setup():
    os.makedirs(LOGS, exist_ok=True)
    log = os.path.join(LOGS, 'setup.log'); open(log, 'w').close()
    steps = [([os.path.join(H, 'db.sh'), 'start', '--fresh'], 120), (PY + [os.path.join(H, 'setup_db.py')], 300),
             (PY + [os.path.join(H, 'runtime.py')], 600), (PY + [os.path.join(H, 'gen_layout.py')], 300),
             ([os.path.join(H, 'srv.sh'), 'start', '2'], 400),   # Kern 2: Karte 21 (Startdorf Imperium 2)
             (PY + [os.path.join(H, 'setup_chars.py')], 120), ([os.path.join(H, 'srv.sh'), 'stop'], 200),
             ([os.path.join(H, 'fixture.sh'), 'init'], 120)]
    t0 = time.time()
    for cmd, to in steps:
        rc = run(cmd, log, to, env=dict(os.environ, PYTHONPATH=os.path.join(TESTS, 'client')))
        if rc:
            run([os.path.join(H, 'srv.sh'), 'stop'], log, 200)
            print(open(log).read()[-4000:]); sys.exit('Einrichtung fehlgeschlagen bei %s (Exit %d)' % (' '.join(cmd), rc))
    run(PY + [os.path.join(H, 'check_san.py'), 'setup'], log)
    print('Einrichtung fertig in %.0f s (%s)' % (time.time() - t0, log))


def apply_config(g, restore=False):
    for proc in set(g.config) | set(g.drop):
        p = os.path.join(os.environ['M2T_RT'], 'channels', proc, 'CONFIG')
        orig = p + '.orig'
        if restore:
            if os.path.exists(orig): os.replace(orig, p)
        else:
            if not os.path.exists(orig): os.rename(p, orig)
            keep = [l for l in open(orig).read().splitlines(True)
                    if not any(re.match(r'\s*%s\s*:' % k, l, re.I) for k in g.drop.get(proc, ()))]
            open(p, 'w').write(''.join(keep) + g.config.get(proc, ''))


def check_output(s, out, rc):
    probs = []
    if rc != s.expect_exit: probs.append('Exit %s (erwartet %d)' % (rc, s.expect_exit))
    if s.fail:
        bad = [l for l in out.splitlines() if re.search(s.fail, l)]
        if bad: probs.append('Fehlerzeilen: ' + ' | '.join(b.strip()[:160] for b in bad[:5]))
    for n in s.need:
        if not re.search(n, out, re.M): probs.append('fehlt: ' + n)
    return probs


def run_group(g, only=None):
    gdir = os.path.join(LOGS, g.name); os.makedirs(gdir, exist_ok=True)
    env = dict(os.environ, PYTHONPATH=os.path.join(TESTS, 'client'))
    res = []; t0 = time.time()
    glog = os.path.join(gdir, 'group.log'); open(glog, 'w').close()
    run([os.path.join(H, 'srv.sh'), 'stop'], glog, 200)
    if run([os.path.join(H, 'fixture.sh'), 'restore'], glog, 300):
        return [(g.name + ':fixture', False, 'Ausgangszustand nicht wiederhergestellt', 0)]
    for step in filter(None, (g.before or '').split(';')):   # Vorbereitungen (Server gestoppt), durch ';' getrennt
        parts = step.split()
        if run(PY + [os.path.join(SUITES, parts[0])] + parts[1:], glog, 120, env):
            return [(g.name + ':before', False, 'Vorbereitung %s fehlgeschlagen' % step, 0)]
    apply_config(g)
    try:
        if run([os.path.join(H, 'srv.sh'), 'start', str(g.cores)], glog, 600):
            res.append((g.name + ':start', False, 'Serverstart fehlgeschlagen (%s)' % glog, 0))
        else:
            for s in g.suites:
                if only and s.name not in only: continue
                out_path = os.path.join(gdir, s.name + '.out'); ts = time.time()
                env['M2T_CLIENT_IP'] = client_ip(s.name)
                try:
                    p = subprocess.run(PY + [os.path.join(SUITES, s.script)] + s.args, capture_output=True, text=True,
                                       timeout=s.timeout, env=env, cwd=os.path.dirname(os.path.join(SUITES, s.script)))
                    out, rc = p.stdout + p.stderr, p.returncode
                except subprocess.TimeoutExpired as e:
                    out = (e.stdout or b'').decode('utf-8', 'replace') if isinstance(e.stdout, bytes) else (e.stdout or '')
                    out += '\n[Zeitlimit %d s ueberschritten]' % s.timeout; rc = 'timeout'
                open(out_path, 'w').write(out)
                probs = check_output(s, out, rc)
                res.append((s.name, not probs, '; '.join(probs), time.time() - ts))
                print('  %-16s %s %5.0f s %s' % (s.name, 'PASS' if not probs else 'FAIL', time.time() - ts,
                                                  '' if not probs else '- ' + '; '.join(probs)[:300]), flush=True)
                if probs:   # Ende der Ausgabe direkt ins Log (CI-Artefakte sind nicht immer abrufbar)
                    print(''.join('      | %s\n' % l[:220] for l in out.splitlines()[-20:]), end='', flush=True)
    finally:
        run([os.path.join(H, 'srv.sh'), 'stop'], glog, 300)
        apply_config(g, restore=True)
        for proc in ('db', 'auth') + tuple('channel1/core%d' % i for i in range(1, g.cores + 1)):
            src = os.path.join(os.environ['M2T_RT'], 'channels', proc, 'syserr.log')
            if os.path.exists(src):
                subprocess.run(['cp', src, os.path.join(gdir, 'syserr_%s.log' % proc.replace('/', '_'))])
    san = subprocess.run(PY + [os.path.join(H, 'check_san.py'), g.name], capture_output=True, text=True)
    print('  ' + san.stdout.strip().replace('\n', '\n  '), flush=True)
    res.append((g.name + ':sanitizer', san.returncode == 0, san.stdout.strip().splitlines()[0] if san.stdout else '', 0))
    print('  Gruppe %s: %.0f s' % (g.name, time.time() - t0), flush=True)
    return res


def main():
    args = sys.argv[1:]
    if '--list' in args:
        for g in GROUPS:
            print('%-11s %s' % (g.name, g.desc))
            for s in g.suites: print('    %-16s %s %s' % (s.name, s.script, ' '.join(s.args)))
        print('Sammlungen:', ', '.join('%s = %s' % kv for kv in COLLECTIONS.items()), ', all = alle Gruppen')
        return
    if '--setup' in args or not os.path.exists(os.path.join(WORK, 'fixture.sql')):
        setup()
    sel = [a for a in args if not a.startswith('--')] or (['ci'] if '--setup' not in args else [])
    names = []
    for a in sel:
        if a == 'all': names += [g.name for g in GROUPS]
        elif a in COLLECTIONS: names += COLLECTIONS[a]
        else: names.append(a)
    groups = []; only = set()
    for n in names:
        g = next((g for g in GROUPS if g.name == n), None)
        if g is None:
            g = next((g for g in GROUPS if any(s.name == n for s in g.suites)), None)
            if g is None: sys.exit('unbekannte Gruppe/Suite: ' + n)
            only.add(n)
        if g not in groups: groups.append(g)
    if not groups: return
    os.makedirs(LOGS, exist_ok=True)
    open(os.path.join(LOGS, 'sanitizer_summary.txt'), 'a').close()
    subprocess.run([os.path.join(H, 'db.sh'), 'start'], check=True)
    allres = []; t0 = time.time()
    for g in groups:
        print('== Gruppe %s (%d Kerne)' % (g.name, g.cores), flush=True)
        allres += run_group(g, only & {s.name for s in g.suites} or None)
    failed = [r for r in allres if not r[1]]
    lines = ['%-22s %s %6.0f s  %s' % (n, 'PASS' if ok else 'FAIL', d, info) for n, ok, info, d in allres]
    lines.append('GESAMT: %d Pruefungen, %d FAIL, %.0f s' % (len(allres), len(failed), time.time() - t0))
    open(os.path.join(LOGS, 'summary.txt'), 'w').write('\n'.join(lines) + '\n')
    print('\n'.join(lines[-1:]))
    sys.exit(1 if failed else 0)


if __name__ == '__main__':
    main()
