# Laufzeittests (`tests/`) – `[R2-15]`

Funktions-, Regressions-, Dupe- und Fuzz-Tests gegen echte Serverprozesse (`db`, Auth, Kerne) mit einer
**Wegwerf-Datenbank**. Vorher lagen sie nur in `/tmp` der Arbeitsumgebung (Run2check `[R2-15]`); jetzt sind sie
hier, laufen lokal mit einem Befehl und in der CI (Job `linux-asan`, `.github/workflows/main.yml`).

Im Repo steht **kein** Passwort und kein Schlüssel. Konten, SQL-Benutzer, Admin-Passwort, Löschcodes und der
Lager-Passwort-Pepper (`SAFEBOX_PASSWORD_PEPPER` der Test-`db.txt`, `[G-11]`) und der Loeschcode-Pepper
(`DELETE_CODE_PEPPER` der Test-`db.txt`/`game.txt`, `[G-11]` Teil 3) werden bei jeder Einrichtung zufällig erzeugt und nur im Arbeitsordner (`$M2T_WORK/secrets/secrets.json`, 0600) abgelegt.

## Aufbau

```
tests/
  run.sh             Einstieg (setzt die Umgebung, ruft run.py)
  run.py             Gruppen/Suiten, Ablauf, Auswertung (Liste: run.sh --list)
  unit/              Unit-Tests ohne Server (run.sh: ASan+UBSan; laeuft bei ci und all mit) – [B7-01]/[B7-03] cube_material, [B4-08] pq_pop, [B4-18] quest_text, [G-11] delete_code (Testvektor wie Website)
  harness/           Laufzeit aus Repo-Pfaden aufbauen und betreiben
    env.sh           alle Pfade/Ports/Sanitizer-Optionen (M2T_*), wird von allen Skripten geladen
    db.sh            Test-MariaDB: eigener mariadbd mit Wegwerf-Datenordner (local) oder vorhandener Server (external)
    setup_db.py      Schema aus m2dev-server sql/, Migrationen registrieren, SQL-Benutzer, Testkonten (Argon2id ueber pwhash), GM-Eintrag
    runtime.py       Laufzeit wie install.py unter $M2T_WORK/rt: Programme, conf (SQL-Zeilen durch Testwerte ersetzt), Quests mit qc uebersetzt
    gen_layout.py    Paket-Layout fuer den Python-Client aus den aktuellen Headern (packet_headers.h, packet_info.cpp)
    setup_chars.py   Test-Charaktere ueber das Spielprotokoll anlegen, einmal ins Spiel
    fixture.sh       Ausgangszustand sichern/wiederherstellen (jede Gruppe startet damit)
    srv.sh           db/Auth/Kerne starten und stoppen (PID-Dateien, SIGTERM -> LeakSanitizer-Bericht)
    check_san.py     ASan/UBSan/LSan-Berichte je Gruppe auswerten
    lsan.supp        klassifizierte Exit-Reste [R2-06]
  client/            Python-Testclient (eine Kopie statt der verstreuten Versionen in /tmp)
    m2t.py           Umgebung: Ports (+M2T_PORT_OFFSET), Konten, SQL, PID/kill -9
    m2client.py      Protokoll (XChaCha20-Strom, Schluesseltausch, Login, Spiel), Sonden
    qlib.py f03lib.py wlib.py flib.py gcommon.py   Sitzungshelfer (Quest-Dialoge, Inventar/Lager, Won, Schnellleiste, G-Fix)
  suites/            die Tests, nach Thema (basic, fuzz, admin, dupe, trade, won, inventory, shop, pricelist, guildwar, warbet, dbboot, delete, dbleak, secret, switch, yang)
  packets/           Paketgroessen Server <-> Client (compare_sizes.py) und Client-Rahmenpruefung (run_dispatch.sh)
```

## Voraussetzungen (lokal, Linux)

