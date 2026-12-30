#!/usr/bin/env python3
"""[B4-07] (Server gestoppt) Gilden aus guildwar/setup.py, aber Meister B (KiEmp2) steht auf Karte 21 (Kern 2)
und bekommt den GM-Rang GOD (hoechster Rang unter IMPLEMENTOR). Dazu eine noch offene Kriegsreservierung 902 (in einer
Stunde; die db laedt sie beim Start) mit zwei Wetten, Kriegspreis 1000 und Gildenkasse je 5000. Ein ueber '/war'
angelegter Krieg waere nach 10 s schon im Wartezustand (LOCALE english)."""
import os, runpy
import m2t

runpy.run_path(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'setup.py'), run_name='__main__')
m2t.sql("UPDATE player SET map_index=21, x=52333, y=166366 WHERE name='KiEmp2'")	# Imperium 2, Karte 21 (Kern 2)
m2t.sql("UPDATE guild SET gold=5000 WHERE id IN (101, 102)")
m2t.sql("DELETE FROM guild_war_reservation WHERE guild1=101 AND guild2=102")
m2t.sql("DELETE FROM guild_war_bet WHERE war_id=902")
m2t.sql("DELETE FROM item_award WHERE login LIKE 'b407%'")
m2t.sql("INSERT INTO guild_war_reservation (id, guild1, guild2, time, type, warprice, initscore, started, winner, "
        "bet_from, bet_to) VALUES (902, 101, 102, DATE_ADD(NOW(), INTERVAL 1 HOUR), 1, 1000, 0, 0, -1, 300, 500)")
m2t.sql("INSERT INTO guild_war_bet (war_id, login, gold, guild) VALUES (902, 'b407a', 300, 101), (902, 'b407b', 500, 102)")
login = m2t.accounts()[1]['login']
m2t.sql("DELETE FROM gmlist WHERE mAccount='%s'" % login, 'common')
m2t.sql("INSERT INTO gmlist (mAccount, mName, mContactIP, mServerIP, mAuthority) VALUES ('%s', 'KiEmp2', '', 'ALL', 'GOD')"
        % login, 'common')
print('Reservierung 902 mit 2 Wetten angelegt, KiEmp2 ist GM (GOD)')
