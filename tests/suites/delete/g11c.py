#!/usr/bin/env python3
"""[G-11] Teil 3: Loeschcode gehasht (account.delete_code_hash).
Registrierung ueber das Spielprotokoll liefert den Code einmal, in der DB nur der Hash (unabhaengig mit Python-hmac
geprueft, gleiche Schluessel-ID wie db/Auth/pwhash); Loeschen mit falschem/richtigem Code; Altbestand (Klartext in
social_id, 13 Ziffern) und Hash ohne Pepper werden beim ersten richtigen Loeschen umgestellt; Hash mit fremdem Pepper
wird nicht geprueft und zaehlt nicht; pwhash --reset-delete-code; keine Codes/Hashes/Pepper in den Logs.
Eigene Konten g11c* (Ausgangszustand der Gruppe wird vor jedem Lauf wiederhergestellt)."""
import hashlib, hmac, os, re, secrets, struct, subprocess, sys, time
import m2t
from gcommon import *

PEPPER = m2t.secrets().get('delete_code_pepper', '')
PWHASH = os.path.join(os.environ['M2T_BIN'], 'pwhash')
ENV = dict(os.environ, DELETE_CODE_PEPPER=PEPPER)
SECRETS_SEEN = []          # alles, was nie in einem Log stehen darf (nie ausgeben)
HASH_RE = re.compile(r'^dc1\$([0-9a-f]{8})\$([0-9a-f]{32})\$([0-9a-f]{64})$')


def key_id(pepper):
    if not pepper: return '00000000'
    k = hmac.new(pepper.encode(), b'm2dc key id', hashlib.sha256).digest()[:4].hex()
    return k if k != '00000000' else '00000001'


def py_hash(pepper, login, code, salt=None):
    """unabhaengige Umsetzung des Formats (Documents/db.md 4b)"""
    salt = salt if salt is not None else secrets.token_bytes(16)
    mac = hmac.new(pepper.encode(), b'm2dc1\0' + login.lower().encode() + b'\0' + salt + code.encode(), hashlib.sha256).hexdigest()
    return 'dc1$%s$%s$%s' % (key_id(pepper), salt.hex(), mac)


def py_verify(stored, pepper, login, code):
    m = HASH_RE.match(stored or '')
    if not m: return False
    return hmac.compare_digest(py_hash(pepper if m.group(1) != '00000000' else '', login, code, bytes.fromhex(m.group(2))), stored)


def acc_row(login):
    r = sql("SELECT id, social_id, IFNULL(delete_code_hash, 'NULL'), status FROM account.account WHERE login='%s'" % login)
    return r.split('\t') if r else None


def register(login, pw, mail):
    a = m.Conn(m2t.AUTH_PORT); a.handshake()
    SECRETS_SEEN.append(pw)
    a.send(C('ACCOUNT_REGISTER'), m.cstr(login, 31) + m.cstr(pw, 17) + m.cstr(mail, 65) + m.cstr('de', 8))
    h, p, _ = a.wait({G('ACCOUNT_REGISTER_RESULT'), G('LOGIN_FAILURE')}, 30); a.close()
    if h != G('ACCOUNT_REGISTER_RESULT'): return None, None, len(p)
    res, code = struct.unpack_from('<BI', p, 4)
    return res, '%07d' % code, len(p)


def new_account(login, pw, social_id, code_hash):
    """Konto per pwhash (Argon2id) anlegen, danach Loeschcode-Spalten fuer den Test setzen"""
    r = subprocess.run([PWHASH, '--sql', login, '--stdin', '--delete-code', '0000000'], input=pw + '\n',
                       capture_output=True, text=True, env=ENV)
    assert r.returncode == 0 and r.stdout.startswith('INSERT INTO account'), r.returncode
    m2t.sql(r.stdout, db='account')
    sql("UPDATE account.account SET social_id='%s', delete_code_hash=%s WHERE login='%s'"
        % (social_id, "'%s'" % code_hash if code_hash else 'NULL', login))
    SECRETS_SEEN.append(pw)


