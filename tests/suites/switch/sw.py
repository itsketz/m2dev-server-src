#!/usr/bin/env python3
"""[2b-17] Charakterwechsel per /phase_select (wie der echte Client: net.ExitGame -> Chat "/phase_select",
GC::PHASE(SELECT) abwarten, dann CG::CHARACTER_SELECT). [R2-15] im Repo (tests/suites).
Aufruf: sw.py [szenario ...]  (ab, aa, dbl, persist, twice, second, dcsel)"""
import importlib.util, json, struct, time, sys, socket, subprocess
import m2t
import m2client as m
HD = m.HD
G = lambda n: HD['GC::' + n]; C = lambda n: HD['CG::' + n]
acc = m2t.acc()
PHASE_SELECT = 3; POINT_GOLD = 11
RES = []

def say(s): print(s, flush=True)
def check(name, ok, info=''):
    RES.append((name, ok)); say('%s %s %s' % ('PASS' if ok else 'FAIL', name, info))

def sql(q):
    return m2t.sql(q, db=None)

def drain(c, secs, want=None):
    end = time.time() + secs; seen = {}
    while time.time() < end:
        try: h, p = c.recv(max(0.05, end - time.time()))
        except (TimeoutError, socket.timeout): break
        except (ConnectionError, OSError): seen['closed'] = [1]; break
        seen.setdefault(h, []).append(p)
        if want is not None and h == want: return seen
    return seen

def auth(login, pw):
    a = m.Conn(m2t.AUTH_PORT); a.handshake()
    a.send(C('LOGIN3'), m.cstr(login, 31) + m.cstr(pw, 17))
    h, p, _ = a.wait({G('AUTH_SUCCESS'), G('LOGIN_FAILURE')}); a.close()
    if h != G('AUTH_SUCCESS'): return None, p[4:].split(b'\0')[0].decode()
    return struct.unpack_from('<I', p, 4)[0], 'OK'

def login2(login, key, port=m2t.CORE1):
    c = m.Conn(port); c.handshake()
    c.send(C('LOGIN2'), m.cstr(login, 31) + struct.pack('<I', key))
    h, p, _ = c.wait({G('LOGIN_SUCCESS4'), G('LOGIN_FAILURE')})
    if h != G('LOGIN_SUCCESS4'):
        return c, None, p[4:].split(b'\0')[0].decode()
    base = m.L['TPacketGCLoginSuccess.players']; sz = m.L['TSimplePlayer']; no = m.L['TSimplePlayer.szName']
    slots = [(struct.unpack_from('<I', p, base + i * sz)[0], p[base + i * sz + no: base + i * sz + no + 25].split(b'\0')[0].decode()) for i in range(4)]
    return c, slots, 'OK'

def select(c, idx, timeout=8):
    """CG::CHARACTER_SELECT -> MAIN_CHARACTER, dann wie der Client CLIENT_VERSION + ENTERGAME; liefert Punkte."""
    c.send(C('CHARACTER_SELECT'), bytes([idx]))
    s = drain(c, timeout, G('MAIN_CHARACTER'))
    if G('MAIN_CHARACTER') not in s: return None
    c.send(C('CLIENT_VERSION'), m.cstr('metin2client.exe', 33) + m.cstr('1215955205', 33)); c.send(C('ENTERGAME'))
    s2 = drain(c, 3)
    for k, v in s2.items(): s.setdefault(k, []).extend(v)
    return s

def gold_of(s):
    if G('PLAYER_POINTS') not in s: return None
    return struct.unpack_from('<i', s[G('PLAYER_POINTS')][-1], 4 + 4 * POINT_GOLD)[0]

def phase_select(c, wait=15):
    c.send(C('CHAT'), bytes([0]) + b'/phase_select\0')
    end = time.time() + wait
    while time.time() < end:
        s = drain(c, end - time.time(), G('PHASE'))
        if 'closed' in s: return False
        if G('PHASE') in s and s[G('PHASE')][-1][4] == PHASE_SELECT: return True
    return False

