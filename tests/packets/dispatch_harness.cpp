// [2b-10] Host-Testgeruest ([R2-15] aus /tmp/cl2b10 nach tests/packets, Aufruf run_dispatch.sh): DispatchPacket alt (Stand vor [2b-10]) vs. neu.
// Bindet die ECHTEN Dateien ein: src/EterLib/PacketReadLimit.h, src/EterLib/RingBuffer.h,
// src/UserInterface/PacketLengthGuard.h. Peek/Recv/Begin/EndPacketLimit/ClearRecvBuffer/
// DecryptPendingRecvData sind 1:1 aus src/EterLib/NetStream.cpp uebernommen (ohne Socket),
// DispatchPacket alt/neu aus src/UserInterface/PythonNetworkStream.cpp (ohne Python/Log).
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "RingBuffer.h"
#include "PacketReadLimit.h"
#include "PacketLengthGuard.h"

typedef uint32_t DWORD; typedef unsigned int UINT;

static int g_reports = 0;
static bool g_quiet = false;
static void TraceError(const char* fmt, ...)
{
	++g_reports;
	if (g_quiet) return;
	va_list a; va_start(a, fmt); fprintf(stdout, "    TraceError: "); vfprintf(stdout, fmt, a); fprintf(stdout, "\n"); va_end(a);
}

// ------------------------------------------------------------------ Strom (wie CNetworkStream)
struct HStream
{
	RingBuffer m_recvBuf;
	CPacketReadLimit m_kPacketLimit;
	bool m_bCipher = false;
	uint32_t m_uServerKs = 0, m_uClientKs = 0; // Schluesselstrom-Positionen (Nachbildung XChaCha20)
	bool m_bLegacy = false;                    // true = Verhalten vor [2b-10] (keine Grenze)

	static uint8_t Ks(uint32_t i) { return (uint8_t) (i * 7u + 3u); }

	// Server -> Netz -> recv(): ab Aktivierung verschluesselt; Client entschluesselt beim Empfang
	void Feed(const std::vector<uint8_t>& v, bool bEncryptedByServer = false)
	{
		std::vector<uint8_t> w = v;
		if (bEncryptedByServer) for (auto& b : w) b ^= Ks(m_uServerKs++);
		if (m_bCipher) for (auto& b : w) b ^= Ks(m_uClientKs++);
		m_recvBuf.Write(w.data(), w.size());
	}
	void DecryptInPlace(uint8_t* p, size_t n) { for (size_t i = 0; i < n; ++i) p[i] ^= Ks(m_uClientKs++); }

	// ---- aus NetStream.cpp
	void DecryptPendingRecvData()
	{
		if (!m_bLegacy)
		{
			const size_t uPacketRest = m_kPacketLimit.Remaining();
			if (uPacketRest > 0 && m_recvBuf.Discard(uPacketRest))
				m_kPacketLimit.DiscardRest();
		}
		size_t remaining = m_recvBuf.ReadableBytes();
		if (remaining > 0 && m_bCipher)
			DecryptInPlace(m_recvBuf.DataAt(m_recvBuf.ReadPos()), remaining);
	}
	void ClearRecvBuffer() { m_recvBuf.Clear(); m_kPacketLimit.Reset(); }
	bool Peek(int size)
	{
		if (!m_bLegacy && !m_kPacketLimit.Allow(size)) return false;
		return m_recvBuf.HasBytes(static_cast<size_t>(size));
	}
	bool Peek(int size, void* p)
	{
		if (!m_bLegacy && !m_kPacketLimit.Allow(size)) return false;
		return m_recvBuf.Peek(p, static_cast<size_t>(size));
	}
	bool Recv(int size)
	{
		if (!Peek(size)) return false;
		m_recvBuf.Discard(static_cast<size_t>(size));
		m_kPacketLimit.Consume(size);
		return true;
	}
	bool Recv(int size, void* p)
	{
		if (!Peek(size, p)) return false;
		m_recvBuf.Discard(static_cast<size_t>(size));
		m_kPacketLimit.Consume(size);
		return true;
	}
	void BeginPacketLimit(size_t n) { m_kPacketLimit.Begin(n); }
	void EndPacketLimit(bool& rLimitLost, size_t& rUnread, bool& rOverread, size_t& rOverreadRequest)
	{
		rLimitLost = !m_kPacketLimit.IsActive();
		rOverread = m_kPacketLimit.IsOverread();
		rOverreadRequest = m_kPacketLimit.OverreadRequest();
		const size_t uRest = m_kPacketLimit.Remaining();
		rUnread = uRest + m_kPacketLimit.Discarded();
		m_kPacketLimit.Reset();
		if (uRest > 0)
			m_recvBuf.Discard(uRest);
	}
	size_t Readable() const { return m_recvBuf.ReadableBytes(); }
	void Disconnect() { ClearRecvBuffer(); }
};