- Checkouts nebeneinander: `m2dev-server-src`, `m2dev-server` (Branch `ki`), fuer `packets/` zusaetzlich `m2dev-client-src`.
- Build mit Sanitizern, z. B.:
  ```sh
  F="-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize=vptr,function,alignment"
  cmake -S . -B build-asan -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
        "-DCMAKE_C_FLAGS=$F" "-DCMAKE_CXX_FLAGS=$F" "-DCMAKE_EXE_LINKER_FLAGS=-fsanitize=address,undefined"
  ninja -C build-asan game db qc pwhash
  ```
  (ein normaler Release-Build geht auch, dann ohne Sanitizer-Pruefung)
- Pakete: `mariadb-server` (fuer `mariadbd`/`mariadb-install-db`), `mariadb-client`, `python3` (>= 3.10), `libsodium`, `clang++`.
- Speicher: ein ASan-Kern braucht ~0,8–1 GB; die meisten Gruppen starten nur 1 Kern, `basic`/`switch`/`secret` 2, `netguard`/`admin` 3.

## Ausfuehren

```sh
export M2T_BIN=$PWD/build-asan/bin M2T_BUILD=$PWD/build-asan
tests/run.sh --setup ci      # alles neu einrichten (DB, Laufzeit, Charaktere) + CI-Auswahl
tests/run.sh trade dupe      # einzelne Gruppen (Einrichtung bleibt)
tests/run.sh f18_main        # einzelne Suite (Gruppe wird mit ihr allein gestartet)
tests/run.sh all             # alle Gruppen
tests/run.sh --list          # Gruppen/Suiten mit Kurzbeschreibung
tests/run.sh --stop          # Testserver und Test-MariaDB beenden
```

Wichtige Variablen (alle mit Standardwert, siehe `harness/env.sh`): `M2T_BIN`, `M2T_DATA` (m2dev-server),
`M2T_WORK` (Arbeitsordner, Standard `tests/.work`, nie einchecken), `M2T_PORT_OFFSET` (alle Server-Ports
verschieben, z. B. 500, wenn schon ein anderer Server laeuft), `M2T_DB_MODE=local|external`,
`M2T_LSAN_REPORT_ONLY=1` (Leaks nur melden).

Ergebnis: `$M2T_WORK/logs/summary.txt` (je Suite PASS/FAIL und Dauer), `sanitizer_summary.txt`, je Gruppe ein Ordner
mit den Ausgaben der Suiten, Kopien der `syserr.log` und den Sanitizer-Berichten. Exit 0 nur, wenn alles PASS ist
und kein Sanitizer-Fund auftrat.

## Ablauf einer Gruppe

Ausgangszustand wiederherstellen (`fixture.sh restore`) -> ggf. Vorbereitung (z. B. Inventar per SQL fuellen) ->
CONFIG-Aenderungen der Gruppe -> Server starten -> Suiten nacheinander -> Server mit SIGTERM stoppen ->
`syserr.log` sichern -> Sanitizer-Berichte pruefen. Jede Suite bekommt eine **eigene Quelladresse** aus
`127.0.1.0/24` (`M2T_CLIENT_IP`), weil NETGUARD Verbindungsrate, Login-Fehlversuche und Sperren je IP zaehlt;
so sperrt eine Suite die naechste nicht, die Schutzfunktionen bleiben aktiv.

## Gruppen und Suiten

