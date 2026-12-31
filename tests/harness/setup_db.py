#!/usr/bin/env python3
"""[R2-15] Test-Datenbank einrichten (Wegwerf-DB, nie gegen eine echte Datenbank laufen lassen).

- legt account/common/log/player/hotbackup neu an und spielt das Schema aus m2dev-server sql/ ein
  (Neuinstallation: die Pflicht-Migrationen sind dort schon enthalten; falls vorhanden wird
  sql/migration/register_existing.sql danach eingespielt, damit die Startpruefung [R2-07] passt)
- legt den SQL-Benutzer fuer die Server an (Passwort zufaellig erzeugt)
- legt die Testkonten an (Login fest, Passwort und Loeschcode zufaellig, Argon2id ueber das gebaute pwhash)
- traegt den Test-GM ein (gmlist, IMPLEMENTOR - die Suiten benutzen GM-Befehle wie /item, /mob)
Alle erzeugten Werte stehen nur in $M2T_SECRETS/secrets.json (0600); ausgegeben wird keiner.
"""
import json, os, secrets, string, subprocess, sys

WORK = os.environ['M2T_WORK']; DATA = os.environ['M2T_DATA']; BIN = os.environ['M2T_BIN']
SECRETS = os.environ['M2T_SECRETS']; ADMIN_CNF = os.path.join(SECRETS, 'admin.cnf')
SQL_DIR = os.path.join(DATA, 'sql')
DATABASES = ('account', 'common', 'log', 'player', 'hotbackup')
SCHEMA = {'account': 'account.sql', 'common': 'common.sql', 'log': 'log.sql', 'player': 'player.sql',
          'hotbackup': 'hotbackup_(empty).sql'}
# Testkonten: (Login, Imperium, Charaktere (Name, Platz)); Reihenfolge = acc[0], acc[1], ... in den Suiten
ACCOUNTS = [('kitest', 1, [('KiTest', 0)]),   # Platz 1 (KiSwB) legt die Suite switch selbst an (db: 30 s Sperre je Konto)
            ('kitest2', 2, [('KiEmp2', 0)]),
            ('kitest3', 0, [])]   # ohne Imperium/Charakter: flow2b create legt hier an
GM = [('kitest', 'KiTest', 'IMPLEMENTOR')]


def gen_password(n=16):
    # PASSWD_MAX_LEN = 16 (src/common/length.h), nur Buchstaben/Ziffern (keine Quote-/Leerzeichen-Probleme)
    alphabet = string.ascii_letters + string.digits
    while True:
        pw = ''.join(secrets.choice(alphabet) for _ in range(n))
        if any(c.isdigit() for c in pw) and any(c.isupper() for c in pw) and any(c.islower() for c in pw):
            return pw


def mysql(args, stdin=None, db=None):
    cmd = ['mariadb', '--defaults-extra-file=' + ADMIN_CNF, '--default-character-set=latin1'] + args
    if db: cmd.append(db)
    r = subprocess.run(cmd, input=stdin, capture_output=True, text=stdin is None or isinstance(stdin, str))
    if r.returncode:
        err = r.stderr if isinstance(r.stderr, str) else r.stderr.decode('utf-8', 'replace')
        raise SystemExit('SQL-Fehler: ' + err.strip()[:500])
    return r.stdout


def q(text, db=None):
    return mysql(['-N', '-e', text], db=db)


