#!/usr/bin/env python3
"""Broad action test with framing validation: many GM commands that make the server send a wide
range of GC packets, plus attack/item use. Any length mismatch shows up as a framing error."""
import json, struct, time, sys, socket, collections, os
src = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'flow2b.py')).read().split('key = auth(acc[0], acc[1])')[0]
exec(compile(src, 'flow2b', 'exec'))
NAMES = {v: k for k, v in HD.items() if k.startswith('GC::')}
key = auth(acc[0], acc[1])
c, vid, x, y = enter(acc[0], key, m2t.CORE1)
seen = collections.Counter(); errors = []
def run(text, secs=1.0):
    if text: cmd(c, text)
    s = drain(c, secs)
    for h, ps in s.items(): seen[NAMES.get(h, h)] += len(ps)
    return s
run(None, 2)
cmds = ['/level 30', '/stat_reset', '/advance 5', '/all_skill_master', '/full_set', '/item_full_set', '/attr_full_set',
        '/item 27001 20', '/item 50053', '/item 71084 5', '/costume', '/state', '/inventory', '/stun', '/slow',
        '/mob 101', '/mob 102', '/mob 2001', '/mob_aggresive 101', '/respawn', '/purge', '/mob 101', '/kill',
        '/emotion_allow', '/dance1', '/clap', '/horse_level 10', '/horse_summon', '/horse_ride', '/horse_unsummon',
        '/setskillpoint 10', '/skillup 1', '/pkmode 1', '/pkmode 0', '/messenger_auth', '/gwlist', '/who', '/user',
        '/notice test', '/big_notice test', '/weaken', '/effect 1', '/polymorph 101', '/polymorph 0', '/cube open',
        '/safebox', '/safebox_close', '/makeguild KiGuild', '/gstate', '/dragon_soul activate 0', '/ds_list',
        '/eventflag test 1', '/qf', '/getqf', '/affect_remove', '/do_clear_affect', '/invisible', '/invisible',
        '/hair 1', '/dice', '/threeway_info', '/show_arena_list', '/get_mob_count', '/eclipse 1', '/eclipse 0']
alive = True
for t in cmds:
    try:
        run(t, 0.8)
    except (ValueError, ConnectionError, OSError) as e:
        errors.append((t, str(e))); alive = False; break
# attack nearby mobs a few times (CG::ATTACK: bType, dwVID, bCRCMagicCubeProcPiece, bCRCMagicCubeFilePiece)
if alive:
    try:
        s = run('/mob 101', 1.5)
        for p in s.get(HD['GC::CHARACTER_ADD'], []):
            tvid = struct.unpack_from('<I', p, 4)[0]
            if tvid == vid: continue
            for i in range(5):
                c.send(HD['CG::ATTACK'], struct.pack('<BIBB', 0, tvid, 0, 0)); run(None, 0.3)
            break
    except (ValueError, ConnectionError, OSError) as e:
        errors.append(('attack', str(e))); alive = False
print('alive after %d commands: %s' % (len(cmds), alive))
print('framing errors:', m.FRAMING_ERRORS, errors)
print('distinct GC packet types received: %d' % len(seen))
print(', '.join('%s=%d' % (k.replace('GC::', '') if isinstance(k, str) else k, v) for k, v in sorted(seen.items(), key=lambda kv: -kv[1])))
c.close()