| Gruppe | Suiten | Prueft | Erwartung |
|---|---|---|---|
| `basic` (CI) | `smoke`, `flow2b`, `actions` | volle Sitzung, 7 Sonden mit kaputten Rahmen, Kartenwechsel ueber Kerne, Charakter anlegen ohne/mit Imperium, 60+ GM-Befehle mit Rahmenpruefung | Sitzung lebt, jede kaputte Sonde getrennt, keine Rahmenfehler |
| `fuzz` (CI) | `fuzz_handshake`, `fuzz_auth`, `fuzz_login`, `fuzz_game` | Zufallspakete aller CG-Kopfnummern je Phase (20/20/20/45 s) | Server lebt, jede Phase hat Sitzungen > 0 (auch `game`) |
| `netguard` | `t2d` | [2d] Verbindungs-/Paket-/Byte-Fluten, Handshake-/Phasen-Zeitlimits, P2P-Absender (braucht root fuer `ip addr add`, sonst SKIP), Admin-Zeilen am Spielport, Quest-Antworten, Login-Spam | `ERGEBNIS: n/n OK` |
| `admin` | `tadmin` | [2d-12] Admin-Port: Passwort, Befehle, Leerlauf/Verbindungs-/Ratengrenzen, nur 127.0.0.1 | `ERGEBNIS: n/n OK` |
| `dupe` (CI) | `f03_dup` | [F-03] Item-/Gold-/Laden-Pakete doppelt in einem TCP-Segment | nichts entsteht |
| `trade` (CI), `trade_full`, `trade_k9` | `f18_main`, `f18_full`, `f18_k9` | [F-18] Handel 4 x 6, Mehrfeld-Gegenstaende, volles Inventar, kill -9 nach Abschluss | `FAIL: []` |
| `won` (CI), `won_trade`, `won_shop` | `f15_ta`, `f15_tb`, `f15_tc`, `f15_td` | [F-15] Won: Punkte, Umtausch, Handel, Privatladen mit Steuer, kill -9 | `FAIL: []` |
| `inventory` (CI), `inventory_full` | `f16_full_a`, `f16_full_b` | [F-16] 4 Inventarseiten, volle Seiten | `FAIL: []` |
| `shop` (CI) | `b1_myshop` | [R2-01]/[R2-04] Privatladen: kaputte `CG::MYSHOP`-Eintraege (Anzahl, `display_pos`, Inventarfeld, Preise) abgelehnt, Kern lebt; 40 Sorten + Preisliste gespeichert/wiedergegeben (von B1; Modus `restore` braucht einen `db`-Neustart und laeuft nur von Hand) | `FAIL: []` |
| `pricelist` (CI) | `b4_pricelist` | [B4-01] Preisliste laden bei SQL-Fehler (`myshop_pricelist` waehrenddessen umbenannt, am Ende zurueck): `LOAD_FOR_UPDATE` verwirft, `LOAD` sendet leere Liste, nichts Leeres im Cache, gespeicherte Preise bleiben; `pl.py update`/`load` von Hand | `FAIL: []` |
| `guildwar` (CI) | `b4_guildwar` | [B4-02] Gildenkrieg anmelden (`/war … 1` und Annahme) bei SQL-Fehler (`guild_member` waehrenddessen umbenannt, am Ende zurueck): `db` laeuft weiter, `syserr` je Abfrage, keine Reservierung; [B4-03] beide Meister erhalten die Absage und die Erklaerung ist auch im Kern weg; neue Erklaerung + Annahme legt sie an, Stufe/Mitgliederzahl im `db`-Log (auch Gilde ohne Mitglieder: 0/0). Vorbereitung `guildwar/setup.py` (zwei Gilden), Eventflag `guild_war_test` | `FAIL: []` |
| `gwforce` (CI) | `b4_gwforce` | [B4-07] Notfall-Absage `/gwforcecancel` (2 Kerne, Kern 1 mit Kriegskarte 110; Vorbereitung `guildwar/setup_force.py`: Reservierung mit Wetten, Meister B ist GM `GOD` auf Kern 2): nur `IMPLEMENTOR`, `/gwcancel` unveraendert, Vorschau/`confirm`/60-s-Frist, Erstattung genau einmal, beide Meister und Kerne, GM-Log; wartender Krieg; [B4-09] `confirm` 20 s nach der Vorschau; laufender Krieg unberuehrt (~6 min) | `FAIL: []` |
| `gwwait` (CI) | `b4_gwwait` | [B4-08] Zwei beim `db`-Start geladene Reservierungen mit gleicher Startzeit (`guildwar/setup_wait.py`) warten gleichzeitig; beide Kriege starten genau einmal | `FAIL: []` |
| `gwtime` (CI) | `b4_gwtime` | [B4-09] `/war` + Annahme: 30 s Reservierung (+-2, auch in der DB-Spalte `time`), Wetten ueber den NPC 11001 sofort und nach ~26 s, danach kein Angebot mehr; 5 s Warten (+-2), Start; [B4-10] Wettdialog mit englischem und deutschem Spieler: keine woertlichen `%d`/`%s`, Kriegsliste und Betragsknoepfe wie erwartet; [B4-11] Gildenwahl zeigt beide Gilden + Abbrechen, Satz mit beiden Gilden und Handicap, Knopf 1/2 wettet auf Gilde 1/2, Abbrechen wettet nicht (~1 min) | `FAIL: []` |
| `yang` (CI) | `b4_yang`, `b4_gmquery`, `b4_counter`, `b4_questtext`, `b4_racedestroy` | [B4-12] Vorbereitung `guildwar/setup.py` + `yang/setup.py`: Grundstueckspreis (`guild_building`), Preise bei `christmas_santa` ([B4-14]: Santa in der Welt ohne UBSan-Fund), GM-Abfrage `guild_manage`, Jagdauftrag `levelup` (Zielknoepfe, Yang in der Belohnungszeile) mit englischem und deutschem Spieler ohne woertliche `%s`/`%d`; [B4-13] GM `KiTest` fragt `guild_manage` ueber `KiEmp2` ab: Austritt/Aufloesung vor 1 Tag mit Wartezeit, Restzeit ([B4-16] ganze Stunden aufgerundet, eigene Zeile; en/de); [B4-15] Zaehlername (`GC::QUEST_INFO`) und Dialog von `event_flame_dungeon_open`, `main_quest_lv90`/`98`, `dragon_soul` ohne woertliche Platzhalter (en/de), "50 Specimens"; [B4-18] Textfelder in `GC::QUEST_INFO` (langer Titel/Zaehler, kurzer Zaehler, en/de): Nullbyte, dahinter nur Nullen, gueltiges UTF-8; [B4-17] `/xmas_santa 0` mit zwei Santas: beide werden aufgeschoben geloescht (`FlushPendingDestroy size 2` im syslog) | `FAIL: []` |
| `warbet` (CI) | `b4_warbet` | [B4-06] Vorbereitung `guildwar/setup.py` + `warbet/setup.py` (Reservierung mit Wette, `guild_war_bet` wegbenannt): beim Start keine Abrechnung ohne lesbare Wetten; Kriegsgeld nach fehlgeschlagenem INSERT zurueck (nachgebildeter Kern sendet `GD::GUILD_WAR` mit Preis 1000); nach `db`-Neustart Wette erstattet | `FAIL: []` |
| `dbboot` (CI) | `b4_gmnull` | [B4-05] `gmlist`-Zeile mit `mAuthority = NULL` (Vorbereitung `dbboot/setup.py`): `db` laeuft beim Boot des Kerns weiter, `syserr`-Zeile, uebrige GMs geladen | `FAIL: []` |
| `delete` (CI) | `g16_delete`, `g05_deletecode`, `g11c_deletehash` | [G-16] Loeschen mit Archiv, [G-05] Loeschcode-Sperre; [G-11] Teil 3: Registrierung ueber das Spielprotokoll liefert den Code einmal, in der DB nur `delete_code_hash` (mit Python-hmac nachgerechnet, Schluessel-ID wie db/Auth/`pwhash --key-id`), Loeschen falsch/richtig, Klartext-Altbestand (`social_id`, 13 Ziffern) und Hash ohne Pepper beim ersten richtigen Loeschen umgestellt, fremder Pepper zaehlt nicht, `pwhash --reset-delete-code`, keine Codes/Hashes/Pepper in den Logs | `ERGEBNIS: n/n OK` |
| `dbleak` (CI) | `db_leaks` | [R2-05]/[G-16a] Speicherwege der `db`: Item-Award laden, in der Mall abholen, `DELETE_AWARDID`; `LOGIN_BY_KEY` mit SQL-Fehler; Kern mit `kill -9` beendet, waehrend Anfragen in der Warteschlange stehen | `ERGEBNIS: n/n OK`, kein Leak |
| `secret` (CI) | `b5_secret` | [R2-02]/[G-11] Lager-Passwort: Klartext-Altbestand -> Hash beim ersten richtigen Eingeben, Aendern exakt, Mall/Lager mit demselben Passwort, leeres Passwort bleibt leer; Sperre: 4 Fehler auf Kern 1 + 1 auf Kern 2 (Lager-Passwort und Loeschcode), gesperrt auf beiden Kernen, Ablauf; Neustart des Servers: Sperre bleibt (`secret_lock`), Hash prueft weiter; kein Klartext/Pepper in DB und Logs. CONFIG der Gruppe: `SAFEBOX_PASSWORD_BLOCK_TIME 300`, `_CHANGE_INTERVAL 2`, `DELETE_CODE_BLOCK_TIME 30` | `ERGEBNIS: n/n OK` |
| `switch` | `n6_switch` | [2b-17] Charakterwechsel, doppelte Auswahl, Speichern | nur PASS-Zeilen |