def session(login, pw, slot=0, charname=None):
    """Login, ggf. Reich waehlen und Charakter auf slot anlegen; liefert die Verbindung in der Charakterauswahl"""
    k = auth(login, pw); c, p = login2(login, k, m2t.CORE1)
    sz = m.L['TSimplePlayer']; base = m.L['TPacketGCLoginSuccess.players']
    slots = [struct.unpack_from('<I', p, base + i * sz)[0] for i in range(4)]
    if not any(slots):
        c.send(C('EMPIRE'), bytes([1])); c.wait({G('EMPIRE')})
    if charname:
        c.send(C('CHARACTER_CREATE'), bytes([slot]) + m.cstr(charname, 65) + struct.pack('<HBBBBB', 0, 0, 0, 0, 0, 0))
        h, p, _ = c.wait({G('PLAYER_CREATE_FAILURE'), G('PLAYER_CREATE_SUCCESS')})
        assert h == G('PLAYER_CREATE_SUCCESS'), 'create %s failed' % charname
    return c


def delete(c, code, slot=0, wait=5):
    time.sleep(1.1)   # Kern: hoechstens eine Loeschanfrage je Sekunde und Konto
    c.send(C('CHARACTER_DELETE'), bytes([slot]) + m.cstr(code, 8))
    pk, closed = collect(c, wait, lambda h, p: h in (G('PLAYER_DELETE_SUCCESS'), G('PLAYER_DELETE_WRONG_SOCIAL_ID')))
    hs = [h for h, p in pk]
    return 'ok' if G('PLAYER_DELETE_SUCCESS') in hs else 'wrong' if G('PLAYER_DELETE_WRONG_SOCIAL_ID') in hs else 'none'


def wrong_codes(code, n):
    out = []
    for w in ('1234567', '7654321', '1111111', '2222222', '3333333', '4444444', '5555555', '6666666'):
        if w != code and len(out) < n: out.append(w)
    return out


sql('CREATE TABLE IF NOT EXISTS player.player_deleted LIKE player.player')   # wie g05/t16
check('Pepper der Testlaufzeit vorhanden (secrets.json, db.txt/game.txt)', len(PEPPER) >= 32, '')
SECRETS_SEEN.append(PEPPER)
KID = key_id(PEPPER)
r = subprocess.run([PWHASH, '--key-id'], capture_output=True, text=True, env=ENV)
check('pwhash --key-id = Python-Schluessel-ID', r.returncode == 0 and r.stdout.strip() == KID, (r.returncode, r.stdout.strip(), KID))
check('db syslog nennt dieselbe Schluessel-ID', '[G-11] delete codes: HMAC-SHA-256 with DELETE_CODE_PEPPER (key id %s)' % KID in syslog('db'), '')
check('Auth syslog nennt dieselbe Schluessel-ID', 'ACCOUNT_REGISTER: delete codes hashed with DELETE_CODE_PEPPER (key id %s, must match db)' % KID in syslog('auth'), '')
check('keine SECURITY WARNING zu DELETE_CODE_PEPPER (db, Auth)', 'DELETE_CODE_PEPPER is not set' not in syserr('db') + syserr('auth'), '')

