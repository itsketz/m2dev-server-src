#!/usr/bin/env python3
"""Minimaler Metin2-Testclient (Schluesseltausch, Auth-Login, Kern-Login, Charakter anlegen/waehlen,
Spiel betreten, Laufen, Chat) und Sonden mit kaputten Paketen. [R2-15] aus /tmp/tc ins Repo uebernommen:
Paket-Layout aus $M2T_GEN (tests/harness/gen_layout.py, aus den aktuellen Headern), Ports/Konten aus m2t."""
import ctypes, ctypes.util, json, socket, struct, sys, time, os
import m2t

L = json.load(open(os.path.join(m2t.GEN, 'layout.json')))
_HD = json.load(open(os.path.join(m2t.GEN, 'hdr.json')))
HD = _HD
GC_KNOWN = {v for k, v in _HD.items() if k.startswith('GC::')}
FRAMING_ERRORS = []
so = ctypes.CDLL(os.environ.get('M2T_LIBSODIUM') or ctypes.util.find_library('sodium') or 'libsodium.so.23')
assert so.sodium_init() >= 0
H = lambda n: L[n]
# [R2-15] Absenderadresse der Testverbindungen. NETGUARD (src/game/net_guard.cpp) zaehlt Verbindungsrate,
# Login-Fehlversuche und Sperren je Quell-IP; ohne eigene Adresse sperrt eine Suite (z. B. Fuzz der
# Login-Phase: 60 s Login-Sperre nach 10 Fehlversuchen) alle folgenden. tests/run.py gibt jeder Suite
# eine eigene Adresse aus 127.0.0.0/8 (M2T_CLIENT_IP), die Schutzfunktionen bleiben dabei aktiv.
SOURCE_IP = os.environ.get('M2T_CLIENT_IP') or None

