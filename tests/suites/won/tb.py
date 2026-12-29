#!/usr/bin/env python3
"""[F-15b] Umtausch Yang <-> Won beim Lagerverwalter (Quest won_exchange). Aufruf: tb.py"""
import sys, os, signal, subprocess; from wlib import *
import m2t
R = 100000000
def U(t): return t.encode('latin1').decode('utf-8', 'replace') if t else ''
def dialog(s, steps, lang_word='Won'):
    """steps: Liste ('menu', text) / ('ans', i) / ('in', str); gibt alle Texte zurueck"""
    vid = s.spawn(9005); t = s.click(vid); out = [U(t)]
    i = qlib.menu_index(t, 'Won' if lang_word == 'Won' else lang_word)
    t = s.answer(i); out.append(U(t))
    for kind, v in steps:
        if kind == 'ans': t = s.answer(v)
        elif kind == 'in': t = s.input(v)
        elif kind == 'hook': v(); continue
        out.append(U(t))
    s.pump(0.8)
    return out
def last(o): return o[-1]
s = W(0, lang='en'); s.pump(1)
def prep(g, w): setgold(s, 'KiTest', g); setwon(s, 'KiTest', w); s.pump(0.3)
def lognum(how): return int(sql("select count(*) from log where how='%s'" % how, 'log'))
# B1 Yang -> Won
prep(350000000, 0); l0 = lognum('WON_FROM_YANG')
o = dialog(s, [('ans', 0), ('in', '2'), ('ans', 0)])
rec('B1 en Menue + Rate 100.000.000', 'Exchange Yang and Won' in o[0] and '100.000.000 Yang for 1 Won' in o[1] and '350.000.000 Yang and 0 Won' in o[1], o[1][-120:])
rec('B2 Yang->Won 2: Spiel 150.000.000/2', s.gold == 150000000 and s.won == 2 and 'Done! You now have 150.000.000 Yang and 2 Won' in last(o), '%s %s' % (s.gold, s.won))
rec('B3 sofort in DB (ohne Abmelden) [F-03]', dbgold('KiTest') == 150000000 and dbwon('KiTest') == 2, '%d %d' % (dbgold('KiTest'), dbwon('KiTest')))
rec('B4 log.log WON_FROM_YANG', lognum('WON_FROM_YANG') == l0 + 1, sql("select what,hint from log where how='WON_FROM_YANG' order by time desc limit 1", 'log'))
# B5 zu wenig Yang
prep(99999999, 2)
o = dialog(s, [('ans', 0)])
rec('B5 zu wenig Yang -> Hinweis, nichts gebucht', 'You need at least 100.000.000 Yang for 1 Won' in last(o) and s.gold == 99999999 and s.won == 2, last(o)[-80:])
# B6 ungueltige Eingaben
prep(350000000, 0)
for bad in ('abc', '0', '4', '1.5', '-1', ''):
    o = dialog(s, [('ans', 0), ('in', bad)])
    rec('B6 Eingabe %r abgelehnt' % bad, 'not a valid amount' in last(o) and s.gold == 350000000 and s.won == 0, last(o)[-60:])