// ------------------------------------------------------------------ Handler-Tabelle
struct Entry { std::function<bool(HStream&)> fn; uint16_t minSize; bool exitPhase; std::string name; };
typedef std::map<uint16_t, Entry> Table;

#pragma pack(push, 1)
struct TFrame { uint16_t header, length; };
#pragma pack(pop)

static bool g_quit = false;

// Stand vor [2b-10]
static bool Dispatch_Old(HStream& s, const Table& t)
{
	uint16_t header;
	if (!s.Peek(2, &header)) return false;
	while (0 == header) { if (!s.Recv(2, &header)) return false; if (!s.Peek(2, &header)) return false; }
	auto it = t.find(header);
	if (it == t.end()) { TraceError("Unknown packet header: 0x%04X", header); s.ClearRecvBuffer(); return false; }
	TFrame f; if (!s.Peek(4, &f)) return false;
	if (f.length < 4 || f.length > 65000) { TraceError("Invalid packet length %u", f.length); s.ClearRecvBuffer(); g_quit = true; return false; }
	if (!s.Peek(f.length)) return false;
	bool ret = it->second.fn(s);
	if (!ret || it->second.exitPhase) return false;
	return true;
}

// Stand nach [2b-10] (PythonNetworkStream.cpp DispatchPacket)
static bool Dispatch_New(HStream& s, const Table& t)
{
	uint16_t header;
	if (!s.Peek(2, &header)) return false;
	while (0 == header) { if (!s.Recv(2, &header)) return false; if (!s.Peek(2, &header)) return false; }
	auto it = t.find(header);
	if (it == t.end()) { TraceError("Unknown packet header: 0x%04X", header); s.ClearRecvBuffer(); return false; }
	TFrame f; if (!s.Peek(4, &f)) return false;
	if (f.length < 4 || f.length > 65000) { TraceError("Invalid packet length %u", f.length); s.ClearRecvBuffer(); g_quit = true; return false; }
	if (!s.Peek(f.length)) return false;

	const Entry kEntry = it->second;
	const PacketGuard::SRunResult r = PacketGuard::RunHandler(s, f.length, kEntry.minSize, [&]() { return kEntry.fn(s); });
	if (r.eRun == PacketGuard::ERun::TOO_SHORT)
	{
		TraceError("DispatchPacket: header 0x%04X length %u < Mindestgroesse %u, Paket verworfen", header, f.length, kEntry.minSize);
		return true;
	}
	if (r.bOverread) TraceError("DispatchPacket: header 0x%04X length %u: Handler wollte %u Byte ueber das Paketende hinaus lesen (abgewiesen)", header, f.length, (UINT) r.uOverreadRequest);
	if (r.uUnread > 0) TraceError("DispatchPacket: header 0x%04X length %u: %u Byte nicht gelesen, verworfen (Handler-Rueckgabe %d)", header, f.length, (UINT) r.uUnread, r.bHandlerResult ? 1 : 0);
	if (!r.bHandlerResult || kEntry.exitPhase) return false;
	return true;
}

// ------------------------------------------------------------------ Pakete / Handler
static const uint16_t H_CTRL = 0x0FFF;     // Kontrollpaket: header,length,uint32 marker
static std::vector<uint32_t> g_ctrlSeen;
static std::vector<std::string> g_handled;

static std::vector<uint8_t> Pkt(uint16_t header, uint16_t length, uint8_t fill = 0xAB)
{
	std::vector<uint8_t> v(length < 4 ? 4 : length, fill);
	memcpy(&v[0], &header, 2); memcpy(&v[2], &length, 2);
	return v;
}
static std::vector<uint8_t> Ctrl(uint32_t marker) { auto v = Pkt(H_CTRL, 8); memcpy(&v[4], &marker, 4); return v; }
static void Append(std::vector<uint8_t>& a, const std::vector<uint8_t>& b) { a.insert(a.end(), b.begin(), b.end()); }

