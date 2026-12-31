#!/usr/bin/env python3
"""[B4-12] Texte mit Platzhaltern stehen formatiert im Dialog (Vorbereitung: guildwar/setup.py, yang/setup.py).
KiTest spielt Englisch, KiEmp2 Deutsch ([F-04a]). Erreichbare Stellen: Quest levelup (Zielknoepfe, Belohnungszeile),
christmas_santa (Preis), guild_building (Grundstueckspreis), guild_manage (GM: Austritt/Aufloesung).
questscroll1-4 haben keinen Eintrag in questnpc.txt und laufen nie; sie prueft nur check_translate.py (E-CONCAT).
christmas_santa (NPC 20031) laeuft seit [B4-14] mit: ein Santa in der Welt wird in CHARACTER_MANAGER::Update durchlaufen."""
import re
import struct
import time
import m2t
from wlib import *
from qlib import menu_index

PLACEHOLDER = r'%[-+#0-9.]*[dsi](?![a-z])'
quest_buttons = {}

class Y(W):
    """merkt sich die Questknoepfe: makequestbutton schickt "[QUESTBUTTON idx;Titel]" als Skript."""
    def handle(self, h, p):
        n = len(getattr(self, 'scripts', ()))
        super().handle(h, p)
        for s in getattr(self, 'scripts', [])[n:]:
            for i, title in re.findall(r'\[QUESTBUTTON idx;(\d+)\|name;([^\]]*)\]', s):
                quest_buttons.setdefault(self.login, {})[title.strip()] = int(i)

def plain(t):
    return re.sub(r'\s+', ' ', re.sub(r'\[(?!QUESTION)[^\]]*\]', ' ', t or ''))

def entries(t):
    return [part.partition(';')[2].strip() for q in re.findall(r'\[QUESTION ([^\]]*)\]', t) for part in q.split('|')]

def dialog(ch, first, choose=lambda t: 0, steps=14):
    """Dialog ab der ersten Seite durchklicken. choose(seite) -> Menueindex oder Text fuer input()."""
    seen, t = [], first
    for _ in range(steps):
        if not t: break
        seen.append(t)
        if '[QUESTION ' in t:
            c = choose(t)
            if c is None: break
            t = ch.answer(c)
        elif '[INPUT]' in t: t = ch.input(choose(t))
        elif '[NEXT]' in t: t = ch.nxt()
        else: break
    return '\n'.join(seen)

def press(ch, idx):
    ch.c.send(C('SCRIPT_BUTTON'), struct.pack('<I', idx)); return ch.script()

def clean(name, text):
    found = re.findall(PLACEHOLDER, text)
    rec(name + ' ohne woertliche Platzhalter', bool(text) and not found, repr(found))

a = Y(0, lang='en'); a.pump(0.5)
b = Y(1, lang='de'); b.pump(0.5)

# --- guild_building: Preis des Grundstuecks
for ch, p, entry, want in ((a, 'en', None, r'The price is 65000000 Yang\.'), (b, 'de', None, r'Der Preis betr\S+ 65000000 Yang\.')):
    npc = ch.spawn(20040); ch.pump(0.8)
    d = dialog(ch, ch.click(npc))
    rec('guild_building %s Preis' % p, re.search(want, plain(d)) is not None, repr(plain(d)[-200:]))
    clean('guild_building %s' % p, d)

# --- christmas_santa: Preis vor dem Beutel / Fertigkeitsbuch
for ch, p, want_book, want_dye in ((a, 'en', 'This skill book will cost you 10000 Yang,', '10000 Yang for an item from this sack.'),
                                   (b, 'de', '10000 Yang kostet dich dieses', '10000 Yang f')):
    for k, (idx, want) in enumerate(((0, want_book), (1, want_dye))):
        npc = ch.spawn(20031); ch.pump(0.8)
        menus_seen = []
        def choose(t, idx=idx):
            menus_seen.append(t)
            # erstes Menue: Buch (0) / Farbe (1); zweites: ablehnen (1)
            return idx if len(menus_seen) == 1 else 1
        d = dialog(ch, ch.click(npc), choose)
        rec('christmas_santa %s %s' % (p, ('Buch', 'Farbe')[k]), want in plain(d), repr(plain(d)[-300:]))
        clean('christmas_santa %s %d' % (p, k), d)

