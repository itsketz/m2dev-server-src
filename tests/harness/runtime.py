#!/usr/bin/env python3
"""[R2-15] Test-Laufzeit aus den Repo-Pfaden aufbauen (wie m2dev-server install.py, aber im Arbeitsordner):

  $M2T_WORK/rt/share/bin      game, db, qc aus $M2T_BIN (Kopie)
  $M2T_WORK/rt/share/conf     Kopie von m2dev-server share/conf; SQL-Zeilen, ADMINPAGE_PASSWORD und
                              DB-Port durch die erzeugten Testwerte ersetzt (Originaldatei bleibt unberuehrt)
  $M2T_WORK/rt/share/data     Verweis auf m2dev-server share/data (nur gelesen)
  $M2T_WORK/rt/share/locale   Kopie (die Quests werden hier mit dem gebauten qc uebersetzt)
  $M2T_WORK/rt/share/mark     Kopie (der Server schreibt Gildenzeichen)
  $M2T_WORK/rt/channels/      db, auth, channel1/core1..N mit CONFIG (Ports + M2T_PORT_OFFSET)
Aufruf: runtime.py [--quests-only]
"""
import json, os, re, shutil, subprocess, sys

WORK = os.environ['M2T_WORK']; DATA = os.environ['M2T_DATA']; BIN = os.environ['M2T_BIN']
RT = os.environ['M2T_RT']; SECRETS = os.environ['M2T_SECRETS']
OFF = int(os.environ.get('M2T_PORT_OFFSET', '0')); CORES = int(os.environ.get('M2T_CORES', '3'))
SHARE = os.path.join(DATA, 'share')

GAME_SQL_KEYS = ('ACCOUNT_SQL', 'PLAYER_SQL', 'COMMON_SQL', 'LOG_SQL')
DB_SQL_KEYS = {'SQL_ACCOUNT': 'account', 'SQL_PLAYER': 'player', 'SQL_COMMON': 'common', 'SQL_HOTBACKUP': 'hotbackup'}
DB_CACHE_PORT = 15000 + OFF


def drop_keys(lines, keys):
    pat = re.compile(r'^\s*(%s)\s*[:=\s]' % '|'.join(re.escape(k) for k in keys), re.I)
    return [l for l in lines if not pat.match(l)]


def write_conf(s):
    conf = os.path.join(RT, 'share', 'conf')
    shutil.copytree(os.path.join(SHARE, 'conf'), conf)
    sq = s['sql']
    # game.txt: "KEY: host user password db [port]" (src/common/sql_config_line.h, EOrder::GAME_TXT)
    p = os.path.join(conf, 'game.txt')
    lines = open(p, encoding='latin1').read().splitlines()
    lines = drop_keys(lines, GAME_SQL_KEYS + ('ADMINPAGE_PASSWORD', 'DB_PORT', 'DB_ADDR', 'DELETE_CODE_PEPPER'))
    for k, db in zip(GAME_SQL_KEYS, ('account', 'player', 'common', 'log')):
        lines.append('%s: %s %s %s %s %d' % (k, sq['host'], sq['user'], sq['password'], db, sq['port']))
    lines += ['ADMINPAGE_PASSWORD: %s' % s['admin_password'], 'DB_ADDR: 127.0.0.1', 'DB_PORT: %d' % DB_CACHE_PORT]
    if s.get('delete_code_pepper'):   # [G-11] Teil 3: Auth hasht den Loeschcode neuer Konten
        lines.append('DELETE_CODE_PEPPER: %s' % s['delete_code_pepper'])
    fd = os.open(p, os.O_WRONLY | os.O_TRUNC, 0o600)
    with os.fdopen(fd, 'w', encoding='latin1') as f: f.write('\n'.join(lines) + '\n')
    # db.txt: KEY = "host db user password [port]" (EOrder::DB_TXT)
    p = os.path.join(conf, 'db.txt')
    lines = open(p, encoding='latin1').read().splitlines()
    lines = drop_keys(lines, tuple(DB_SQL_KEYS) + ('BIND_PORT', 'SAFEBOX_PASSWORD_PEPPER', 'DELETE_CODE_PEPPER'))
    for k, db in DB_SQL_KEYS.items():
        lines.append('%s = "%s %s %s %s %d"' % (k, sq['host'], db, sq['user'], sq['password'], sq['port']))
    lines.append('BIND_PORT = %d' % DB_CACHE_PORT)
    if s.get('safebox_pepper'):   # [G-11] eigener Pepper je Einrichtung (secrets.json)
        lines.append('SAFEBOX_PASSWORD_PEPPER = %s' % s['safebox_pepper'])
    if s.get('delete_code_pepper'):   # [G-11] Teil 3
        lines.append('DELETE_CODE_PEPPER = %s' % s['delete_code_pepper'])
    fd = os.open(p, os.O_WRONLY | os.O_TRUNC, 0o600)
    with os.fdopen(fd, 'w', encoding='latin1') as f: f.write('\n'.join(lines) + '\n')