# --- 1. Registrierung ueber den Client: Code einmal im Ergebnis, in der DB nur der Hash
REG = 'g11creg1'; REG_PW = 'G11c' + secrets.token_hex(4) + 'x9'
res, CODE_REG, plen = register(REG, REG_PW, 'g11creg1@example.org')
check('Registrierung: Ergebnis OK (0) mit 7-stelligem Code, Paket 9 Byte', res == 0 and plen == 9 and re.fullmatch(r'\d{7}', CODE_REG or '') is not None, (res, plen))
SECRETS_SEEN.append(CODE_REG or 'x')
row = acc_row(REG)
check('DB: social_id leer, delete_code_hash im Format dc1$<id>$<salz>$<mac> (110 Zeichen)', row and row[1] == '' and HASH_RE.match(row[2]) is not None and len(row[2]) == 110, (row[1:2], len(row[2]) if row else 0))
check('DB: Schluessel-ID des Hashes = Pepper der Laufzeit', row and row[2].split('$')[1] == KID, '')
check('DB: Hash passt zum gemeldeten Code (unabhaengig mit Python-hmac nachgerechnet)', row and py_verify(row[2], PEPPER, REG, CODE_REG), '')
check('DB: Hash passt nicht zu einem anderen Code und nicht zu einem anderen Login', row and not py_verify(row[2], PEPPER, REG, wrong_codes(CODE_REG, 1)[0]) and not py_verify(row[2], PEPPER, REG + 'x', CODE_REG), '')
plain = sql("SELECT COUNT(*) FROM account.account WHERE login='%s' AND (social_id LIKE '%%%s%%' OR delete_code_hash LIKE '%%%s%%')" % (REG, CODE_REG, CODE_REG))
check('DB: Klartext-Code steht in keiner Spalte des Kontos', plain == '0', plain)
check('Konto UNCONF, Mail-Warteschlange verify', row and row[3] == 'UNCONF' and sql("SELECT COUNT(*) FROM account.account_mail_queue WHERE account_id=%s AND type='verify'" % row[0]) == '1', '')
r = subprocess.run([PWHASH, '--confirm', REG], capture_output=True, text=True)
for line in r.stdout.strip().split('\n'): m2t.sql(line, db='account')
check('pwhash --confirm -> Status OK', acc_row(REG)[3] == 'OK', '')

c = session(REG, REG_PW, 0, 'KiG11cR')
W = wrong_codes(CODE_REG, 2)
check('registriertes Konto: falscher Code -> abgelehnt', delete(c, W[0]) == 'wrong', '')
check('registriertes Konto: richtiger Code -> geloescht', delete(c, CODE_REG) == 'ok', '')
check('registriertes Konto: Hash unveraendert (kein Upgrade noetig)', acc_row(REG)[2] == row[2], '')
c.close()
T_REG = time.time()

# --- 2. Altbestand: Klartext in social_id (13 Ziffern, Code = letzte 7) -> beim ersten richtigen Loeschen umgestellt
LEG = 'g11cleg1'; LEG_PW = 'G11l' + secrets.token_hex(4) + 'x9'
LEG_SOCIAL = '98765' + ''.join(secrets.choice('0123456789') for _ in range(8)); LEG_CODE = LEG_SOCIAL[-7:]
SECRETS_SEEN.append(LEG_CODE)
new_account(LEG, LEG_PW, LEG_SOCIAL, None)
c = session(LEG, LEG_PW, 0, 'KiG11cL')
check('Altbestand: falscher Code -> abgelehnt, Klartext bleibt', delete(c, wrong_codes(LEG_CODE, 1)[0]) == 'wrong' and acc_row(LEG)[1] == LEG_SOCIAL, '')
check('Altbestand: richtiger Code (letzte 7 Ziffern) -> geloescht', delete(c, LEG_CODE) == 'ok', '')
c.close(); time.sleep(1.5)
row = acc_row(LEG)
check('Altbestand: danach social_id leer und Hash mit aktuellem Pepper', row[1] == '' and HASH_RE.match(row[2]) is not None and row[2].split('$')[1] == KID, (row[1] == '', row[2][:13]))
check('Altbestand: Hash passt zum bisherigen Code', py_verify(row[2], PEPPER, LEG, LEG_CODE), '')
check('db syslog: "delete code converted to a hash (plaintext)" ohne Wert', 'account %s: delete code converted to a hash (plaintext)' % row[0] in syslog('db'), '')

# --- 3. Hash ohne Pepper (z. B. pwhash ohne Pepper erzeugt) -> umgestellt
NOP = 'g11cnop1'; NOP_PW = 'G11n' + secrets.token_hex(4) + 'x9'; NOP_CODE = '%07d' % secrets.randbelow(10 ** 7)
SECRETS_SEEN.append(NOP_CODE)
new_account(NOP, NOP_PW, '', py_hash('', NOP, NOP_CODE))
c = session(NOP, NOP_PW, 0, 'KiG11cN')
check('ohne Pepper gespeichert: richtiger Code -> geloescht', delete(c, NOP_CODE) == 'ok', '')
c.close(); time.sleep(1.5)
row = acc_row(NOP)
check('ohne Pepper gespeichert: danach Schluessel-ID des Peppers, Code gilt weiter', row[2].split('$')[1] == KID and py_verify(row[2], PEPPER, NOP, NOP_CODE), row[2][:13])