`ci` = `basic fuzz dupe trade won inventory shop pricelist guildwar gwforce gwwait gwtime yang warbet dbboot delete dbleak secret` (CI-Job, ~35 min inkl. Build, Zeitlimit 55 min; `secret` ~4 min, `gwforce` ~5 min). Die uebrigen Gruppen laufen lokal
mit `tests/run.sh all` (Dauer lokal ~30–40 min).

## Sanitizer

`env.sh` setzt `ASAN_OPTIONS` (Bericht in Dateien, `halt_on_error=1`, LeakSanitizer an), `UBSAN_OPTIONS`
und `LSAN_OPTIONS=suppressions=tests/harness/lsan.supp`. `check_san.py` zaehlt je Gruppe
`ERROR: AddressSanitizer`, `runtime error:` (UBSan) und nicht unterdrueckte `ERROR: LeakSanitizer`.
`lsan.supp` enthaelt nur die in Run 2 klassifizierten Exit-Reste ([R2-06]: Cube/Blend, Login-Schluessel,
Login-Daten/Logout-Liste/Item-Cache der beim Beenden noch angemeldeten Spieler). Die echten Leaks [R2-05] und
[G-16a] sind behoben und nicht mehr unterdrueckt; die Gruppen `delete` und `dbleak` loesen diese Wege in der CI aus.
**Wer einen Exit-Rest behebt, loescht die Zeile** – dann prueft die CI, dass der Leak weg ist.