# --- guild_manage (GM): Austritts-/Aufloesungszeitpunkt mit Wartezeit. Abfrage ueber sich selbst: bei anderen Spielern
# liest die Quest die Flags unter falschem Namen (TODO [B4-13]).
a.cmd('/eventflag guild_withdraw_delay 3', 0.8); a.cmd('/eventflag guild_disband_delay 7', 0.8)
now = int(time.time())
a.cmd('/setqf guild_manage.new_withdraw_time %d KiTest' % now, 0.8)
a.cmd('/setqf guild_manage.new_disband_time %d KiTest' % now, 0.8)
npc = a.spawn(11000); a.pump(0.8)
def choose_manage(t):
    if '[INPUT]' in t: return 'KiTest'
    i = menu_index(t, 'register again')
    return i
d = dialog(a, a.click(npc), choose_manage)
rec('guild_manage en', re.search(r'Time of leaving: .*?Waiting time: 3 day\(s\).*?Time of disbanding: .*?Waiting time: 7 day\(s\)',
                                 plain(d)) is not None, repr(plain(d)[-400:]))
clean('guild_manage en', d)

# --- levelup: Aufstieg auf 31 -> Questknopf
def levelup(ch, name, p, button, info_word, target_words, range_re):
    """Aufstieg -> Questknopf von levelup (Titel "Task: 31" bzw. deutsch)."""
    quest_buttons.pop(ch.login, None)
    a.cmd('/set %s exp 2500000' % name, 1.0); ch.pump(1.0)
    found = [(t, i) for t, i in quest_buttons.get(ch.login, {}).items() if t.startswith(button)]
    rec('levelup %s Questknopf nach Aufstieg' % p, len(found) == 1, repr(quest_buttons.get(ch.login)))
    if len(found) != 1: return
    idx = found[0][1]
    first = press(ch, idx)
    d = dialog(ch, first)
    buttons = entries(d)[:2]
    rec('levelup %s Zielknoepfe' % p, len(buttons) == 2 and all(re.fullmatch(target_words, e) for e in buttons), repr(buttons))
    rec('levelup %s Belohnung ", Yang"' % p, re.search(r', Yang(?![:a-z])', plain(d)) is not None, repr(plain(d)[-300:]))
    clean('levelup %s Auftrag' % p, d)
    ch.pump(1.0)
    d = dialog(ch, press(ch, idx | 0x80000000))   # Klick auf die Schriftrolle (when info)
    rec('levelup %s Info: Yang-Spanne' % p, re.search(range_re, plain(d)) is not None and info_word in plain(d), repr(plain(d)[-300:]))
    clean('levelup %s Info' % p, d)

task_en = 'Task'; task_de = 'Auftrag'
levelup(a, 'KiTest', 'en', task_en, 'Kill', r'Kill \d+x \S.*\.', r'\d+-\d+ Yang(?![:a-z])')
levelup(b, 'KiEmp2', 'de', task_de, '', r'\d+x \S.* töten'.encode().decode('latin1'), r'\d+-\d+ Yang(?![:a-z])')

# --- levelup: nach erneutem Anmelden (Auftrag laeuft) zeigt der Knopf die Auftragsinfo
logout(a); logout(b)
quest_buttons.clear()
a = Y(0, lang='en'); a.pump(1.5)
found = [(t, i) for t, i in quest_buttons.get(a.login, {}).items() if t.startswith(task_en)]
texts = []
if found:
    d = dialog(a, press(a, found[0][1]))
    if re.search(r'hunting', d, re.I): texts.append(d)
rec('levelup en Info nach Anmeldung: ", Yang"', bool(texts) and re.search(r',\s?Yang(?![:a-z])', plain(texts[0])) is not None,
    repr((quest_buttons.get(a.login), plain(texts[0])[-300:] if texts else '')))
if texts: clean('levelup en nach Anmeldung', texts[0])
rec('[B4-15] levelup en: Anzahl und "Specimens" getrennt', bool(texts) and re.search(r'\d Specimens of this kind', plain(texts[0])) is not None,
    repr(re.findall(r'.{0,20}Specimens.{0,20}', plain(texts[0])) if texts else ''))
rec('R db und Kern laufen', m2t.alive('db') and m2t.alive('channel1_core1'))
summary()
