#!/usr/bin/env python3
"""[R2-15] Test-Charaktere ueber das Spielprotokoll anlegen und einmal ins Spiel schicken (Server laufen, Konten aus setup_db.py).

Je Konto: Imperium waehlen, Charaktere auf die vorgesehenen Plaetze anlegen (Krieger, Werte 0) - so legt
der Server alle Startzeilen selbst an wie bei einem echten Client. Danach (Server gestoppt) setzt
fixture.sh die Startpositionen/Stufe per SQL und sichert den Stand als Ausgangszustand der Suiten.
"""
import struct, sys, time
import m2t, m2client as m

H = m.H


def auth(a):
    c = m.Conn(m2t.AUTH_PORT); c.handshake()
    c.send(H('CG::LOGIN3'), m.cstr(a['login'], m.L['LOGIN_MAX_LEN'] + 1) + m.cstr(a['password'], m.L['PASSWD_MAX_LEN'] + 1))
    h, p, _ = c.wait({H('GC::AUTH_SUCCESS'), H('GC::LOGIN_FAILURE')}); c.close()
    if h != H('GC::AUTH_SUCCESS'): sys.exit('Anmeldung %s fehlgeschlagen' % a['login'])
    return struct.unpack_from('<I', p, 4)[0]


def login2(a, key, port):
    for i in range(15):   # eine vorige Sitzung meldet sich asynchron ueber die db ab ("ALREADY")
        c = m.Conn(port); c.handshake()
        c.send(H('CG::LOGIN2'), m.cstr(a['login'], m.L['LOGIN_MAX_LEN'] + 1) + struct.pack('<I', key))
        h, p, _ = c.wait({H('GC::LOGIN_SUCCESS4'), H('GC::LOGIN_FAILURE')})
        if h == H('GC::LOGIN_SUCCESS4'):
            c.login_packet = p
            return c
        c.close()
        if p[4:].split(b'\0')[0] != b'ALREADY' or i == 14:
            raise RuntimeError('Kern-Anmeldung %s: %s' % (a['login'], p[4:].split(b'\0')[0]))
        time.sleep(1.0)


def create_all():
    for a in m2t.accounts():
        if not a['chars']: continue
        key = auth(a)
        c = login2(a, key, m2t.CORE1)
        c.send(H('CG::EMPIRE'), bytes([a['empire']])); c.wait({H('GC::EMPIRE')})
        for ch in a['chars']:
            time.sleep(1.5)   # wie ein echter Client: db verarbeitet PLAYER_CREATE nacheinander (sonst Fehlschlag)
            c.send(H('CG::CHARACTER_CREATE'), bytes([ch['slot']]) + m.cstr(ch['name'], m.L['CHARACTER_NAME_MAX_LEN'] + 1)
                   + struct.pack('<HBBBBB', 0, 0, 0, 0, 0, 0))
            h, p, _ = c.wait({H('GC::PLAYER_CREATE_SUCCESS'), H('GC::PLAYER_CREATE_FAILURE')})
            if h != H('GC::PLAYER_CREATE_SUCCESS'): sys.exit('Charakter %s nicht angelegt' % ch['name'])
            print('Charakter angelegt: %s (Konto %s, Platz %d, Imperium %d)' % (ch['name'], a['login'], ch['slot'], a['empire']))
        # Einmal ins Spiel: Erst-Login-Quests (z. B. Startgegenstaende) laufen jetzt und nicht mitten in einer Suite.
        # Wie der echte Client an den Kern aus dem Login-Paket (Imperium 2 startet auf Karte 21 = Kern 2).
        slot = a['chars'][0]['slot']
        c.close(); key = auth(a)
        c = login2(a, key, m2t.CORE1)
        p = c.login_packet
        port = struct.unpack_from('<H', p, m.L['TPacketGCLoginSuccess.players'] + slot * m.L['TSimplePlayer'] + m.L['TSimplePlayer.wPort'])[0]
        if port != m2t.CORE1:
            c.close(); c = login2(a, key, port)
        c.send(H('CG::CHARACTER_SELECT'), bytes([slot])); c.wait({H('GC::MAIN_CHARACTER')})
        c.send(H('CG::CLIENT_VERSION'), m.cstr('metin2client.exe', 33) + m.cstr('1215955205', 33)); c.send(H('CG::ENTERGAME'))
        end = time.time() + 8
        try:
            while time.time() < end:
                try: c.recv(max(0.1, end - time.time()))
                except TimeoutError: pass
        except (ConnectionError, OSError): pass
        c.close()
        print('Erster Spielbesuch: %s' % a['chars'][0]['name'])


if __name__ == '__main__':
    create_all()
