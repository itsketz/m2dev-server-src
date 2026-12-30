#!/usr/bin/env python3
"""[B4-08] (Server gestoppt) Gilden aus guildwar/setup.py plus B408C/B408D und zwei offene Kriegsreservierungen (911:
101 gegen 102, 912: 103 gegen 104) mit derselben Startzeit in 45 s. Die db laedt sie beim Start; beide gehen im selben
Takt in den Wartezustand und muessen im selben Takt starten."""
import os, runpy
import m2t

runpy.run_path(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'setup.py'), run_name='__main__')
for gid, name in ((103, 'B408C'), (104, 'B408D')):
    m2t.sql("REPLACE INTO guild (id, name, sp, master, level, exp, skill_point, skill, ladder_point, gold) "
            "VALUES (%d, '%s', 1000, 0, 1, 0, 0, REPEAT(CHAR(0), 12), 20000, 0)" % (gid, name))
m2t.sql("DELETE FROM guild_war_reservation WHERE guild1 IN (101, 103)")
m2t.sql("DELETE FROM guild_war_bet WHERE war_id IN (911, 912)")
m2t.sql("INSERT INTO guild_war_reservation (id, guild1, guild2, time, type, warprice, initscore, started, winner) VALUES "
        "(911, 101, 102, DATE_ADD(NOW(), INTERVAL 45 SECOND), 1, 0, 0, 0, -1), "
        "(912, 103, 104, DATE_ADD(NOW(), INTERVAL 45 SECOND), 1, 0, 0, 0, -1)")
print('Reservierungen 911 und 912 mit gleicher Startzeit angelegt')
