#!/usr/bin/env python3
"""[B4-18] GC::QUEST_INFO: Textfelder fester Laenge (Vorbereitung: guildwar/setup.py, yang/setup.py).
KiTest setzt Queststaende mit langem Titel, langem und kurzem Zaehlernamen, meldet sich neu an (en, de) und prueft
jedes empfangene Feld: Nullbyte im Feld, dahinter nur Nullen (kein Speicherinhalt hinter dem String), gueltiges UTF-8."""
import os
import struct
import m2t
from wlib import *

LOCALE = os.path.join(os.environ['M2T_DATA'], 'share', 'locale', 'english')
# Bit im Flag -> (Name, Feldlaenge; 0 = Zahl mit 4 Byte)
FIELDS = ((2, 'titel', 31), (4, 'uhr', 17), (8, '', 0), (16, 'zaehler', 17), (32, '', 0), (64, 'icon', 25))

def text(lang, key):
    f = 'translate.lua' if lang == 'en' else 'translate_%s.lua' % lang
    for line in open(os.path.join(LOCALE, f), encoding='utf-8'):
        if line.startswith('gameforge.%s = "' % key): return line.split('"')[1].encode('utf-8')
    raise KeyError(key)

def cut(s, size):
    """laengstes UTF-8-Praefix, das mit Nullbyte in size Byte passt"""
    return s[:size - 1].decode('utf-8', 'ignore').encode('utf-8')

class Q(W):
    def __init__(self, *a, **k):
        self.qinfo = []
        super().__init__(*a, **k)
    def handle(self, h, p):
        super().handle(h, p)
        if h == G('QUEST_INFO'): self.qinfo.append(bytes(p))

def fields(p):
    flag, pos, out = p[6], 7, []
    if flag & 1: pos += 1
    for bit, name, size in FIELDS:
        if not flag & bit: continue
        if size: out.append((name, p[pos:pos + size], size))
        pos += size or 4
    assert pos == len(p), (flag, pos, len(p))
    return out

a = Q(0, lang='en'); a.pump(0.5)
for q, st in (('horse_levelup', 'failure'), ('main_quest_flame_lv100', 'state2_2'), ('main_quest_lv98', 'state1_2')):
    a.cmd('/set_state %s %s' % (q, st), 0.8)

for lang in ('en', 'de'):
    logout(a); a = Q(0, lang=lang); a.pump(2.0)
    got = [f for p in a.qinfo for f in fields(p)]
    def bad(cond): return [(n, b) for n, b, size in got if not cond(b)][:3]
    nonul = bad(lambda b: 0 in b)
    rec('%s A jedes Feld endet mit Nullbyte' % lang, got and not nonul, '%d Felder %r' % (len(got), nonul))
    rest = bad(lambda b: 0 not in b or not any(b[b.index(0):]))
    rec('%s B hinter dem Nullbyte nur Nullen' % lang, got and not rest, repr(rest))
    broken = bad(lambda b: b.split(b'\0')[0].decode('utf-8', 'replace').find('\ufffd') < 0)
    rec('%s C gueltiges UTF-8' % lang, got and not broken, repr(broken))
    values = {(n, b.split(b'\0')[0]) for n, b, _ in got}
    for label, name, key, size in (('langer Titel', 'titel', 'horse_levelup._340_makequestbutton', 31),
                                   ('langer Zaehler', 'zaehler', 'main_quest_flame_lv100._250_say', 17),
                                   ('kurzer Zaehler', 'zaehler', 'main_quest_lv98._680_counterName', 17)):
        want = cut(text(lang, key), size)
        rec('%s D %s gekuerzt/vollstaendig' % (lang, label), (name, want) in values, repr(want))
logout(a)
rec('R db und Kern laufen', m2t.alive('db') and m2t.alive('channel1_core1'))
summary()