static bool H_Ctrl(HStream& s) { uint8_t b[8]; if (!s.Recv(8, b)) return false; uint32_t m; memcpy(&m, b + 4, 4); g_ctrlSeen.push_back(m); return true; }
// Handler fester Groesse (Recv(sizeof(T), &x)), wie die meisten Client-Handler
static std::function<bool(HStream&)> H_Fixed(int n, const std::string& name)
{ return [n, name](HStream& s) { std::vector<uint8_t> b(n); if (!s.Recv(n, b.data())) return false; g_handled.push_back(name); return true; }; }
// Handler variabler Groesse: Kopf, dann length - Kopf (z. B. Script, Land, Gilde-Unterpakete)
static std::function<bool(HStream&)> H_Var(int head, const std::string& name)
{
	return [head, name](HStream& s) {
		std::vector<uint8_t> b(head); if (!s.Recv(head, b.data())) return false;
		uint16_t len; memcpy(&len, &b[2], 2);
		if (len < head) return false;               // wie RecvScriptPacket "SizeError"
		std::vector<uint8_t> r(len - head + 1);
		if (len > head && !s.Recv(len - head, r.data())) return false;
		g_handled.push_back(name); return true; };
}
// RecvDuelStartPacket: count aus length, Recv ohne Pruefung
static bool H_Duel(HStream& s)
{
	uint8_t h[4]; if (!s.Recv(4, h)) return false; uint16_t len; memcpy(&len, h + 2, 2);
	DWORD count = (len - 4) / 4; DWORD v;
	for (DWORD i = 0; i < count; ++i) s.Recv(4, &v);
	g_handled.push_back("DUEL_START"); return true;
}
// RecvSyncPositionPacket
static bool H_Sync(HStream& s)
{
	uint8_t h[4]; if (!s.Recv(4, h)) return false; uint16_t len; memcpy(&len, h + 2, 2);
	UINT n = (len - 4) / 12; uint8_t e[12];
	for (UINT i = 0; i < n; ++i) if (!s.Recv(12, e)) return false;
	g_handled.push_back("SYNC_POSITION"); return true;
}
// RecvNPCList: Anzahl aus dem Paket (nur assert gegen length)
static bool H_NPC(HStream& s)
{
	uint8_t h[6]; if (!s.Recv(6, h)) return false; uint16_t count; memcpy(&count, h + 4, 2);
	uint8_t e[78];
	for (int i = 0; i < count; ++i) if (!s.Recv(78, e)) return false;
	g_handled.push_back("NPC_POSITION"); return true;
}
// RecvChatPacket mit der echten PacketLengthGuard.h ([2a-13])
static bool H_Chat(HStream& s)
{
	uint8_t head[10]; size_t uChatSize; uint16_t wLength;
	switch (PacketGuard::RecvHead(s, head, sizeof(head), uChatSize, wLength))
	{
		case PacketGuard::EHead::NEED_DATA: return false;
		case PacketGuard::EHead::SKIPPED: TraceError("RecvChatPacket: length %u < 10, Paket verworfen", wLength); return true;
		case PacketGuard::EHead::OK: break;
	}
	char buf[1024 + 1]; size_t uDropped;
	if (!PacketGuard::RecvString(s, uChatSize, buf, sizeof(buf), uDropped)) return false;
	g_handled.push_back("CHAT"); return true;
}
// Handler trennt die Verbindung (z. B. Disconnect/Connect bei Warp/Auth)
static bool H_Disconnect(HStream& s) { uint8_t h[5]; if (!s.Recv(5, h)) return false; s.Disconnect(); g_handled.push_back("DISCONNECT"); return false; }
// RecvKeyComplete: Recv(76), Schluessel aktivieren, ausstehende Daten entschluesseln
static bool H_KeyComplete(HStream& s) { uint8_t b[76]; if (!s.Recv(76, b)) return false; s.m_bCipher = true; s.DecryptPendingRecvData(); g_handled.push_back("KEY_COMPLETE"); return true; }

