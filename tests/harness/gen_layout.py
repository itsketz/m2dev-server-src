#!/usr/bin/env python3
"""[R2-15] Paket-Layout fuer den Python-Testclient aus den AKTUELLEN Server-Headern erzeugen.

Vorher lagen layout.json/hdr.json als feste Dateien neben dem Testclient und veralteten bei jeder
Paketaenderung ([F-15]/[F-16] haben Paketgroessen geaendert). Jetzt:
  - alle Kopfnummern CG::/GC:: aus src/common/packet_headers.h (Namen per Regex, Werte vom Compiler)
  - Groessen aller angemeldeten CG-Pakete aus src/game/packet_info.cpp (Set(CG::X, sizeof(T), ...))
  - feste Groessen/Offsets, die der Client fuer Anmeldung/Bewegung braucht
Ausgabe: $M2T_GEN/layout.json und $M2T_GEN/hdr.json.  Compiler: $CXX (Standard clang++).
"""
import glob, json, os, re, subprocess, sys

SRC = os.environ['M2T_SRC']; GEN = os.environ['M2T_GEN']; BIN = os.environ['M2T_BIN']
BUILD = os.environ.get('M2T_BUILD', os.path.dirname(BIN.rstrip('/')))
CXX = os.environ.get('CXX', 'clang++')

FIXED_SIZES = ('TPacketCGKeyResponse TPacketGCKeyChallenge TPacketGCKeyComplete TPacketCGLogin3 TPacketCGLogin2 '
               'TPacketGCAuthSuccess TPacketGCLoginSuccess TPacketCGPlayerCreate TPacketCGPlayerSelect TPacketCGEmpire '
               'TPacketCGEnterGame TPacketCGMove TPacketCGChat TPacketCGClientVersion TPacketCGPong TPacketGCPhase '
               'TSimplePlayer TPacketGCLoginFailure').split()
FIXED_OFFSETS = [('TPacketGCLoginSuccess', 'players'), ('TSimplePlayer', 'dwID'), ('TSimplePlayer', 'szName'),
                 ('TSimplePlayer', 'lAddr'), ('TSimplePlayer', 'wPort'), ('TPacketCGMove', 'bFunc'),
                 ('TPacketCGMove', 'lX'), ('TPacketCGMove', 'lY'), ('TPacketCGMove', 'dwTime'),
                 ('TPacketCGClientVersion', 'filename'), ('TPacketCGClientVersion', 'timestamp'),
                 ('TPacketGCMainCharacter', 'lx')]


def header_names():
    text = open(os.path.join(SRC, 'src/common/packet_headers.h'), encoding='utf-8').read()
    out = {}
    for ns in ('CG', 'GC'):
        m = re.search(r'^namespace %s\s*\{(.*?)^\}' % ns, text, re.S | re.M)
        out[ns] = re.findall(r'constexpr\s+uint16_t\s+([A-Z0-9_]+)\s*=', m.group(1))
    return out


def cg_sizes():
    text = open(os.path.join(SRC, 'src/game/packet_info.cpp'), encoding='utf-8').read()
    body = text[text.index('CPacketInfoCG::CPacketInfoCG()'):]
    body = body[:body.index('\n}')]
    # Set(CG::X, sizeof(T), ...) oder Set(CG::X, PACKET_HEADER_SIZE, ...) (STATE_CHECKER)
    return [(n, 'sizeof(%s)' % t if t else c) for n, t, c in
            re.findall(r'^\s*Set\(CG::([A-Z0-9_]+),\s*(?:sizeof\(([A-Za-z0-9_:]+)\)|([A-Z_]+))\s*,', body, re.M)]


def includes():
    inc = [SRC + '/src', SRC + '/include', SRC + '/src/common', SRC + '/src/game', SRC + '/src/liblua/src',
           SRC + '/vendor/libsodium/src/libsodium/include', SRC + '/vendor/libsodium/src/libsodium/include/sodium']
    inc += glob.glob(SRC + '/vendor/spdlog-*/include') + glob.glob(SRC + '/vendor/mariadb-connector-c-*/include')
    inc += glob.glob(BUILD + '/vendor/mariadb-connector-c-*/include')
    return ['-I' + i for i in inc]


def main():
    os.makedirs(GEN, exist_ok=True)
    names = header_names(); sizes = cg_sizes()
    L = ['#include "stdafx.h"', '#include "common/stl.h"', '#include "constants.h"', '#include "packet_info.h"',
         '#include "packet_structs.h"', '#include <cstdio>', '#include <cstddef>', 'int main(){', 'printf("{\\n");']
    L.append('printf("\\"CGSIZES\\": {");')
    for n, t in sizes:
        L.append('printf("\\"%s\\": [%%u, %%zu], ", (unsigned)CG::%s, (size_t)(%s));' % (n, n, t))
    L.append('printf("\\"_\\": 0},\\n");')
    L.append('printf("\\"HEADERS\\": {");')
    for ns in ('CG', 'GC'):
        for n in names[ns]:
            L.append('printf("\\"%s::%s\\": %%u, ", (unsigned)%s::%s);' % (ns, n, ns, n))
    L.append('printf("\\"_\\": 0},\\n");')
    for t in FIXED_SIZES:
        L.append('printf("\\"%s\\": %%zu,\\n", sizeof(%s));' % (t, t))
    for t, f in FIXED_OFFSETS:
        L.append('printf("\\"%s.%s\\": %%zu,\\n", offsetof(%s, %s));' % (t, f, t, f))
    L.append('printf("\\"LOGIN_MAX_LEN\\": %d, \\"PASSWD_MAX_LEN\\": %d, \\"CHARACTER_NAME_MAX_LEN\\": %d, '
             '\\"INVENTORY_MAX_NUM\\": %d\\n}\\n", LOGIN_MAX_LEN, PASSWD_MAX_LEN, CHARACTER_NAME_MAX_LEN, INVENTORY_MAX_NUM);')
    L.append('}')
    cpp = os.path.join(GEN, 'gen_layout.cpp'); exe = os.path.join(GEN, 'gen_layout')
    open(cpp, 'w').write('\n'.join(L) + '\n')
    flags = ['-std=gnu++23', '-DM2_OS_LINUX', '-DNOMINMAX', '-DSODIUM_STATIC', '-DSPDLOG_COMPILED_LIB',
             '-DLUA_USE_POSIX', '-DWIN32_LEAN_AND_MEAN', '-w']
    r = subprocess.run([CXX] + flags + includes() + [cpp, '-o', exe], capture_output=True, text=True)
    if r.returncode:
        sys.exit('gen_layout: Uebersetzen fehlgeschlagen\n' + r.stderr[-3000:])
    data = json.loads(subprocess.run([exe], capture_output=True, text=True, check=True).stdout)
    hdr = {k: v for k, v in data.pop('HEADERS').items() if k != '_'}
    data.update({k: v for k, v in hdr.items() if k.startswith(('CG::', 'GC::'))})
    json.dump(data, open(os.path.join(GEN, 'layout.json'), 'w'), indent=0)
    json.dump(hdr, open(os.path.join(GEN, 'hdr.json'), 'w'), indent=0)
    print('Paket-Layout erzeugt: %d CG-Groessen, %d CG- und %d GC-Kopfnummern (%s)'
          % (len(sizes), len(names['CG']), len(names['GC']), GEN))


if __name__ == '__main__':
    main()
