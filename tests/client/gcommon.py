"""Gemeinsame Helfer fuer die G-Fix-Tests (auf Basis flow2b). [R2-15] im Repo, Pfade/Konten aus m2t."""
import json, struct, time, sys, socket, subprocess
import m2t
import m2client as m
HD = m.HD
G = lambda n: HD['GC::' + n]; C = lambda n: HD['CG::' + n]
acc = m2t.acc()
RES = []
def check(name, ok, info=''):
    RES.append(ok); print(('OK   ' if ok else 'FAIL ') + name + ('' if ok else '  -- ' + str(info)[:300]), flush=True)

def auth(login, pw):
    a = m.Conn(m2t.AUTH_PORT); a.handshake()
    a.send(C('LOGIN3'), m.cstr(login, 31) + m.cstr(pw, 17))
    h, p, _ = a.wait({G('AUTH_SUCCESS'), G('LOGIN_FAILURE')}); a.close()
    if h != G('AUTH_SUCCESS'): raise RuntimeError('auth failure ' + p[4:].split(b'\0')[0].decode())
    return struct.unpack_from('<I', p, 4)[0]

def login2(login, key, port):
    c = m.Conn(port); c.handshake()
    c.send(C('LOGIN2'), m.cstr(login, 31) + struct.pack('<I', key))
    h, p, _ = c.wait({G('LOGIN_SUCCESS4'), G('LOGIN_FAILURE')})
    if h != G('LOGIN_SUCCESS4'): raise RuntimeError('login2 failure ' + p[4:].split(b'\0')[0].decode())
    return c, p

def enter(login, key, port, index=0):
    c, _ = login2(login, key, port)
    c.send(C('CHARACTER_SELECT'), bytes([index]))
    h, p, _ = c.wait({G('MAIN_CHARACTER')})
    vid = struct.unpack_from('<I', p, 4)[0]; x, y = struct.unpack_from('<ii', p, m.L['TPacketGCMainCharacter.lx'])
    c.send(C('CLIENT_VERSION'), m.cstr('metin2client.exe', 33) + m.cstr('1215955205', 33)); c.send(C('ENTERGAME'))
    return c, vid, x, y

def cmd(c, text): c.send(C('CHAT'), bytes([0]) + text.encode() + b'\0')

def collect(c, secs, until=None):
    """alle Pakete; liefert (liste (h,p), geschlossen?)"""
    end = time.time() + secs; out = []; closed = False
    while time.time() < end:
        try: h, p = c.recv(max(0.05, end - time.time()))
        except (TimeoutError, socket.timeout): break
        except (ConnectionError, OSError, EOFError, RuntimeError): closed = True; break
        if h is None: closed = True; break
        out.append((h, p))
        if until and until(h, p): break
    return out, closed

def texts(pk):
    return [p[10:].split(b'\0')[0].decode('utf-8', 'replace') for (h, p) in pk if h == G('CHAT')]

def sql(q):
    return m2t.sql(q, db=None)

def com_select():
    return int(sql("SHOW GLOBAL STATUS LIKE 'Com_select'").split()[1])

def syslog(core='channel1/core1'):
    return open(m2t.logfile(core, 'syslog.log'), errors='replace').read()
def syserr(core='channel1/core1'):
    return open(m2t.logfile(core, 'syserr.log'), errors='replace').read()

def summary():
    print('ERGEBNIS: %d/%d OK' % (sum(RES), len(RES)), flush=True)
    sys.exit(0 if all(RES) else 1)
