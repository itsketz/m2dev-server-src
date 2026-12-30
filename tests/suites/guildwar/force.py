#!/usr/bin/env python3
"""[B4-07] Notfall-Absage /gwforcecancel (Vorbereitung: guildwar/setup_force.py, 2 Kerne).
A = Meister der Gilde 101 und GM IMPLEMENTOR auf Kern 1, B = Meister der Gilde 102 und GM GOD auf Kern 2.
Teil 1: beim db-Start geladene Reservierung 902 mit Wetten (Rechte, Vorschau, 60-s-Frist, Ausfuehren, Erstattung).
Teil 2: wartender Krieg (Kern 1 fuehrt die Kriegskarte 110). Teil 3: laufender Krieg bleibt unberuehrt."""
import time
import m2t
from wlib import *

A, B = 101, 102
CANCEL_MASTER = ('The guild war has been cancelled.', 'Der Gildenkrieg wurde abgebrochen.')

def logtext(proc, name='syslog.log'):
    with open(m2t.logfile(proc, name), errors='replace') as f: return f.read()
def dblog(): return logtext('db')
def wait_for(cond, secs=10, step=0.3):
    end = time.time() + secs
    while time.time() < end:
        if cond(): return True
        time.sleep(step)
    return False
def row(wid): return m2t.sql('SELECT started, winner FROM guild_war_reservation WHERE id=%d' % wid)
def open_war():
    """id der zuletzt angelegten Reservierung (0 = keine)"""
    return int(m2t.sql('SELECT IFNULL(MAX(id),0) FROM guild_war_reservation WHERE guild1=%d AND guild2=%d' % (A, B)))
def awards(): return m2t.sql("SELECT login, COUNT(*), SUM(socket0) FROM item_award WHERE login LIKE 'b407%' GROUP BY login "
                             "ORDER BY login")
def gold(): return m2t.sql('SELECT gold FROM guild WHERE id IN (101, 102) ORDER BY id')
def said(ch, n0, *texts): return any(t in c for c in ch.chats[n0:] for t in texts)
def both(): a.pump(0.3); b.pump(0.3)
def untouched(): return row(902) == '0\t-1' and awards() == '' and gold() == '5000\n5000'
def force(ch, args, secs=1.5):
    n = len(ch.chats)
    ch.cmd('/gwforcecancel %d %d %s' % (A, B, args), secs)
    return n
def new_war():
    """A erklaert, B nimmt an -> neue Reservierung; Rueckgabe deren id (0 = fehlgeschlagen)"""
    old = open_war(); n = dblog().count('GuildWar: AddDeclare(')
    a.cmd('/war B402B 1', 1.0); b.pump(0.5)
    if not wait_for(lambda: dblog().count('GuildWar: AddDeclare(') > n, 5): return 0
    b.cmd('/war B402A 1', 0.5)
    wait_for(lambda: open_war() > old, 5, 0.1)
    return open_war() if open_war() > old else 0

a = W(0); a.pump(0.5)
b = W(1, port=m2t.CORE2); b.pump(0.5)
a.cmd('/eventflag guild_war_test 1', 1.0)

# Teil 1: reservierter Krieg
rec('S1 Reservierung 902 auf beiden Kernen bekannt', all('Guild::ReserveWar' in logtext('channel1/core%d' % i) for i in (1, 2)))
nb = force(b, 'Testgrund GOD')
rec('P1 GM GOD: Befehl nicht verfuegbar', not said(b, nb, '[gwforcecancel]') and 'ForceCancel' not in dblog(),
    repr(b.chats[nb:]))
nb = len(b.chats); b.cmd('/gwforcecance %d %d x' % (A, B), 1.0)
rec('P2 GM GOD: auch abgekuerzt nicht', not said(b, nb, '[gwforcecancel]') and 'ForceCancel' not in dblog())
b.cmd('/gwcancel %d %d' % (A, B), 2.0); a.pump(0.5)
rec('P3 /gwcancel unveraendert: Reservierung bleibt', untouched(), repr((row(902), awards(), gold())))
na = force(a, '')
rec('I1 ohne Grund nur Hilfe', said(a, na, 'Usage: /gwforcecancel') and untouched())
na = force(a, 'confirm')
rec('I2 confirm ohne Vorschau aendert nichts', said(a, na, 'no valid preview') and untouched(), repr(a.chats[na:]))
na = force(a, 'Testgrund Frist')
rec('V1 Vorschau nennt Krieg, Wetten und Preis', said(a, na, 'war #902 (reserved): B402A (101) vs B402B (102)')
    and said(a, na, '2 bets: 300 gold on B402A, 500 gold on B402B; war price 1000')
    and said(a, na, '/gwforcecancel 101 102 confirm'), repr(a.chats[na:]))