def main():
    os.makedirs(SECRETS, exist_ok=True); os.chmod(SECRETS, 0o700)
    external = os.environ.get('M2T_DB_MODE') == 'external'
    if external and os.environ.get('M2T_DB_ROTATE_ROOT') == '1':
        # CI: der Service-Container startet ohne Root-Passwort (nur 127.0.0.1 des Runners); sofort ein
        # erzeugtes setzen und admin.cnf nachziehen - danach kennt nur der Arbeitsordner den Zugang
        root_pw = gen_password(24)
        # eine Verbindung fuer beide Konten (danach gilt das neue Passwort schon fuer die naechste Verbindung)
        q('; '.join("ALTER USER IF EXISTS 'root'@'%s' IDENTIFIED BY '%s'" % (h, root_pw) for h in ('%', 'localhost')))
        with open(ADMIN_CNF) as f: cnf = [l for l in f if not l.startswith('password=')]
        fd = os.open(ADMIN_CNF, os.O_WRONLY | os.O_TRUNC, 0o600)
        with os.fdopen(fd, 'w') as f: f.write(''.join(cnf) + 'password=%s\n' % root_pw)
        print('Root-Passwort des Test-Containers durch erzeugten Wert ersetzt')
    # sql_mode wie in m2dev-server sql/Readme.txt empfohlen (gilt fuer neue Verbindungen der Server)
    q("SET GLOBAL sql_mode = 'NO_ENGINE_SUBSTITUTION'")
    for d in DATABASES:
        q('DROP DATABASE IF EXISTS `%s`; CREATE DATABASE `%s` DEFAULT CHARACTER SET latin1' % (d, d))
        with open(os.path.join(SQL_DIR, SCHEMA[d]), 'rb') as f:
            mysql([], stdin=f.read(), db=d)
        print('Schema eingespielt:', d, SCHEMA[d])
    reg = os.path.join(SQL_DIR, 'migration', 'register_existing.sql')
    if os.path.exists(reg):
        with open(reg, 'rb') as f:
            mysql([], stdin=f.read())
        print('Migrationen registriert: sql/migration/register_existing.sql')

    sql_user, sql_pw = 'm2test', gen_password()
    # extern (Container): Verbindungen kommen ueber das Docker-Netz, nicht von 127.0.0.1 -> '%'
    for host in (('%',) if external else ('127.0.0.1', 'localhost')):
        q("DROP USER IF EXISTS '%s'@'%s'" % (sql_user, host))
        q("CREATE USER '%s'@'%s' IDENTIFIED BY '%s'" % (sql_user, host, sql_pw))
        for d in DATABASES:
            q("GRANT ALL PRIVILEGES ON `%s`.* TO '%s'@'%s'" % (d, sql_user, host))
    q('FLUSH PRIVILEGES')

    pwhash = os.path.join(BIN, 'pwhash')
    # [G-11] Teil 3: Loeschcode-Pepper der Testlaufzeit (db.txt und game.txt der Auth), pwhash bekommt ihn ueber die Umgebung
    dc_pepper = secrets.token_hex(32)
    pw_env = dict(os.environ, DELETE_CODE_PEPPER=dc_pepper)
    accounts = []
    for login, empire, chars in ACCOUNTS:
        pw = gen_password(); code = ''.join(secrets.choice(string.digits) for _ in range(7))
        r = subprocess.run([pwhash, '--sql', login, '--stdin', '--delete-code', code],
                           input=pw + '\n', capture_output=True, text=True, env=pw_env)
        if r.returncode or not r.stdout.startswith('INSERT INTO account'):
            raise SystemExit('pwhash fehlgeschlagen (Exit %d)' % r.returncode)
        q(r.stdout, db='account')
        aid = int(q("SELECT id FROM account WHERE login='%s'" % login, db='account'))
        accounts.append({'login': login, 'password': pw, 'delete_code': code, 'id': aid, 'empire': empire,
                         'chars': [{'name': n, 'slot': s} for n, s in chars]})
        print('Testkonto angelegt: %s (id %d)' % (login, aid))
    for acc, name, auth in GM:
        q("INSERT INTO gmlist (mAccount, mName, mContactIP, mServerIP, mAuthority) VALUES ('%s', '%s', '', 'ALL', '%s')"
          % (acc, name, auth), db='common')

    host = '127.0.0.1'; port = int(os.environ['M2T_DB_PORT'])
    if os.environ.get('M2T_DB_MODE') == 'external': host = os.environ.get('M2T_DB_HOST', host)
    out = {'sql': {'user': sql_user, 'password': sql_pw, 'host': host, 'port': port},
           'admin_password': gen_password(24), 'accounts': accounts,
           'safebox_pepper': secrets.token_hex(32),   # [G-11] db.txt SAFEBOX_PASSWORD_PEPPER der Testlaufzeit
           'delete_code_pepper': dc_pepper}           # [G-11] Teil 3: db.txt/game.txt DELETE_CODE_PEPPER
    path = os.path.join(SECRETS, 'secrets.json')
    fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, 'w') as f: json.dump(out, f, indent=1)
    print('Zugangsdaten erzeugt:', path, '(0600, wird nicht ausgegeben)')


if __name__ == '__main__':
    main()
