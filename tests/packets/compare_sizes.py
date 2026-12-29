#!/usr/bin/env python3
"""[R2-15] Paketgroessen Server <-> Client vergleichen (aus den AKTUELLEN Headern beider Repos).

Aufruf: compare_sizes.py [client-src-checkout]   (Standard: $M2T_CLIENT_SRC bzw. ../m2dev-client-src)
  - Typnamen TPacketCG*/TPacketGC* aus Server src/game/packet_structs.h und Client src/UserInterface/Packet.h
  - fuer jeden Namen, den BEIDE Seiten kennen: sizeof() je Seite von einem kleinen Programm ausgeben lassen
    (Server: echte Header wie tests/harness/gen_layout.py; Client: echte Packet.h/GameType.h, nur Windows-Typen und
    der Konstantenteil von GameLib/ItemData.h werden zur Laufzeit aus den Client-Quellen als Shim erzeugt)
  - Unterschied, der nicht in size_baseline.txt (bekannt + begruendet) steht -> Exit 1
Ersetzt die feste Tabelle tests/packets/reg_table.inc ([2b-10], Stand 23.12.2026) als Groessenpruefung.
"""
import glob, os, re, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.environ.get('M2T_SRC') or os.path.dirname(os.path.dirname(HERE))
CL = (sys.argv[1] if len(sys.argv) > 1 else None) or os.environ.get('M2T_CLIENT_SRC') or \
    os.path.join(os.path.dirname(SRC), 'm2dev-client-src')
OUT = os.path.join(os.environ.get('M2T_GEN') or os.path.join(os.environ.get('TMPDIR', '/tmp'), 'm2t-gen'), 'packets')
BIN = os.environ.get('M2T_BIN', os.path.join(SRC, 'build', 'bin'))
BUILD = os.environ.get('M2T_BUILD', os.path.dirname(BIN.rstrip('/')))
CXX = os.environ.get('CXX', 'clang++')
NAME_RE = re.compile(r'\}\s*(TPacket(?:CG|GC)[A-Za-z0-9_]*)\s*[;,]|\bstruct\s+(TPacket(?:CG|GC)[A-Za-z0-9_]*)\s*\{')


def names(path):
    text = open(path, encoding='utf-8', errors='replace').read()
    text = re.sub(r'//[^\n]*', '', text)
    return {a or b for a, b in NAME_RE.findall(text)}


def build_shim(cl):
    shim = os.path.join(OUT, 'shim'); os.makedirs(os.path.join(shim, 'GameLib'), exist_ok=True)
    ui = os.path.join(cl, 'src', 'UserInterface')
    std = open(os.path.join(ui, 'StdAfx.h'), encoding='utf-8', errors='replace').read()
    enum = re.search(r'enum\s*\{[^}]*POINT_MAX_NUM[^}]*\}\s*;', std)
    if not enum: sys.exit('compare_sizes: Konstantenblock (POINT_MAX_NUM) in UserInterface/StdAfx.h nicht gefunden')
    open(os.path.join(shim, 'StdAfx.h'), 'w').write(
        '#pragma once\n#include <cstdint>\n#include <ctime>\n#include <cmath>\n#include <string>\n'
        'typedef uint32_t DWORD; typedef uint16_t WORD; typedef uint8_t BYTE; typedef int BOOL;\n'
        'typedef int32_t LONG; typedef unsigned int UINT; typedef int INT; typedef short SHORT; typedef char CHAR;\n'
        'typedef unsigned char UCHAR; typedef float FLOAT; typedef unsigned short USHORT; typedef uint32_t ULONG;\n'
        'typedef int64_t LONGLONG; typedef uint64_t ULONGLONG; typedef uint64_t DWORD64; typedef int64_t INT64; typedef uint64_t UINT64;\n'
        'class CResource;\n#include "GameType.h"\n' + enum.group(0) + '\nstruct TPixelPosition { float x, y, z; };\n')
    # GameLib/ItemData.h: nur der Konstanten-/Enum-Teil der Klasse (bis vor die Strukturen mit Grafikbezug)
    idata = open(os.path.join(cl, 'src', 'GameLib', 'ItemData.h'), encoding='utf-8', errors='replace').read()
    start = idata.index('class CItemData'); stop = idata.index('#pragma pack(push)', start)
    open(os.path.join(shim, 'GameLib', 'ItemData.h'), 'w').write('#pragma once\n' + idata[start:stop] + '};\n')
    for f in ('Packet.h', 'GameType.h'):   # Kopien, damit "StdAfx.h" aus dem Shim gefunden wird
        open(os.path.join(shim, f), 'w').write(open(os.path.join(ui, f), encoding='utf-8', errors='replace').read())
    return shim