# --- 4. Hash mit fremdem Pepper: nicht pruefbar, zaehlt nicht als Fehlversuch (6 Versuche > Grenze 5)
OTH = 'g11coth1'; OTH_PW = 'G11o' + secrets.token_hex(4) + 'x9'; OTH_CODE = '%07d' % secrets.randbelow(10 ** 7)
other = 'g11c-other-test-pepper-' + secrets.token_hex(8)
SECRETS_SEEN += [OTH_CODE, other]
new_account(OTH, OTH_PW, '', py_hash(other, OTH, OTH_CODE))
oid = acc_row(OTH)[0]
c = session(OTH, OTH_PW, 0, 'KiG11cO')
rs = [delete(c, OTH_CODE if i % 2 else wrong_codes(OTH_CODE, 1)[0]) for i in range(6)]
check('fremder Pepper: alle 6 Versuche abgelehnt, Verbindung bleibt (keine Sperre)', all(x == 'wrong' for x in rs), rs)
check('fremder Pepper: keine Sperre in db (secret_lock leer)', sql('SELECT COUNT(*) FROM player.secret_lock WHERE account_id=%s' % oid) == '0', '')
check('fremder Pepper: syserr db "hashed with another DELETE_CODE_PEPPER (key id ..., configured %s)"' % KID,
      'account %s: delete code was hashed with another DELETE_CODE_PEPPER (key id %s, configured %s) - not checked' % (oid, key_id(other), KID) in syserr('db'), '')
c.close()

# --- 5. pwhash --reset-delete-code fuer das registrierte Konto
r = subprocess.run([PWHASH, '--reset-delete-code', REG], capture_output=True, text=True, env=ENV)
mm = re.search(r'\(nur jetzt sichtbar[^)]*\): (\d{7})$', r.stderr.strip())
NEW_CODE = mm.group(1) if mm else ''
SECRETS_SEEN.append(NEW_CODE or 'x')
check('pwhash --reset-delete-code: Code nur auf stderr, stdout nur UPDATE mit Hash',
      r.returncode == 0 and NEW_CODE and NEW_CODE not in r.stdout and r.stdout.startswith("UPDATE account SET delete_code_hash='dc1$%s$" % KID), r.returncode)
m2t.sql(r.stdout, db='account')
time.sleep(max(0, 31 - (time.time() - T_REG)))   # db: hoechstens ein neuer Charakter je 30 s und Konto
c = session(REG, REG_PW, 1, 'KiG11cS')
check('nach Reset: alter Code -> abgelehnt', NEW_CODE != CODE_REG and delete(c, CODE_REG, 1) == 'wrong', '')
check('nach Reset: neuer Code -> geloescht', delete(c, NEW_CODE, 1) == 'ok', '')
c.close()

# --- 6. Logs: keine Codes, Hashes, Passwoerter, Pepper
time.sleep(1)
hashes = [x for x in sql("SELECT IFNULL(GROUP_CONCAT(delete_code_hash SEPARATOR ' '), '') FROM account.account WHERE login LIKE 'g11c%'").split(' ') if x]
logs = ''.join(syslog(p) + syserr(p) for p in ('db', 'auth', 'channel1/core1'))
leaks = [i for i, s in enumerate(SECRETS_SEEN) if s and s in logs]
check('keine Codes/Passwoerter/Pepper in syslog/syserr (db, Auth, Kern 1)', not leaks, leaks)
check('keine Hashes (MAC-Teil) in syslog/syserr', not any(h.split('$')[-1] in logs for h in hashes), '')
check('kein "social_id" in den Logs', 'social_id' not in logs, '')
summary()
