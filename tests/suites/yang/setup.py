#!/usr/bin/env python3
"""[B4-12] (Server gestoppt, nach guildwar/setup.py) Beide Figuren (Gildenmeister, Stufe 30) auf das freie Grundstueck 1
(Karte 1, sql/player.sql `land`) stellen, damit die Quest guild_building dessen Preis nennt."""
import m2t

for name, x in (('KiTest', 431100), ('KiEmp2', 431300)):
    m2t.sql("UPDATE player SET level=30, map_index=1, x=%d, y=907500 WHERE name='%s'" % (x, name), 'player')
print('KiTest/KiEmp2 auf Grundstueck 1')