# B7 Nein beim Bestaetigen
o = dialog(s, [('ans', 0), ('in', '1'), ('ans', 1)])
rec('B7 Bestaetigung Nein -> nichts gebucht', s.gold == 350000000 and s.won == 0, '%s %s' % (s.gold, s.won))
# B8 Won-Grenze
prep(350000000, 999999); o = dialog(s, [('ans', 0)])
rec('B8 Won voll (999.999) -> Hinweis', 'cannot carry more than 999.999 Won' in last(o) and s.won == 999999, last(o)[-60:])
prep(350000000, 999998); o = dialog(s, [('ans', 0), ('in', '2')])
rec('B9 nur 1 moeglich (999.998) -> 2 abgelehnt', '(1 - 1)' in o[2] and 'not a valid' in last(o) and s.won == 999998, o[2][-80:])
# B10 Won -> Yang
prep(150000000, 2); l0 = lognum('WON_TO_YANG')
o = dialog(s, [('ans', 1), ('in', '2'), ('ans', 0)])
rec('B10 Won->Yang 2: 350.000.000/0', s.gold == 350000000 and s.won == 0 and dbgold('KiTest') == 350000000 and dbwon('KiTest') == 0 and 'Done!' in last(o), '%s %s' % (s.gold, s.won))
rec('B11 log.log WON_TO_YANG', lognum('WON_TO_YANG') == l0 + 1, sql("select what,hint from log where how='WON_TO_YANG' order by time desc limit 1", 'log'))
o = dialog(s, [('ans', 1)])
rec('B12 keine Won -> Hinweis', 'do not have any Won' in last(o), last(o)[-50:])
# B13 Yang-Grenze: 1.950.000.000 + 1 Won -> 2.05e9 >= GOLD_MAX
prep(1950000000, 5); o = dialog(s, [('ans', 1)])
rec('B13 Yang-Grenze -> Hinweis, nichts gebucht', 'cannot carry more than 1.999.999.999 Yang' in last(o) and s.gold == 1950000000 and s.won == 5, last(o)[-70:])
prep(1899999999, 5); o = dialog(s, [('ans', 1), ('in', '1'), ('ans', 0)])
rec('B14 genau bis 1.999.999.999', s.gold == 1999999999 and s.won == 4, '%s %s' % (s.gold, s.won))
# B15 Server prueft beim Bestaetigen (Bestand zwischen Eingabe und Ja geaendert)
prep(250000000, 0)
o = dialog(s, [('ans', 0), ('in', '2'), ('hook', lambda: s.cmd('/set KiTest gold -100000000', 0.8)), ('ans', 0)])
rec('B15 Yang inzwischen zu wenig -> Code 2, nichts gebucht', 'no longer have enough' in last(o) and s.gold == 150000000 and s.won == 0, '%s %s | %s' % (s.gold, s.won, last(o)[-50:]))
prep(350000000, 999990)
o = dialog(s, [('ans', 0), ('in', '3'), ('hook', lambda: s.cmd('/set KiTest won 8', 0.8)), ('ans', 0)])
rec('B16 Won inzwischen nahe Grenze -> Code 3', 'exceed the maximum' in last(o) and s.gold == 350000000 and s.won == 999998, '%s %s' % (s.gold, s.won))
prep(100000000, 3)
o = dialog(s, [('ans', 1), ('in', '3'), ('hook', lambda: s.cmd('/set KiTest won -1', 0.8)), ('ans', 0)])
rec('B17 Won inzwischen weniger -> Code 2', 'no longer have enough' in last(o) and s.gold == 100000000 and s.won == 2, '%s %s' % (s.gold, s.won))
prep(100000000, 3)
o = dialog(s, [('ans', 1), ('in', '3'), ('hook', lambda: s.cmd('/set KiTest gold 1800000000', 0.8)), ('ans', 0)])
rec('B18 Yang inzwischen hoch -> Code 3', 'exceed the maximum' in last(o) and s.gold == 1900000000 and s.won == 3, '%s %s' % (s.gold, s.won))
# B19 Handel offen -> Code 4
b = W(1, lang='en'); b.pump(1)
prep(350000000, 0)
def open_trade():
    b.c.send_raw(struct.pack('<HHBIBBH', C('EXCHANGE'), 13, 0, s.vid, 0, 0, 0)); b.pump(0.5); s.pump(0.5)
o = dialog(s, [('ans', 0), ('in', '1'), ('hook', open_trade), ('ans', 0)])
rec('B19 Handel offen -> Code 4 (Fenster schliessen)', 'close the trade' in last(o) and s.gold == 350000000 and s.won == 0, last(o)[-60:])
b.c.send_raw(struct.pack('<HHBIBBH', C('EXCHANGE'), 13, 5, 0, 0, 0, 0)); b.pump(0.5); s.pump(0.5)
b.close()
# B20 de
s.close(); time.sleep(1); s = W(0, lang='de'); s.pump(1)
prep(350000000, 0)
o = dialog(s, [('ans', 0), ('in', '1'), ('ans', 0)])
rec('B20 de Menue "Yang und Won tauschen"', 'Yang und Won tauschen' in o[0], o[0][-120:])
rec('B21 de Texte (Umlaute UTF-8)', 'Bei mir kannst du 100.000.000 Yang gegen 1 Won tauschen' in o[1] and 'zurück' in o[1] and 'Wie viele Won möchtest du? (1 - 3)' in o[2] and 'Möchtest du 100.000.000 Yang gegen 1 Won tauschen?' in o[3] and 'Erledigt! Du besitzt jetzt 250.000.000 Yang und 1 Won.' in last(o), '|'.join(x[-60:] for x in o[1:]))
o = dialog(s, [('ans', 1), ('in', 'x')])
rec('B22 de ungueltig', 'Das ist keine gültige Anzahl.' in last(o), last(o)[-40:])
# B23 Doppelte Antwort (Ja 3x in einem Segment)
prep(350000000, 0)
vid = s.spawn(9005); t = s.click(vid); i = qlib.menu_index(t, 'Won'); s.answer(i); s.answer(0); s.input('1')
s.c.send_raw(struct.pack('<HHB', C('SCRIPT_ANSWER'), 5, 0) * 3); s.pump(1.5)
rec('B23 SCRIPT_ANSWER Ja 3x -> nur 1 Umtausch', s.gold == 250000000 and s.won == 1, '%s %s' % (s.gold, s.won))
s.close(); summary()