rec('V2 nach der Vorschau nichts geaendert', untouched(), repr((row(902), awards(), gold())))
for _ in range(31): time.sleep(2); both()
na = force(a, 'confirm')
rec('V3 confirm nach mehr als 60 s aendert nichts', said(a, na, 'no valid preview') and untouched(), repr(a.chats[na:]))
force(a, 'Testgrund Notfall 902')
na, nb = len(a.chats), len(b.chats)
force(a, 'confirm', 2.5); b.pump(1.0)
rec('C1 GM erhaelt die Ausfuehrung', said(a, na, 'war cancelled, bets and war price refunded'), repr(a.chats[na:]))
rec('C2 Reservierung in der db abgesagt', wait_for(lambda: row(902) == '1\t0'), repr(row(902)))
rec('C3 Wetten genau einmal erstattet', wait_for(lambda: awards() == 'b407a\t1\t300\nb407b\t1\t500'), repr(awards()))
rec('C4 Kriegspreis an beide Gilden erstattet', wait_for(lambda: gold() == '6000\n6000'), repr(gold()))
rec('C5 Meister A (Kern 1) erhaelt die Absage', said(a, na, *CANCEL_MASTER), repr(a.chats[na:]))
rec('C6 Meister B (Kern 2) erhaelt die Absage', said(b, nb, *CANCEL_MASTER), repr(b.chats[nb:]))
rec('C7 Reservierung auf beiden Kernen entfernt',
    all('ReserveWarDelete 902' in logtext('channel1/core%d' % i) for i in (1, 2)))
err = logtext('db', 'syserr.log')
rec('L1 db-syserr mit GM, Betraegen und Grund', 'FORCE CANCEL by GM KiTest' in err and
    'refunded 2 bets (300 gold on 101, 500 gold on 102), war price 1000 per guild, reason: Testgrund Notfall 902' in err)
rec('L2 Kern-syserr', 'gwforcecancel DONE war=902' in logtext('channel1/core1', 'syserr.log'))
log = m2t.sql("SELECT username, command FROM command_log WHERE command LIKE 'gwforcecancel DONE%'", 'log')
rec('L3 genau ein GM-Log-Eintrag', len(log.splitlines()) == 1 and log.startswith('KiTest\t') and
    'refund1=300 refund2=500 warprice=1000 reason=Testgrund Notfall 902' in log, repr(log))
na = force(a, 'confirm')
rec('C8 erneutes confirm: kein Krieg, nichts doppelt', said(a, na, 'no reserved or waiting war') and gold() == '6000\n6000'
    and awards() == 'b407a\t1\t300\nb407b\t1\t500', repr(a.chats[na:]))

# Teil 2: wartender Krieg (neue Erklaerung geht nur, wenn die Kerne den alten Zustand entfernt haben)
wid = new_war()
rec('W1 danach neue Erklaerung und Reservierung moeglich', wid > 902, repr(wid))
starts = dblog().count('GUILD sending start of wait start war')
rec('W2 Krieg ist wartend', wait_for(lambda: row(wid) == '1\t-1', 45, 0.1), repr(row(wid)))
na, nb = len(a.chats), len(b.chats)
force(a, 'Testgrund wartend', 0.7)
force(a, 'confirm', 1.5); b.pump(1.0)
rec('W3 Vorschau zeigt wartenden Krieg', said(a, na, 'war #%d (waiting)' % wid), repr(a.chats[na:]))
rec('W4 abgesagt', said(a, na, 'war cancelled') and wait_for(lambda: row(wid) == '1\t0'), repr((row(wid), a.chats[na:])))
rec('W5 beide Meister erhalten die Absage', said(a, na, *CANCEL_MASTER) and said(b, nb, *CANCEL_MASTER))
for _ in range(10): time.sleep(2); both()
core1 = logtext('channel1/core1')
rec('W6a Kriegskarte des wartenden Kriegs beendet und entfernt', 'WarMap::SetEnded' in core1 and 'WarMap::DestroyWarMap' in core1)
rec('W6 Krieg startet nicht', dblog().count('GUILD sending start of wait start war') == starts)
rec('W7 Kriegspreis 0: Kassen unveraendert', gold() == '6000\n6000', repr(gold()))

# [B4-09] Vorschau in der Reservierungsphase, confirm erst 20 s spaeter: das 30-s-Fenster reicht dafuer
wid = new_war()
force(a, 'Testgrund spaet')
for _ in range(10): time.sleep(2); both()
na = force(a, 'confirm', 1.5)
rec('W8 confirm 20 s nach der Vorschau: reserviert abgesagt', wid > 902 and said(a, na, 'war cancelled')
    and wait_for(lambda: row(wid) == '1\t0'), repr((row(wid), a.chats[na:])))

# Teil 3: laufender Krieg
wid = new_war()
rec('R1 weiterer Krieg reserviert', wid > 902, repr(wid))
rec('R2 Krieg laeuft', wait_for(lambda: dblog().count('GUILD sending start of wait start war') > starts, 50), '')
both(); na = force(a, 'Testgrund laufend')
rec('R3 laufender Krieg: nichts geaendert', said(a, na, 'already running') and row(wid) == '1\t-1', repr(a.chats[na:]))
na = len(a.chats); a.cmd('/gwlist', 1.0)
rec('R4 Krieg laeuft weiter', said(a, na, 'B402A') and said(a, na, 'B402B'), repr(a.chats[na:]))
# die Karte des laufenden Kriegs ohne Spieler beendet sich selbst; vor dem Server-Stopp abbauen lassen (sonst Exit-Rest)
for _ in range(60):
    if logtext('channel1/core1').count('WarMap::DestroyWarMap') >= 2: break
    time.sleep(2); both()
rec('R5 db und Kerne laufen', m2t.alive('db') and m2t.alive('channel1_core1') and m2t.alive('channel1_core2'))
summary()