class Conn:
    def __init__(self, port, host='127.0.0.1', timeout=10, src=None):
        src = src or SOURCE_IP
        self.s = socket.create_connection((host, port), timeout=timeout, source_address=(src, 0) if src else None)
        self.buf = b''; self.active = False; self.txc = 0; self.rxc = 0; self.last = (0, 0)

    # --- stream cipher (mirrors SecureCipher::ApplyStreamCipher) ---
    def _xor(self, data, key, nonce, ctr):
        out = bytearray(data); p = 0; n = len(out)
        off = ctr % 64
        if off and n:
            ks = ctypes.create_string_buffer(64)
            so.crypto_stream_xchacha20_xor_ic(ks, ks, ctypes.c_ulonglong(64), nonce, ctypes.c_uint64(ctr // 64), key)
            use = min(n, 64 - off)
            for i in range(use): out[i] ^= ks.raw[off + i]
            p = use; ctr += use
        if p < n:
            seg = ctypes.create_string_buffer(bytes(out[p:]), n - p)
            so.crypto_stream_xchacha20_xor_ic(seg, seg, ctypes.c_ulonglong(n - p), nonce, ctypes.c_uint64(ctr // 64), key)
            out[p:] = seg.raw[:n - p]; ctr += n - p
        return bytes(out), ctr

    def send_raw(self, data):
        if self.active:
            data, self.txc = self._xor(data, self.tx, self.txn, self.txc)
        self.s.sendall(data)

    def send(self, header, payload=b'', length=None):
        if length is None: length = 4 + len(payload)
        self.send_raw(struct.pack('<HH', header, length) + payload)

    def _fill(self, timeout):
        self.s.settimeout(timeout)
        d = self.s.recv(65536)
        if not d: raise ConnectionError('closed by server')
        if self.active:
            d, self.rxc = self._xor(d, self.rx, self.rxn, self.rxc)
        self.buf += d

    def recv(self, timeout=10):
        end = time.time() + timeout
        while True:
            if len(self.buf) >= 4:
                h, ln = struct.unpack_from('<HH', self.buf)
                if ln < 4: raise ValueError('bad length %d header %d' % (ln, h))
                if h not in GC_KNOWN:
                    FRAMING_ERRORS.append((h, ln, self.last))
                    raise ValueError('framing: unknown GC header 0x%04X after 0x%04X' % (h, self.last[0]))
                if len(self.buf) >= ln:
                    pkt = self.buf[:ln]; self.buf = self.buf[ln:]; self.last = (h, ln)
                    if h == H('GC::PING'):
                        self.send(H('CG::PONG')); continue
                    return h, pkt
            left = end - time.time()
            if left <= 0: raise TimeoutError('no packet')
            self._fill(left)

    def wait(self, want, timeout=15):
        seen = []
        end = time.time() + timeout
        while time.time() < end:
            h, p = self.recv(end - time.time())
            seen.append(h)
            if h in want: return h, p, seen
            if h == H('GC::KEY_COMPLETE') and not self.active:
                self._activate()
        raise TimeoutError('waiting for %s, seen %s' % (want, seen))

    def handshake(self):
        h, p = self.recv()
        while h == H('GC::PHASE'): h, p = self.recv()
        assert h == H('GC::KEY_CHALLENGE'), h
        spk = p[4:36]; chal = p[36:68]
        self.server_time = struct.unpack_from('<I', p, 68)[0]; self.t0 = time.time()
        pk = ctypes.create_string_buffer(32); sk = ctypes.create_string_buffer(32)
        so.crypto_kx_keypair(pk, sk)
        rx = ctypes.create_string_buffer(32); tx = ctypes.create_string_buffer(32)
        assert so.crypto_kx_client_session_keys(rx, tx, pk, sk, spk) == 0
        self.rx, self.tx = rx.raw, tx.raw
        resp = ctypes.create_string_buffer(32)
        so.crypto_auth(resp, chal, ctypes.c_ulonglong(32), self.tx)
        self.send(H('CG::KEY_RESPONSE'), pk.raw + resp.raw)
        self.txn = b'\x02' + b'\0' * 23; self.rxn = b'\x01' + b'\0' * 23
        h, p = self.recv()
        assert h == H('GC::KEY_COMPLETE'), h
        self._activate()

    def _activate(self):
        self.active = True
        rest = self.buf; self.buf = b''
        if rest:
            rest, self.rxc = self._xor(rest, self.rx, self.rxn, self.rxc); self.buf = rest

    def close(self):
        try: self.s.close()
        except Exception: pass

def cstr(s, n): b = s.encode(); return b[:n].ljust(n, b'\0')

def full_session(login, pw, auth_port=m2t.AUTH_PORT, core_port=m2t.CORE1, charname='KiTest', hold=0):
    log = []
    a = Conn(auth_port); a.handshake(); log.append('auth: handshake ok')
    a.send(H('CG::LOGIN3'), cstr(login, L['LOGIN_MAX_LEN'] + 1) + cstr(pw, L['PASSWD_MAX_LEN'] + 1))
    h, p, seen = a.wait({H('GC::AUTH_SUCCESS'), H('GC::LOGIN_FAILURE')})
    if h == H('GC::LOGIN_FAILURE'): raise RuntimeError('auth failure ' + p[4:].split(b'\0')[0].decode())
    key, res = struct.unpack_from('<IB', p, 4); log.append('auth: success key=%u result=%u' % (key, res)); a.close()

    c = Conn(core_port); c.handshake(); log.append('core: handshake ok')
    c.send(H('CG::LOGIN2'), cstr(login, L['LOGIN_MAX_LEN'] + 1) + struct.pack('<I', key))
    h, p, seen = c.wait({H('GC::LOGIN_SUCCESS4'), H('GC::LOGIN_FAILURE')})
    if h == H('GC::LOGIN_FAILURE'): raise RuntimeError('core login failure ' + p[4:].split(b'\0')[0].decode())
    sz = L['TSimplePlayer']; base = L['TPacketGCLoginSuccess.players']
    slots = [struct.unpack_from('<I', p, base + i * sz)[0] for i in range(4)]
    log.append('core: login success, slots %s' % slots)
    if not any(slots):
        c.send(H('CG::EMPIRE'), bytes([1]))
        c.wait({H('GC::EMPIRE')})  # the real client waits for the empire confirmation
        c.send(H('CG::CHARACTER_CREATE'), bytes([0]) + cstr(charname, L['CHARACTER_NAME_MAX_LEN'] + 1) + struct.pack('<HBBBBB', 0, 0, 0, 0, 0, 0))
        h, p, seen = c.wait({H('GC::PLAYER_CREATE_SUCCESS'), H('GC::PLAYER_CREATE_FAILURE')})
        if h != H('GC::PLAYER_CREATE_SUCCESS'): raise RuntimeError('create failed, len %d' % len(p))
        log.append('core: character created')
    c.send(H('CG::CHARACTER_SELECT'), bytes([0]))
    h, p, seen = c.wait({H('GC::MAIN_CHARACTER')})
    x, y = struct.unpack_from('<ii', p, L['TPacketGCMainCharacter.lx']); log.append('core: main character at %d,%d' % (x, y))
    c.send(H('CG::CLIENT_VERSION'), cstr('metin2client.exe', 33) + cstr('1215955205', 33))
    c.send(H('CG::ENTERGAME'))
    # drain initial burst
    n = 0; end = time.time() + 10   # [R2-15] hoechstens 10 s (der Kern sendet laufend, 3 s Stille kommt evtl. nie)
    try:
        while time.time() < end: c.recv(3); n += 1
    except TimeoutError: pass
    log.append('core: in game, %d packets received' % n)
    for i in range(5):
        c.send(H('CG::MOVE'), struct.pack('<BBBiiI', 1, 0, 0, x + 100 * (i + 1), y, (c.server_time + int((time.time() - c.t0) * 1000)) & 0xffffffff))
        time.sleep(0.2)
    msg = b'hallo test\0'
    c.send(H('CG::CHAT'), bytes([0]) + msg)
    end = time.time() + 6
    try:
        while time.time() < end: c.recv(2); n += 1
    except TimeoutError: pass
    log.append('core: moved + chatted, connection alive')
    if hold:
        end = time.time() + hold
        try:
            while time.time() < end:
                try: c.recv(2)
                except TimeoutError: pass
        except (ConnectionError, OSError) as e:
            log.append('core: server closed connection during hold (%s)' % e)
    c.close()
    return log

def probe(port, name, raw_after_handshake=None, raw_plain=None, handshake=False):
    """Send a malformed frame; return whether the server closed the connection."""
    c = Conn(port, timeout=5)
    if handshake: c.handshake()
    else:
        while c.recv()[0] != H('GC::KEY_CHALLENGE'): pass
    if raw_plain is not None: c.s.sendall(raw_plain)
    if raw_after_handshake is not None: c.send_raw(raw_after_handshake)
    closed = False
    try:
        while True: c.recv(4)
    except ConnectionError: closed = True
    except (TimeoutError, socket.timeout): closed = False
    except OSError: closed = True
    c.close()
    return closed

if __name__ == '__main__':
    acc = m2t.acc()
    mode = sys.argv[1] if len(sys.argv) > 1 else 'all'
    res = {}
    if mode == 'hold':
        for line in full_session(acc[0], acc[1], hold=120): print(line, flush=True)
    if mode in ('all', 'session'):
        for line in full_session(acc[0], acc[1]): print(line)
    if mode in ('all', 'probe'):
        # STATE_CHECKER as the real client sends it (4 bytes) must be answered
        c = Conn(m2t.CORE1, timeout=5)
        while c.recv()[0] != H('GC::KEY_CHALLENGE'): pass
        c.send(H('CG::STATE_CHECKER'))
        try:
            h, p, seen = c.wait({H('GC::RESPOND_CHANNELSTATUS')}, 5); res['state_checker_4byte_answered'] = True
        except Exception as e: res['state_checker_4byte_answered'] = 'NO (%s)' % e
        c.close()
        res['short_key_response_closed'] = probe(m2t.CORE1, 'short', raw_plain=struct.pack('<HH', H('CG::KEY_RESPONSE'), 4))
        res['length_below_4_closed'] = probe(m2t.CORE1, 'len2', raw_plain=struct.pack('<HH', H('CG::PONG'), 2))
        res['unknown_header_closed'] = probe(m2t.CORE1, 'unk', raw_plain=struct.pack('<HH', 0x7777, 4))
        res['oversized_length_closed'] = probe(m2t.CORE1, 'big', raw_plain=struct.pack('<HH', H('CG::PONG'), 65535))
        res['short_login3_on_auth_closed'] = probe(m2t.AUTH_PORT, 'short3', raw_after_handshake=struct.pack('<HH', H('CG::LOGIN3'), 6) + b'ab', handshake=True)
        res['garbage_closed'] = probe(m2t.CORE1, 'garbage', raw_plain=os.urandom(512))
        # connection churn
        t = time.time(); ok = 0
        for i in range(200):
            try:
                s = socket.create_connection(('127.0.0.1', m2t.CORE1), timeout=2, source_address=(SOURCE_IP, 0) if SOURCE_IP else None); s.close(); ok += 1
            except OSError: pass
        res['connect_churn_200'] = '%d ok in %.1fs' % (ok, time.time() - t)
        for k, v in res.items(): print('probe:', k, '=', v)