struct RegRow { const char* name; int cl; int sv; int var; int sent; };
static const RegRow g_reg[] = {
#include "reg_table.inc"
};

static Table g_tab;
static std::map<std::string, uint16_t> g_id;
static void BuildTable()
{
	uint16_t id = 0x0100;
	for (const RegRow& r : g_reg)
	{
		std::string n = r.name;
		Entry e; e.minSize = (uint16_t) r.cl; e.exitPhase = (n == "PHASE" || n == "KEY_CHALLENGE"); e.name = n;
		if (n == "DUEL_START") e.fn = H_Duel;
		else if (n == "SYNC_POSITION") e.fn = H_Sync;
		else if (n == "NPC_POSITION") e.fn = H_NPC;
		else if (n == "CHAT") e.fn = H_Chat;
		else if (n == "KEY_COMPLETE") e.fn = H_KeyComplete;
		else if (r.var) e.fn = H_Var(r.cl, n);
		else e.fn = H_Fixed(r.cl, n);
		g_id[n] = id; g_tab[id++] = e;
	}
	g_tab[H_CTRL] = { H_Ctrl, 8, false, "CTRL" };
	g_tab[0x0EEE] = { H_Disconnect, 5, false, "DISCONNECT" };
	g_tab[0x0EEF] = { H_Fixed(17, "WAR_SCORE_CLIENT17"), 5, false, "WAR_SCORE_CLIENT17" }; // Gilde WAR_SCORE: Client liest 5+12
}

// Gueltiges Paket mit Server-Groesse (fest: sizeof; variabel: Kopf + gueltige Nutzdaten)
static std::vector<uint8_t> ValidPacket(const RegRow& r)
{
	const uint16_t id = g_id[r.name];
	std::string n = r.name;
	if (n == "DUEL_START") return Pkt(id, 4 + 8);
	if (n == "SYNC_POSITION") return Pkt(id, 4 + 3 * 12);
	if (n == "NPC_POSITION") { auto v = Pkt(id, 6 + 2 * 78); uint16_t c = 2; memcpy(&v[4], &c, 2); return v; }
	if (n == "CHAT") return Pkt(id, 10 + 20, 'x');
	if (r.var) return Pkt(id, (uint16_t) (r.sv + 11));
	return Pkt(id, (uint16_t) r.sv);
}

// ------------------------------------------------------------------ Ablauf
typedef bool (*DispatchFn)(HStream&, const Table&);
static int Run(HStream& s, DispatchFn d, int maxCalls = 100000)
{
	int n = 0; size_t before;
	do { before = s.Readable(); if (!d(s, g_tab)) { if (s.Readable() == before || s.Readable() == 0) break; } } while (++n < maxCalls && s.Readable() > 0);
	return n;
}
static void Reset() { g_ctrlSeen.clear(); g_handled.clear(); g_reports = 0; g_quit = false; }

static int g_fail = 0, g_pass = 0;
static void Check(bool ok, const char* what, const std::string& detail = "")
{
	if (ok) { ++g_pass; return; }
	++g_fail; printf("  FEHLER: %s %s\n", what, detail.c_str());
}

// Ein Fall: Paket(e) + Kontrollpaket einspeisen, verarbeiten (wiederholt, wie Bild fuer Bild)
struct Outcome { bool ctrlOk; size_t left; int reports; std::vector<std::string> handled; bool quit; };
static Outcome Case(DispatchFn d, bool legacy, const std::vector<uint8_t>& data, uint32_t marker)
{
	Reset(); HStream s; s.m_bLegacy = legacy;
	std::vector<uint8_t> all = data; Append(all, Ctrl(marker));
	s.Feed(all);
	for (int frame = 0; frame < 4 && s.Readable() > 0; ++frame) Run(s, d);
	Outcome o; o.ctrlOk = (!g_ctrlSeen.empty() && g_ctrlSeen.back() == marker); o.left = s.Readable(); o.reports = g_reports; o.handled = g_handled; o.quit = g_quit;
	return o;
}