## Paketgroessen (`tests/packets`)

- `compare_sizes.py [client-src]`: alle gleichnamigen `TPacketCG*`/`TPacketGC*`-Typen beider Seiten, `sizeof` aus
  den aktuellen Headern; bekannte, gepruefte Unterschiede in `size_baseline.txt` (4, mit Begruendung). Neuer
  Unterschied -> Exit 1.
- `run_dispatch.sh [client-src]`: [2b-10]-Testgeruest der Client-Rahmenpruefung (`PacketLengthGuard.h`,
  `RingBuffer.h`, `PacketReadLimit.h` aus dem Client), gcc + clang mit ASan/UBSan, Erwartung `321 bestanden, 0 Fehler`.

## Neue Suite hinzufuegen

Skript unter `suites/<thema>/` (importiert `m2t`, `m2client` bzw. die Helfer aus `client/`, Ports/Konten nur ueber
`m2t`, nie feste Pfade), Ergebniszeilen mit `PASS`/`FAIL` oder `ERGEBNIS: n/m OK`, Eintrag in `GROUPS` in `run.py`
(Zeitlimit, Pflicht-Regex `need`). Braucht die Suite einen besonderen DB-Zustand: Vorbereitungsskript als
`before=` der Gruppe (laeuft bei gestopptem Server nach `fixture.sh restore`).

## Noch nicht uebernommen (Stand 29.12.2026, TODO `[R2-15a]`)

Aus der alten Arbeitsumgebung, brauchen eigene Vorbereitung: `[F-05a]` `t05a.py` / `[F-05b]` `t05b.py` (Registrierung,
Rate-Limits, Mail-Warteschlange), `[F-04a]`/`[F-04b]` Sprachtests (Test-Quest `f04b_test.quest`, ueber `M2T_EXTRA_QUESTS`
moeglich), `[F-07b]` `exptest.py`, `[2d-16]` `t2d16.py` (Gildenzeichen, braucht Beispielbilder), `[2b-17]` `race.py`,
`[4c]` `outage.py`, Lasttest `tload.py`, `[F-16]` `post.py`/`pre.py` (Vergleich vor/nach der Migration), `tb_k9.py`,
`t_b1.py restore`.
