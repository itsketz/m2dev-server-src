"""[R2-15] Umgebung der Testlaufzeit fuer alle Suiten (Pfade, Ports, Testkonten, SQL-Zugriff).

Alle Werte kommen aus den Umgebungsvariablen, die tests/harness/env.sh setzt (M2T_*), und aus der
von tests/harness/setup_db.py erzeugten Datei $M2T_SECRETS/secrets.json. Im Repo steht kein Passwort.
"""
import json, os, subprocess, time

WORK = os.environ.get('M2T_WORK') or os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), '.work')
SECRETS = os.environ.get('M2T_SECRETS', os.path.join(WORK, 'secrets'))
RT = os.environ.get('M2T_RT', os.path.join(WORK, 'rt'))
GEN = os.environ.get('M2T_GEN', os.path.join(WORK, 'gen'))
RUN = os.environ.get('M2T_RUN', os.path.join(WORK, 'run'))
LOGS = os.environ.get('M2T_LOGS', os.path.join(WORK, 'logs'))
OFF = int(os.environ.get('M2T_PORT_OFFSET', '0'))
CH = os.path.join(RT, 'channels')

AUTH_PORT = 11000 + OFF
def core_port(n): return 11010 + n + OFF
CORE1, CORE2, CORE3 = core_port(1), core_port(2), core_port(3)
ADMIN_AUTH = 13000 + OFF
def admin_port(n): return 13010 + n + OFF

_S = None
def secrets():
    global _S
    if _S is None:
        with open(os.path.join(SECRETS, 'secrets.json')) as f: _S = json.load(f)
    return _S

def accounts(): return secrets()['accounts']
# wie die alte Datei "acc": [login0, passwort0, login1, passwort1, ...]
def acc(): return [x for a in accounts() for x in (a['login'], a['password'])]
def delete_code(idx=0): return accounts()[idx]['delete_code']
def account_id(idx=0): return accounts()[idx]['id']
def admin_password(): return secrets()['admin_password']

def procdir(proc):
    """'db', 'auth', 'channel1/core1' ..."""
    return os.path.join(CH, proc)

def logfile(proc, name='syserr.log'): return os.path.join(CH, proc, name)

def sql(q, db='player'):
    """Abfrage mit dem Admin-Zugang der Testdatenbank, Ergebnis ohne Spaltenkoepfe (wie mysql -N)."""
    cmd = ['mariadb', '--defaults-extra-file=' + os.path.join(SECRETS, 'admin.cnf'), '-N']
    if db: cmd.append(db)
    r = subprocess.run(cmd + ['-e', q], capture_output=True, text=True)
    if r.returncode: raise RuntimeError(r.stderr)
    return r.stdout.strip()

# Prozessnamen wie bisher (pgrep -x channel1_core1) -> PID-Dateien des Harness
_PIDNAME = {'db': 'db', 'game_auth': 'auth'}
def pid(name):
    n = _PIDNAME.get(name, name.replace('channel1_', ''))
    try: return int(open(os.path.join(RUN, n + '.pid')).read())
    except (OSError, ValueError): return None

def alive(*names):
    for n in names:
        p = pid(n)
        if not p: return False
        try: os.kill(p, 0)
        except OSError: return False
        try:   # Zombie (beendet, Elternprozess wartet nicht) zaehlt als beendet
            if open('/proc/%d/stat' % p).read().split(')')[-1].split()[0] == 'Z': return False
        except OSError: pass
    return True

def kill9(name):
    """kill -9 eines Serverprozesses (Absturztests). Die PID-Datei bleibt; srv.sh stop raeumt auf."""
    p = pid(name)
    if p: os.kill(p, 9)
    time.sleep(0.5)