int main(int argc, char** argv)
{
	BuildTable();
	const bool verbose = argc > 1 && std::string(argv[1]) == "-v";
	g_quiet = !verbose;
	const size_t N = sizeof(g_reg) / sizeof(g_reg[0]);

	// 1) gueltige Pakete jedes registrierten Headers (Groesse laut Server-Struktur)
	{
		int okNew = 0, okOld = 0, repNew = 0;
		for (size_t i = 0; i < N; ++i)
		{
			if (std::string(g_reg[i].name) == "KEY_COMPLETE") { okNew++; okOld++; continue; } // schaltet Verschluesselung ein: Fall 8
			auto v = ValidPacket(g_reg[i]);
			Outcome on = Case(Dispatch_New, false, v, 1000 + i);
			Outcome oo = Case(Dispatch_Old, true, v, 1000 + i);
			bool same = on.handled == oo.handled;
			Check(on.ctrlOk && on.left == 0 && on.reports == 0 && on.handled.size() == 1 && same, "gueltig", g_reg[i].name);
			okNew += on.ctrlOk && on.reports == 0; okOld += oo.ctrlOk; repNew += on.reports;
		}
		printf("[1] gueltige Pakete: %zu Header | neu: %d/%zu Kontrollpaket intakt, %d Meldungen | alt: %d/%zu intakt | Handler-Aufrufe alt == neu\n", N, okNew, N, repNew, okOld, N);
	}

	// 2) length = minSize - 1 (nur wo >= 4; minSize 4 -> Fall 2b)
	{
		int cases = 0, okNew = 0, okOld = 0, handledOld = 0;
		for (size_t i = 0; i < N; ++i)
		{
			if (g_reg[i].cl - 1 < 4) continue;
			++cases;
			auto v = Pkt(g_id[g_reg[i].name], (uint16_t) (g_reg[i].cl - 1));
			Outcome on = Case(Dispatch_New, false, v, 2000 + i);
			Outcome oo = Case(Dispatch_Old, true, v, 2000 + i);
			Check(on.ctrlOk && on.left == 0 && on.handled.empty() && on.reports == 1, "minSize-1 neu", g_reg[i].name);
			okNew += on.ctrlOk; okOld += oo.ctrlOk; handledOld += !oo.handled.empty();
		}
		printf("[2] length = minSize-1: %d Header | neu: %d/%d verworfen + 1 Meldung, Kontrollpaket intakt, Handler nicht aufgerufen | alt: Kontrollpaket intakt nur %d/%d, Handler mit falschen Daten aufgerufen %d/%d\n",
			cases, okNew, cases, okOld, cases, handledOld, cases);
		// 2b) length 3 (< Rahmen): unveraendert DispatchPacket-Pruefung (Trennen)
		Outcome on = Case(Dispatch_New, false, Pkt(g_id["LAND_LIST"], 3), 2999);
		Check(on.quit && on.left == 0, "length 3");
		printf("[2b] length 3: wie bisher 'Invalid packet length' + Beenden (neu: quit=%d)\n", on.quit);
	}

	// 3) Handler liest zu viel (NPC count 5, nur 2 Elemente; Duel length nicht Vielfaches von 4 ist Fall 4)
	{
		auto v = Pkt(g_id["NPC_POSITION"], 6 + 2 * 78); uint16_t c = 5; memcpy(&v[4], &c, 2);
		for (int k = 0; k < 30; ++k) Append(v, Ctrl(3100 + k)); // 240 Byte Folgepakete
		Outcome on = Case(Dispatch_New, false, v, 3001);
		size_t nNew = g_ctrlSeen.size();
		Outcome oo = Case(Dispatch_Old, true, v, 3001);
		size_t nOld = g_ctrlSeen.size();
		Check(nNew == 31 && on.left == 0 && on.reports == 1, "zu viel lesen neu");
		printf("[3] NPC count 5 bei 2 Elementen + 31 Folgepakete: neu %zu/31 Folgepakete verarbeitet, Rest=%zu, Meldungen=%d | alt %zu/31 (Folgepakete als NPC-Daten gelesen)\n",
			nNew, on.left, on.reports, nOld);
		// Script mit length < Kopf ist Fall 2; Chat ueber PacketLengthGuard: zu langer Text
		auto ch = Pkt(g_id["CHAT"], 10 + 2000, 'y');
		on = Case(Dispatch_New, false, ch, 3002);
		Check(on.ctrlOk && on.left == 0 && on.reports == 0, "chat 2000 neu");
		printf("[3b] Chat 2000 Byte (PacketLengthGuard kuerzt, liest genau length): neu ctrl=%d Meldungen(DispatchPacket)=%d\n", on.ctrlOk, on.reports);
	}

	// 4) Handler liest zu wenig
	{
		auto v = Pkt(0x0EEF, 5 + 16); // Server WAR_SCORE: 5 + 4 + 4 + sizeof(long)=8
		Outcome on = Case(Dispatch_New, false, v, 4001);
		Outcome oo = Case(Dispatch_Old, true, v, 4001);
		Check(on.ctrlOk && on.left == 0 && on.reports == 1, "zu wenig neu");
		printf("[4] Gilde WAR_SCORE 21 Byte, Client liest 17: neu ctrl=%d Rest=%zu Meldungen=%d | alt ctrl=%d (4 Byte als naechster Header -> 'Unknown packet header', Puffer geleert)\n",
			on.ctrlOk, on.left, on.reports, oo.ctrlOk);
		auto d = Pkt(g_id["DUEL_START"], 4 + 6); // 6 Byte: 1 VID + 2 Rest
		on = Case(Dispatch_New, false, d, 4002);
		oo = Case(Dispatch_Old, true, d, 4002);
		Check(on.ctrlOk && on.left == 0 && on.reports == 1, "duel rest neu");
		printf("[4b] DUEL_START length 10: neu ctrl=%d Meldungen=%d | alt ctrl=%d\n", on.ctrlOk, on.reports, oo.ctrlOk);
	}

	// 5) Teilweise Ankunft: jedes gueltige Paket byteweise einspeisen
	{
		int ok = 0;
		for (size_t i = 0; i < N; ++i)
		{
			Reset(); HStream s;
			auto v = ValidPacket(g_reg[i]);
			bool good = true;
			for (size_t b = 0; b < v.size(); ++b)
			{
				s.Feed(std::vector<uint8_t>(1, v[b]));
				Run(s, Dispatch_New);
				if (b + 1 < v.size() && (s.Readable() != b + 1 || !g_handled.empty())) good = false; // nichts verbraucht
			}
			good = good && s.Readable() == 0 && g_handled.size() == 1 && g_reports == 0;
			Check(good, "teilweise", g_reg[i].name); ok += good;
		}
		printf("[5] teilweise Ankunft (byteweise): %d/%zu Header: bis zum letzten Byte nichts verbraucht, dann genau 1 Aufruf, 0 Meldungen\n", ok, N);
	}

	// 6) Pakete direkt hintereinander (alle Header + Kontrollpakete in einem Puffer)
	{
		Reset(); HStream s; std::vector<uint8_t> all; std::vector<std::string> expect;
		for (size_t i = 0; i < N; ++i)
		{
			if (std::string(g_reg[i].name) == "KEY_COMPLETE") continue; // schaltet Verschluesselung ein (Fall 8)
			Append(all, ValidPacket(g_reg[i])); expect.push_back(g_reg[i].name); Append(all, Ctrl(6000 + i));
		}
		s.Feed(all);
		for (int frame = 0; frame < 1000 && s.Readable() > 0; ++frame) Run(s, Dispatch_New);
		Check(g_handled == expect && g_ctrlSeen.size() == expect.size() && s.Readable() == 0 && g_reports == 0, "hintereinander");
		printf("[6] hintereinander: %zu Pakete + %zu Kontrollpakete, Reihenfolge korrekt=%d, Rest=%zu, Meldungen=%d\n", expect.size(), g_ctrlSeen.size(), g_handled == expect, s.Readable(), g_reports);
	}

	// 7) Handler trennt die Verbindung im Handler (Puffer geleert): kein Ueberspringen, kein Absturz
	{
		Reset(); HStream s; auto v = Pkt(0x0EEE, 40); Append(v, Ctrl(7001)); s.Feed(v);
		Run(s, Dispatch_New);
		Check(s.Readable() == 0 && !s.m_kPacketLimit.IsActive() && g_reports == 0, "disconnect");
		printf("[7] Trennen im Handler: Rest=%zu, Grenze aktiv=%d, Meldungen=%d\n", s.Readable(), s.m_kPacketLimit.IsActive(), g_reports);
		// neue Verbindung danach: Daten werden normal verarbeitet
		s.Feed(Ctrl(7002)); Run(s, Dispatch_New);
		Check(g_ctrlSeen.size() == 1 && g_ctrlSeen[0] == 7002, "nach disconnect");
	}

	// 8) KEY_COMPLETE mit 3 ueberzaehligen Byte, danach verschluesseltes Kontrollpaket
	for (int legacy = 0; legacy < 3; ++legacy)
	{
		const int extra = legacy == 2 ? 0 : 3;
		Reset(); HStream s; s.m_bLegacy = legacy == 1;
		auto kc = Pkt(g_id["KEY_COMPLETE"], (uint16_t) (76 + extra));
		s.Feed(kc); s.Feed(Ctrl(8001), true);
		for (int frame = 0; frame < 3 && s.Readable() > 0; ++frame) Run(s, legacy == 1 ? Dispatch_Old : Dispatch_New);
		if (legacy != 1) Check(g_ctrlSeen.size() == 1 && g_ctrlSeen[0] == 8001 && g_reports == (extra ? 1 : 0) && s.Readable() == 0, "key_complete neu");
		printf("[8] KEY_COMPLETE length %d (%s): Kontrollpaket nach Aktivierung lesbar=%d, Meldungen=%d\n", 76 + extra, legacy == 1 ? "alt" : "neu", g_ctrlSeen.size() == 1 && g_ctrlSeen[0] == 8001, g_reports);
	}

	// 9) exitPhase: Schleife endet nach PHASE, naechstes Paket bleibt fuer den naechsten Aufruf
	{
		Reset(); HStream s; auto v = ValidPacket(g_reg[0]); v.clear();
		Append(v, Pkt(g_id["PHASE"], 5)); Append(v, Ctrl(9001)); s.Feed(v);
		bool r = Dispatch_New(s, g_tab);
		Check(!r && s.Readable() == 8 && g_handled.size() == 1, "exitPhase");
		printf("[9] exitPhase: Rueckgabe=%d, Rest=%zu (Kontrollpaket wartet)\n", r, s.Readable());
	}

	// 10) Neben-Verbindungen: PacketGuard::RunFramed (Anmeldung, Gildenzeichen)
	{
		auto framed = [](HStream& s, size_t minSize, std::function<bool(HStream&)> fn, PacketGuard::SRunResult& r) {
			uint16_t h = 0, l = 0; return PacketGuard::RunFramed(s, minSize, [&]() { return fn(s); }, r, h, l); };
		PacketGuard::SRunResult r;
		Reset(); HStream s; auto v = Pkt(0x0101, 13); v.resize(10); s.Feed(v);
		auto e = framed(s, 13, H_Fixed(13, "LOGIN_FAILURE"), r);
		Check(e == PacketGuard::EFramed::NEED_DATA && s.Readable() == 10, "framed teilweise");
		s.Feed(std::vector<uint8_t>(3, 0xAB)); e = framed(s, 13, H_Fixed(13, "LOGIN_FAILURE"), r);
		Check(e == PacketGuard::EFramed::DONE && s.Readable() == 0 && r.uUnread == 0 && !r.bOverread, "framed gueltig");
		Reset(); HStream s2; s2.Feed(Pkt(0x0101, 9)); e = framed(s2, 13, H_Fixed(13, "LOGIN_FAILURE"), r);
		Check(e == PacketGuard::EFramed::DONE && r.eRun == PacketGuard::ERun::TOO_SHORT && s2.Readable() == 0, "framed zu kurz");
		Reset(); HStream s3; s3.Feed(Pkt(0x0101, 2)); e = framed(s3, 13, H_Fixed(13, "LOGIN_FAILURE"), r);
		Check(e == PacketGuard::EFramed::BAD_FRAME && s3.Readable() == 4, "framed kaputt");
		Reset(); HStream s4; s4.Feed(Pkt(0x0101, 20)); e = framed(s4, 13, H_Fixed(13, "LOGIN_FAILURE"), r);
		Check(e == PacketGuard::EFramed::DONE && r.uUnread == 7 && s4.Readable() == 0, "framed rest");
		printf("[10] RunFramed: teilweise/gueltig/zu kurz/kaputter Rahmen/zu lang geprueft\n");
	}

	printf("ERGEBNIS: %d bestanden, %d Fehler\n", g_pass, g_fail);
	return g_fail ? 1 : 0;
}