def start():
    key, st = auth(acc[0], acc[1]); assert key, st
    c, slots, st = login2(acc[0], key); assert slots, st
    return key, c, slots

def ensure_two(c, slots):
    if not slots[1][0]:
        c.send(C('CHARACTER_CREATE'), bytes([1]) + m.cstr('KiSwB', 65) + struct.pack('<HBBBBB', 0, 0, 0, 0, 0, 0))
        h, p, _ = c.wait({G('PLAYER_CREATE_SUCCESS'), G('PLAYER_CREATE_FAILURE')})
        say('slot1 angelegt: %s' % (h == G('PLAYER_CREATE_SUCCESS')))
        return False
    return True

def sc_ab():
    key, c, slots = start(); say('slots %s' % [(p, n) for p, n in slots[:2]])
    if not ensure_two(c, slots): c.close(); key, c, slots = start()
    s = select(c, 0); check('ab: A geladen', s is not None)
    check('ab: /phase_select -> PHASE_SELECT', phase_select(c))
    s = select(c, 1); check('ab: danach B geladen', s is not None)
    if s is not None:
        check('ab: B -> select', phase_select(c))
        s = select(c, 0); check('ab: danach wieder A geladen', s is not None)
    c.close(); time.sleep(1)

def sc_aa():
    key, c, slots = start()
    s = select(c, 0); g0 = gold_of(s)
    check('aa: /phase_select', phase_select(c))
    s = select(c, 0); check('aa: A->select->A geladen', s is not None, 'gold %s/%s' % (g0, gold_of(s) if s else None))
    c.close(); time.sleep(1)

def sc_persist():
    key, c, slots = start(); pidA, nameA = slots[0]
    s = select(c, 0); g0 = gold_of(s)
    nitems0 = len(s.get(G('ITEM_SET'), []))
    c.send(C('CHAT'), bytes([0]) + ('/set %s gold 1234' % nameA).encode() + b'\0'); drain(c, 1.5)
    c.send(C('CHAT'), bytes([0]) + b'/item 27001\0'); drain(c, 1.5)   # Trank, stapelbar
    db_items_before = sql("select count(*), ifnull(sum(count),0) from player.item where owner_id=%d and window in ('INVENTORY','EQUIPMENT')" % pidA)
    check('persist: /phase_select', phase_select(c, 15))
    time.sleep(1.0)
    db_gold = sql('select gold from player.player where id=%d' % pidA)
    db_items = sql("select count(*), ifnull(sum(count),0) from player.item where owner_id=%d and window in ('INVENTORY','EQUIPMENT')" % pidA)
    say('  gold vorher %s, erwartet %s, DB nach Wechsel %s; Items DB vor Wechsel %s, nach Wechsel %s' % (g0, g0 + 1234, db_gold, db_items_before, db_items))
    check('persist: Gold sofort in DB (Flush bei Wechsel)', db_gold == str(g0 + 1234))
    s = select(c, 1); check('persist: B geladen', s is not None)
    phase_select(c)
    s = select(c, 0); g1 = gold_of(s) if s else None
    check('persist: A wieder geladen, Gold aus Cache = vorher+1234', s is not None and g1 == g0 + 1234, '%s' % g1)
    nitems1 = len(s.get(G('ITEM_SET'), [])) if s else -1
    say('  ITEM_SET beim Laden: vorher %d, nachher %d' % (nitems0, nitems1))
    # zuruecksetzen
    c.send(C('CHAT'), bytes([0]) + ('/set %s gold -1234' % nameA).encode() + b'\0'); drain(c, 1.5)
    c.close(); time.sleep(2)

def sc_twice():
    """schneller Doppelwechsel: A -> select -> B -> sofort select -> A"""
    key, c, slots = start()
    select(c, 0); ok1 = phase_select(c); s = select(c, 1)
    ok2 = phase_select(c, 15); s2 = select(c, 0)
    check('twice: A->B->A schnell', ok1 and s is not None and ok2 and s2 is not None)
    c.close(); time.sleep(1)

