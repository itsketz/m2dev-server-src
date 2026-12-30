#!/usr/bin/env python3
"""[B4-02] Gildenkrieg anmelden bei SQL-Fehler: die db darf beim Lesen der Mitgliederzahl/-stufe nicht abstuerzen.
Meister A erklaert mit '/war B402B 1' den Krieg, Meister B nimmt mit '/war B402A 1' an -> WAIT_START -> db
CGuildManager::ReserveWar. Die Abfragen scheitern, weil guild_member waehrenddessen umbenannt ist (nur
Testdatenbank, am Ende immer zurueck). Vorbereitung: setup.py. eventflag guild_war_test: keine 8 Mitglieder noetig."""
import re, time
import m2t
from wlib import *

TABLE, AWAY = 'guild_member', 'guild_member_b402'
A, B = 101, 102

def logtext(name):
    with open(m2t.logfile('db', name), errors='replace') as f: return f.read()
def wait_for(cond, secs=10):
    end = time.time() + secs
    while time.time() < end:
        if cond(): return True
        time.sleep(0.5)
    return False
def declares(): return logtext('syslog.log').count('GuildWar: AddDeclare(')
def reservations():
    return m2t.sql('SELECT guild1, guild2, type FROM guild_war_reservation WHERE guild1=%d AND guild2=%d' % (A, B))
def powers():
    """{gid: (alv, mc)} aus der letzten Berechnung im db-Log"""
    return {int(g): (int(alv), int(mc)) for g, alv, mc in
            re.findall(r'GuildWar: (\d+) lvp -?\d+ rkp -?\d+ alv (-?\d+) mc (-?\d+) power', logtext('syslog.log'))}
CANCEL_MASTER = ('The guild war has been cancelled.', 'Der Gildenkrieg wurde abgebrochen.')
def cancel_msg(ch, n0): return any(t in c for c in ch.chats[n0:] for t in CANCEL_MASTER)
def declare(name):
    n = declares()
    a.cmd('/war B402B 1', 1.5); b.pump(1.0)
    ok = wait_for(lambda: declares() > n, 5)
    rec(name, ok)
    return ok

a = W(0); a.pump(0.5)
b = W(1); b.pump(0.5)
a.cmd('/eventflag guild_war_test 1', 1.0)

if declare('D1 Kriegserklaerung bei der db'):
    m2t.sql('RENAME TABLE %s TO %s' % (TABLE, AWAY))
    na, nb = len(a.chats), len(b.chats)
    try:
        b.cmd('/war B402A 1', 2.5); a.pump(1.0)
        rec('F1 SQL-Fehler Mitgliederstufe gemeldet', wait_for(lambda: 'GetAverageGuildMemberLevel: query failed' in logtext('syserr.log')))
        rec('F2 SQL-Fehler Mitgliederzahl gemeldet', wait_for(lambda: 'GetGuildMemberCount: query failed' in logtext('syserr.log'), 3))
        time.sleep(1)
        rec('F3 db laeuft weiter', m2t.alive('db'), '' if m2t.alive('db') else 'db beendet')
    finally:
        m2t.sql('RENAME TABLE %s TO %s' % (AWAY, TABLE))

    if m2t.alive('db'):
        rec('F4 keine Kriegsreservierung angelegt', reservations() == '', repr(reservations()))
        rec('F5 keine Staerke mit Ersatzwerten berechnet', powers() == {}, repr(powers()))
        # [B4-03] Absage: beide Meister bekommen die Meldung, die Erklaerung ist auch im Kern weg
        rec('K1 Meister A erhaelt die Absage', cancel_msg(a, na), repr(a.chats[na:]))
        rec('K2 Meister B erhaelt die Absage', cancel_msg(b, nb), repr(b.chats[nb:]))
        n = declares()
        b.cmd('/war B402A 1', 2.5); a.pump(1.0)
        d = logtext('syslog.log')
        rec('K3 Erklaerung im Kern geloescht: B erklaert neu statt anzunehmen', declares() == n + 1
            and reservations() == '', repr((declares() - n, reservations())))
        a.cmd('/nowar B402B', 1.5); b.pump(1.0)	# [B4-03] diese neue Erklaerung von B wieder ablehnen
        # 0 Mitglieder sind ein gueltiges Ergebnis (AVG = NULL, COUNT = 0): Gilde B ohne Zeile in guild_member
        m2t.sql('DELETE FROM guild_member WHERE guild_id=%d' % B)
        a.pump(0.5); b.pump(0.5)
        declare('D2 neue Kriegserklaerung von A')
        b.cmd('/war B402A 1', 2.5); a.pump(1.0)
        rec('R1 erneute Annahme nach behobenem Fehler: Reservierung angelegt', wait_for(lambda: reservations() == '%d\t%d\t1' % (A, B)), repr(reservations()))
        p = powers()
        rec('R2 Werte wie bisher (A: Stufe 30, 1 Mitglied; B ohne Mitglieder: 0/0)', p == {A: (30, 1), B: (0, 0)}, repr(p))
        rec('R3 db laeuft am Ende', m2t.alive('db'))
summary()