def compile_quests():
    qdir = os.path.join(RT, 'share', 'locale', 'english', 'quest')
    shutil.copy2(os.path.join(BIN, 'qc'), os.path.join(qdir, 'qc'))
    extra = os.environ.get('M2T_EXTRA_QUESTS', '')   # Test-Quests einer Suite (Pfade, durch ':' getrennt)
    if extra:
        names = []
        for q in filter(None, extra.split(':')):
            shutil.copy2(q, qdir); names.append(os.path.basename(q))
        with open(os.path.join(qdir, 'locale_list'), 'a', encoding='utf-8') as f:
            f.write(''.join('\n' + n for n in names) + '\n')
    r = subprocess.run([sys.executable, '-B', 'make.py'], cwd=qdir, capture_output=True, text=True)
    log = os.path.join(os.environ['M2T_LOGS'], 'quest_compile.log')
    open(log, 'w').write(r.stdout + r.stderr)
    if r.returncode:
        sys.exit('Quest-Uebersetzung fehlgeschlagen, siehe ' + log)
    print('Quests uebersetzt (%d Zeilen Ausgabe, %s)' % ((r.stdout + r.stderr).count('\n'), log))


def link(target, name):
    if os.path.lexists(name): os.remove(name)
    os.symlink(target, name)


def channels():
    sys.path.insert(0, DATA)
    import channels as ch   # m2dev-server channels.py (MAP_ALLOW je Kern)
    base = os.path.join(RT, 'channels'); share = os.path.join(RT, 'share')
    def setup(d, binname, linkname, mark):
        os.makedirs(os.path.join(d, 'log'))
        for x in ('conf', 'data', 'locale') + (('mark',) if mark else ()):
            link(os.path.join(share, x), os.path.join(d, x))
        link(os.path.join(share, 'bin', binname), os.path.join(d, linkname))
    setup(os.path.join(base, 'db'), 'db', 'db', False)
    auth = os.path.join(base, 'auth'); setup(auth, 'game', 'game_auth', True)
    open(os.path.join(auth, 'CONFIG'), 'w').write(
        'HOSTNAME: auth\nCHANNEL: 1\nPORT: %d\nP2P_PORT: %d\nAUTH_SERVER: master\nADMIN_PORT: %d\nADMIN_BIND_IP: 127.0.0.1\n'
        % (11000 + OFF, 12000 + OFF, 13000 + OFF))
    for core in range(1, CORES + 1):
        d = os.path.join(base, 'channel1', 'core%d' % core); setup(d, 'game', 'channel1_core%d' % core, True)
        n = 10 + core
        open(os.path.join(d, 'CONFIG'), 'w').write(
            'HOSTNAME: channel1_%d\nCHANNEL: 1\nPORT: %d\nP2P_PORT: %d\nMAP_ALLOW: %s\nADMIN_PORT: %d\nADMIN_BIND_IP: 127.0.0.1\n'
            % (core, 11000 + n + OFF, 12000 + n + OFF, ch.CHANNEL_MAP[1][core], 13000 + n + OFF))


def main():
    s = json.load(open(os.path.join(SECRETS, 'secrets.json')))
    if '--quests-only' in sys.argv:
        compile_quests(); return
    if os.path.exists(RT): shutil.rmtree(RT)
    os.makedirs(os.path.join(RT, 'share', 'bin'))
    for b in ('game', 'db', 'qc'):
        shutil.copy2(os.path.join(BIN, b), os.path.join(RT, 'share', 'bin', b))
    write_conf(s)
    os.symlink(os.path.join(SHARE, 'data'), os.path.join(RT, 'share', 'data'))
    shutil.copytree(os.path.join(SHARE, 'locale'), os.path.join(RT, 'share', 'locale'), symlinks=True)
    shutil.copytree(os.path.join(SHARE, 'mark'), os.path.join(RT, 'share', 'mark'))
    channels()
    compile_quests()
    print('Laufzeit aufgebaut:', RT, '(Kerne: %d, Port-Versatz %d)' % (CORES, OFF))


if __name__ == '__main__':
    main()