def sc_dbl():
    """zweimal CHARACTER_SELECT direkt hintereinander nach Rueckkehr in die Auswahl: genau ein Charakter"""
    key, c, slots = start()
    select(c, 0); phase_select(c)
    c.send(C('CHARACTER_SELECT'), bytes([1])); c.send(C('CHARACTER_SELECT'), bytes([0]))
    s = drain(c, 6)
    n = len(s.get(G('MAIN_CHARACTER'), []))
    check('dbl: doppeltes CHARACTER_SELECT -> genau 1 MAIN_CHARACTER', n == 1, 'n=%d closed=%s' % (n, 'closed' in s))
    c.close(); time.sleep(2)

def sc_second():
    """zweite Anmeldung desselben Kontos waehrend Auswahl bzw. Spiel (Verhalten dokumentieren)"""
    key, c, slots = start()
    select(c, 0); phase_select(c)
    k2, st = auth(acc[0], acc[1])
    r = 'auth: %s' % st
    if k2:
        c2, sl2, st2 = login2(acc[0], k2); r += ', login2: %s' % st2; c2.close()
    s = drain(c, 3); r += ', erste Verbindung %s' % ('getrennt' if 'closed' in s else 'offen')
    say('second (in Auswahl): ' + r); RES.append(('second-select: ' + r, None))
    if 'closed' not in s:
        s = select(c, 0); r = 'erste Verbindung waehlt danach A: %s' % ('ok' if s is not None else 'kein MAIN_CHARACTER')
        k3, st = auth(acc[0], acc[1]); r += ', auth im Spiel: %s' % st
        if k3:
            c3, sl3, st3 = login2(acc[0], k3); r += ', login2: %s' % st3; c3.close()
        s = drain(c, 3); r += ', erste Verbindung %s' % ('getrennt' if 'closed' in s else 'offen')
        say('second (im Spiel): ' + r); RES.append(('second-game: ' + r, None))
    c.close(); time.sleep(3)

def sc_dcsel():
    """Trennen in der Auswahl, danach normale Anmeldung"""
    key, c, slots = start(); select(c, 0); phase_select(c); c.close(); time.sleep(3)
    key, c, slots = start(); s = select(c, 1)
    check('dcsel: nach Trennen in Auswahl neu anmelden + B laden', s is not None)
    c.close(); time.sleep(1)

def sc_second2():
    """zweite Anmeldung waehrend der Charakter im Spiel ist"""
    key, c, slots = start(); select(c, 0)
    k2, st = auth(acc[0], acc[1]); r = 'auth: %s' % st
    if k2:
        c2, sl2, st2 = login2(acc[0], k2); r += ', login2: %s' % st2; c2.close()
    s = drain(c, 8); r += ', erste Verbindung %s' % ('getrennt' if 'closed' in s else 'offen')
    say('second (im Spiel): ' + r); RES.append(('second-game: ' + r, None))
    c.close(); time.sleep(3)
    key, c, slots = start(); s = select(c, 0)
    check('second2: danach normale Anmeldung + A laden', s is not None); c.close(); time.sleep(1)

ALL = {'second2': sc_second2, 'ab': sc_ab, 'aa': sc_aa, 'persist': sc_persist, 'twice': sc_twice, 'dbl': sc_dbl, 'second': sc_second, 'dcsel': sc_dcsel}
for n in (sys.argv[1:] or ['ab', 'aa', 'persist', 'twice', 'dbl', 'dcsel', 'second']):
    try: ALL[n]()
    except Exception as e: check(n + ': Ausnahme', False, repr(e))
print('ERGEBNIS: %d PASS, %d FAIL' % (sum(1 for _, o in RES if o is True), sum(1 for _, o in RES if o is False)))
