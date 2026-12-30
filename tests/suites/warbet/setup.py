#!/usr/bin/env python3
"""[B4-06] (Server gestoppt, nach guildwar/setup.py) Gildenkasse 5000 fuer B402A/B402B, eine beim Absturz "laufende"
Kriegsreservierung (started=1, winner=-1) mit einer Wette ueber 777 und guild_war_bet wegbenannt: die db kann beim
Start die Wetten nicht lesen. fixture.sh restore stellt die Tabellen fuer die naechste Gruppe wieder her."""
import m2t

m2t.sql("UPDATE guild SET gold=5000 WHERE id IN (101, 102)")
m2t.sql("DELETE FROM guild_war_bet WHERE war_id=901")
m2t.sql("REPLACE INTO guild_war_reservation (id, guild1, guild2, time, type, started, winner) "
        "VALUES (901, 101, 102, DATE_ADD(NOW(), INTERVAL 1 HOUR), 1, 1, -1)")
m2t.sql("INSERT INTO guild_war_bet (war_id, login, gold, guild) VALUES (901, 'b406bet', 777, 101)")
m2t.sql("DROP TABLE IF EXISTS guild_war_bet_b406")
m2t.sql("RENAME TABLE guild_war_bet TO guild_war_bet_b406")
print('Reservierung 901 mit Wette angelegt, guild_war_bet wegbenannt')
