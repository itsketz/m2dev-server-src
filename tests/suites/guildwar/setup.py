#!/usr/bin/env python3
"""[B4-02] (Server gestoppt) Zwei Gilden fuer den Gildenkrieg anlegen: B402A (Meister KiTest, GM) und B402B (Meister
KiEmp2), je ein Mitglied, Leiterpunkte > 0; beide Figuren nebeneinander auf Karte 1. Gilden-Tabellen stammen aus der
Testdatenbank, fixture.sh restore stellt sie fuer die naechste Gruppe wieder her."""
import m2t

def sql(q): return m2t.sql(q, 'player')

pa, pb = (int(sql("SELECT id FROM player WHERE name='%s'" % n)) for n in ('KiTest', 'KiEmp2'))
sql("UPDATE player SET map_index=1, x=469416, y=964200 WHERE id=%d" % pa)
sql("UPDATE player SET map_index=1, x=469700, y=964200 WHERE id=%d" % pb)
for gid, name, pid in ((101, 'B402A', pa), (102, 'B402B', pb)):
    sql("DELETE FROM guild_member WHERE guild_id=%d OR pid=%d" % (gid, pid))
    sql("REPLACE INTO guild (id, name, sp, master, level, exp, skill_point, skill, ladder_point, gold) "
        "VALUES (%d, '%s', 1000, %d, 1, 0, 0, REPEAT(CHAR(0), 12), 20000, 0)" % (gid, name, pid))
    sql("REPLACE INTO guild_grade (guild_id, grade, name, auth) VALUES (%d, 1, 'Leader', "
        "'ADD_MEMBER,REMOVE_MEMEBER,NOTICE,USE_SKILL')" % gid)
    sql("INSERT INTO guild_member (pid, guild_id, grade, is_general, offer) VALUES (%d, %d, 1, 0, 0)" % (pid, gid))
print('Gilden B402A/B402B angelegt')
