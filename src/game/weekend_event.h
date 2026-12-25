#pragma once

// [F-08] Automatische Wochenend-Events (Projektinhaber 25.12.2026):
// Fr/Sa/So je drei Phasen nach deutscher Uhrzeit (Europe/Berlin, Sommerzeit beruecksichtigt):
//   18:00-20:00  doppelter Drop nur von Feldbossen
//   20:00-22:00  doppelter Drop nur von Dungeon-Endbossen
//   22:00-24:00  doppelter Drop nur von Metinsteinen auf Farm-Karten
// Kein EXP-/Yang-Bonus in diesen Phasen (Grundbonus [2a-21] bleibt wie er ist).
//
// "Doppelter Drop": Stirbt ein passendes Monster waehrend seiner Phase, wird sein normaler
// Item-Drop-Wurf (alle Quellen von ITEM_MANAGER::CreateDropItem: allgemeine Drops nach Rang,
// drop_item_group, mob_drop_item, Stufen-Drops, Handschuh-Gruppe, etc_drop_item, Metin-Stein-Drop,
// Pferdebuch, Quest-/Spezial-Drops) WEEKEND_DROP_MULT-mal unabhaengig ausgefuehrt (Standard 2 =
// ein zusaetzlicher Wurf). Yang, Lotto-Eintrag und die nur fuer Korea aktiven Sonderdrops einmal.
//
// Konfiguration (conf/game.txt, CONFIG je Kern ueberschreibt; Pruefung beim Start, bei Fehler
// bleibt die Funktion auf diesem Kern aus und syserr nennt den Schluessel):
//   WEEKEND_EVENTS: 1                       1 = an, 0 = aus
//   WEEKEND_DAYS: fri sat sun               Wochentage (mon..sun oder mo di mi do fr sa so)
//   WEEKEND_PHASES: 18:00-20:00 fieldboss, 20:00-22:00 dungeonboss, 22:00-24:00 metin
//   WEEKEND_TIMEZONE: berlin                berlin (Standard, unabhaengig von der Server-Zeitzone) | local | utc
//   WEEKEND_DROP_MULT: 2                    Anzahl Drop-Wuerfe je Kill in der Phase (1..10)
//   WEEKEND_FIELDBOSS_MAP_INDICES: ...      Karten fuer "fieldboss"
//   WEEKEND_FARM_MAP_INDICES: ...           Karten fuer "metin"
//   WEEKEND_DUNGEON_BOSS_VNUMS: ...         Mob-Vnums fuer "dungeonboss"
// Standardlisten siehe weekend_event.cpp (s_szDefault...).
//
// GM-Befehl /weekend (GOD): status | start <fieldboss|dungeonboss|metin> [minuten] | stop | auto
// (wirkt nur auf dem Kern, auf dem er eingegeben wird; nach Neustart wieder Zeitplan).

#include <string>

bool WeekendEvent_ParseConfigToken(const char* c_pszToken, const char* c_pszValue);

// Nach dem Einlesen von game.txt und CONFIG: alle Werte pruefen, Ergebnis loggen
void WeekendEvent_Init();

// Einmal je Sekunde aus heartbeat(): Phasenwechsel erkennen, ankuendigen, Anzeige senden
void WeekendEvent_Update();

// Anzahl Drop-Wuerfe fuer diesen Kill (1 = normal)
int WeekendEvent_GetDropRolls(LPCHARACTER pkVictim);

// Eintrag fuer BonusInfo ("wkdrop:<typ>:<prozent>:<rest_s>") an rstEvents anhaengen, wenn aktiv
void WeekendEvent_AppendInfo(std::string& rstEvents);

// GM-Befehl
void WeekendEvent_Command(LPCHARACTER ch, const char* c_pszArgument);
