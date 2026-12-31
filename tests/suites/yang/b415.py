#!/usr/bin/env python3
"""[B4-15] Zaehlertexte und dragon_soul-Text ohne woertliche Platzhalter (Vorbereitung: guildwar/setup.py, yang/setup.py).
KiTest (GM, Stufe 30) setzt Queststaende mit /set_state, meldet sich neu an (Sprache en bzw. de) und prueft
den Zaehlernamen aus GC::QUEST_INFO und den Dialog hinter dem Questknopf:
event_flame_dungeon_open, main_quest_lv98 (state1_2), main_quest_lv90 (state5_2), dragon_soul (10 Splitter)."""
import os
import re
import struct
import m2t
from wlib import *
from qlib import menu_index

PLACEHOLDER = r'%[0-9.]*[dsi](?![a-z])'
LOCALE = os.path.join(os.environ['M2T_DATA'], 'share', 'locale', 'english')

def text(lang, key):
    f = 'translate.lua' if lang == 'en' else 'translate_%s.lua' % lang
    for line in open(os.path.join(LOCALE, f), encoding='utf-8'):
        if line.startswith('gameforge.%s = "' % key): return line.split('"')[1].strip()
    raise KeyError(key)

class Y(W):
    def __init__(self, *a, **k):
        self.buttons, self.qinfo = {}, []
        super().__init__(*a, **k)
    def handle(self, h, p):
        n = len(getattr(self, 'scripts', ()))
        super().handle(h, p)
        if h == G('QUEST_INFO'): self.qinfo.append(bytes(p))
        for s in getattr(self, 'scripts', [])[n:]:
            for i, title in re.findall(r'\[QUESTBUTTON idx;(\d+)\|name;([^\]]*)\]', s):
                self.buttons[title.strip()] = int(i)

def plain(t):
    return re.sub(r'\s+', ' ', re.sub(r'\[(?!QUESTION)[^\]]*\]', ' ', t or ''))

def follow(ch, t, choose=lambda t: None):
    seen = []
    for _ in range(12):
        if not t: break
        seen.append(t)
        if '[QUESTION ' in t:
            c = choose(t)
            if c is None: break
            t = ch.answer(c)
        elif '[NEXT]' in t: t = ch.nxt()
        else: break
    return plain('\n'.join(seen))

def latin(s): return s.encode('utf-8').decode('latin1')   # Skripttext kommt als latin1 an

def relog(ch, lang):
    logout(ch); ch = Y(0, lang=lang); ch.pump(2.0); return ch

a = Y(0, lang='en'); a.pump(0.5)
a.cmd('/eventflag w21open_event 1', 0.8)
for q, st in (('event_flame_dungeon_open', 'run'), ('main_quest_lv98', 'state1_2'), ('main_quest_lv90', 'state5_2'),
              ('dragon_soul', 'state_learning')):
    a.cmd('/set_state %s %s' % (q, st), 0.8)

CASES = (('flame', 'event_flame_dungeon_open._010_npcChat', False),
         ('lv98', 'main_quest_lv98._010_sendLetter', True),
         ('lv90', 'main_quest_lv90._690_sendLetter', True))
for lang, label in (('en', 'Remaining'), ('de', 'Verbleibend')):
    a = relog(a, lang)
    names = [p for p in a.qinfo if label.encode() in p]
    bad = [p for p in a.qinfo if re.search(PLACEHOLDER.encode(), p)]
    rec('%s Zaehlername "%s" (3 Quests)' % (lang, label), len(names) >= 3 and not bad,
        'mit Label %d, mit Platzhalter %d %r' % (len(names), len(bad), [re.findall(rb'[ -~]*%[ -~]*', p) for p in bad][:3]))
    for name, key, has_dialog in CASES:
        if not has_dialog: continue
        title = latin(text(lang, key))
        idx = [i for t, i in a.buttons.items() if t.startswith(title[:20])]
        if not idx:
            rec('%s %s Questknopf' % (lang, name), False, repr(a.buttons)); continue
        a.c.send(C('SCRIPT_BUTTON'), struct.pack('<I', idx[0]))
        d = follow(a, a.script())
        found = re.findall(PLACEHOLDER, d)
        rec('%s %s Dialog ohne woertliche Platzhalter' % (lang, name), label in d and not found, repr(found or d[-200:]))

# dragon_soul: 10 Splitter beim Alchemisten abgeben (nur en/de-Text, gleiche Stelle)
a = relog(a, 'en')
a.cmd('/item 30270 10', 1.5)
npc = a.spawn(20001); a.pump(0.8)
entry = text('en', 'dragon_soul._1050_sendLetter')
d = follow(a, a.click(npc), lambda t: menu_index(t, entry[:20]))
rec('en dragon_soul: "remaining 9"', 'the remaining 9' in d and not re.search(PLACEHOLDER, d), repr(d[-160:]))
logout(a)
rec('R db und Kern laufen', m2t.alive('db') and m2t.alive('channel1_core1'))
summary()