def run_sizes(tag, includes, header_lines, common, flags):
    cpp = os.path.join(OUT, 'sizes_%s.cpp' % tag); exe = cpp[:-4]
    body = ''.join('printf("%s %%zu\\n", sizeof(%s));\n' % (n, n) for n in sorted(common))
    open(cpp, 'w').write(header_lines + '#include <cstdio>\nint main(){\n' + body + '}\n')
    r = subprocess.run([CXX] + flags + ['-w'] + includes + [cpp, '-o', exe], capture_output=True, text=True)
    if r.returncode: sys.exit('compare_sizes: %s-Programm nicht uebersetzbar\n%s' % (tag, r.stderr[-3000:]))
    out = subprocess.run([exe], capture_output=True, text=True, check=True).stdout
    return dict((l.split()[0], int(l.split()[1])) for l in out.splitlines())


def main():
    os.makedirs(OUT, exist_ok=True)
    srv_h = os.path.join(SRC, 'src', 'game', 'packet_structs.h'); cl_h = os.path.join(CL, 'src', 'UserInterface', 'Packet.h')
    if not os.path.exists(cl_h): sys.exit('compare_sizes: Client-Quellen nicht gefunden: ' + cl_h)
    common = names(srv_h) & names(cl_h)
    shim = build_shim(CL)
    inc_srv = ['-I' + p for p in [SRC + '/src', SRC + '/include', SRC + '/src/common', SRC + '/src/game', SRC + '/src/liblua/src',
                                   SRC + '/vendor/libsodium/src/libsodium/include']
               + glob.glob(SRC + '/vendor/spdlog-*/include') + glob.glob(SRC + '/vendor/mariadb-connector-c-*/include')
               + glob.glob(BUILD + '/vendor/mariadb-connector-c-*/include')]
    srv = run_sizes('server', inc_srv, '#include "stdafx.h"\n#include "constants.h"\n#include "packet_structs.h"\n', common,
                    ['-std=gnu++23', '-DM2_OS_LINUX', '-DNOMINMAX', '-DSODIUM_STATIC', '-DSPDLOG_COMPILED_LIB', '-DLUA_USE_POSIX'])
    cli = run_sizes('client', ['-I' + shim, '-I' + os.path.join(CL, 'src')], '#include "Packet.h"\n', common, ['-std=gnu++23'])
    base = {}
    bp = os.path.join(HERE, 'size_baseline.txt')
    if os.path.exists(bp):
        for l in open(bp, encoding='utf-8'):
            l = l.split('#')[0].split()
            if len(l) >= 3: base[l[0]] = (int(l[1]), int(l[2]))
    diff = {n: (srv[n], cli[n]) for n in sorted(common) if srv[n] != cli[n]}
    new = {n: v for n, v in diff.items() if base.get(n) != v}
    gone = sorted(set(base) - set(diff))
    print('Paketgroessen: %d gemeinsame Typen, %d gleich, %d verschieden (%d bekannt), %d NEU' %
          (len(common), len(common) - len(diff), len(diff), len(diff) - len(new), len(new)))
    for n, (s, c) in diff.items():
        print('  %-40s Server %5d  Client %5d  %s' % (n, s, c, 'NEU' if n in new else 'bekannt (size_baseline.txt)'))
    for n in gone: print('  %-40s in size_baseline.txt, jetzt gleich gross -> Eintrag entfernen' % n)
    sys.exit(1 if new else 0)


if __name__ == '__main__':
    main()
