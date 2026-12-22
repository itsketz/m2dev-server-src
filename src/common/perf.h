#pragma once
// [5a] Leichte Zeitmessung (nur Header, keine Abhaengigkeiten ausser der Standardbibliothek).
//
// - Schalter: CONFIG-Schluessel PERF_LOG (game: CONFIG, db: conf/db.txt) = Ausgabeintervall in Sekunden,
//   0 oder fehlend = aus. Ausgeschaltet kostet ein Messpunkt eine relaxed-Atomic-Lesung (kein Zeitstempel,
//   kein Lock, keine Allokation). Ausgabe ueber eine Senke (game/db: sys_log, Zeilen beginnen mit "PERF").
// - perf::Scope / PERF_SCOPE("name"): misst die Dauer in Mikrosekunden, aggregiert je Name:
//   Anzahl, Summe, Maximum und Verteilung (logarithmische Klassen, je Zweierpotenz vier Stufen -> p50/p95/p99
//   mit hoechstens 25 % Abweichung nach oben). PERF_VALUE("name", n) sammelt beliebige Werte (Warteschlangenlaenge,
//   Anzahl je Tick) auf dieselbe Art.
// - perf::Phase / PERF_PHASE("name"): Start-Phasen (verschachtelbar, immer mitgeschrieben - einige Dutzend Eintraege
//   je Prozessstart; Ausgabe nur mit PERF_LOG).
// - Thread-sicher (Statistiken: relaxed Atomics, Registrierung unter Mutex, einmal je Messpunkt).
#include <algorithm>
#include <atomic>
#include <bit>
#include <cstdarg>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "libthecore/log.h"	// M2_PRINTF_FORMAT ([2a-16])

namespace perf
{
	using Sink = void (*)(const char* c_pszLine);

	// Verteilung: Klasse = 4 * Zweierpotenz + obere zwei Mantissenbits, Werte 0..3 in Klassen 0..3.
	constexpr int kBuckets = 4 * 40;
	// Zeilen je Gruppe (Pakete, Quests, SQL-Abfragen) und Ausgabe, nach Summe im Intervall absteigend
	constexpr int kTopLines = 12;

	struct Stat
	{
		std::string name;
		bool bGauge = false;	// Wert statt Dauer (Ausgabe ohne "us")

		std::atomic<uint64_t> count{0};
		std::atomic<uint64_t> total{0};
		std::atomic<uint64_t> maxv{0};		// seit Start
		std::atomic<uint64_t> imax{0};		// seit der letzten Ausgabe
		std::atomic<uint32_t> bucket[kBuckets];

		// Stand der letzten Ausgabe (nur der Ausgebende liest/schreibt)
		uint64_t sCount = 0;
		uint64_t sTotal = 0;
		uint32_t sBucket[kBuckets];

		Stat() { for (auto& b : bucket) b.store(0, std::memory_order_relaxed); std::memset(sBucket, 0, sizeof(sBucket)); }
	};

	struct PhaseRec
	{
		std::string name;
		int depth;
		uint64_t startUs;	// seit Prozessbeginn
		uint64_t durUs;
		bool done;
	};

	struct State
	{
		std::atomic<bool> enabled{false};
		std::atomic<int> intervalSec{0};
		Sink sink = nullptr;
		std::string proc;
		std::mutex mtx;
		std::deque<Stat> stats;		// stabile Adressen
		std::unordered_map<std::string, Stat*> byName;
		std::vector<PhaseRec> phases;
		int depth = 0;
		uint64_t lastDumpUs = 0;
		std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
	};

	inline State& G()
	{
		static State s;
		return s;
	}

	// Prozessbeginn festhalten, bevor main() laeuft (Startzeitpunkt der Zeitleiste)
	inline const bool g_bProcessStartMarked = (G(), true);

	inline uint64_t NowUs()
	{
		return (uint64_t) std::chrono::duration_cast<std::chrono::microseconds>(
			std::chrono::steady_clock::now() - G().t0).count();
	}

	inline bool Enabled() { return G().enabled.load(std::memory_order_relaxed); }

	// Wanduhr (Mikrosekunden seit 1970): nur fuer Zeitstempel, die zwischen Prozessen verglichen werden
	inline uint64_t EpochUs()
	{
		return (uint64_t) std::chrono::duration_cast<std::chrono::microseconds>(
			std::chrono::system_clock::now().time_since_epoch()).count();
	}

	inline int BucketOf(uint64_t v)
	{
		if (v < 4)
			return (int) v;
		int msb = (int) std::bit_width(v) - 1;
		int idx = 4 * (msb - 1) + (int) ((v >> (msb - 2)) & 3);
		return idx < kBuckets ? idx : kBuckets - 1;
	}

	// obere Grenze (exklusiv) der Klasse
	inline uint64_t BucketUpper(int idx)
	{
		if (idx < 4)
			return (uint64_t) idx + 1;
		int msb = idx / 4 + 1;
		int sub = idx % 4;
		return ((uint64_t) (4 + sub + 1)) << (msb - 2);
	}

	inline Stat* Get(const char* c_pszName, bool bGauge = false)
	{
		State& g = G();
		std::lock_guard<std::mutex> lock(g.mtx);
		auto it = g.byName.find(c_pszName);
		if (it != g.byName.end())
			return it->second;
		g.stats.emplace_back();
		Stat* s = &g.stats.back();
		s->name = c_pszName;
		s->bGauge = bGauge;
		g.byName.emplace(s->name, s);
		return s;
	}

	inline void Add(Stat* s, uint64_t v)
	{
		s->count.fetch_add(1, std::memory_order_relaxed);
		s->total.fetch_add(v, std::memory_order_relaxed);
		s->bucket[BucketOf(v)].fetch_add(1, std::memory_order_relaxed);
		uint64_t m = s->maxv.load(std::memory_order_relaxed);
		while (v > m && !s->maxv.compare_exchange_weak(m, v, std::memory_order_relaxed)) {}
		m = s->imax.load(std::memory_order_relaxed);
		while (v > m && !s->imax.compare_exchange_weak(m, v, std::memory_order_relaxed)) {}
	}

	inline void AddValue(Stat* s, uint64_t v) { if (Enabled()) Add(s, v); }

	// Messpunkt mit Zeitstempel; ausgeschaltet: nur die Lesung von "enabled".
	class Scope
	{
		public:
			explicit Scope(Stat* s) : m_s(Enabled() ? s : nullptr), m_t0(m_s ? NowUs() : 0) {}
			~Scope() { if (m_s) Add(m_s, NowUs() - m_t0); }
			Scope(const Scope&) = delete;
			Scope& operator=(const Scope&) = delete;
			// vorzeitig beenden (Messung bis hier)
			void Stop() { if (m_s) { Add(m_s, NowUs() - m_t0); m_s = nullptr; } }
		private:
			Stat* m_s;
			uint64_t m_t0;
	};

	// Name zur Laufzeit (z. B. Paketname): Nachschlagen nur bei eingeschalteter Messung.
	inline Stat* GetIfEnabled(const char* c_pszName, bool bGauge = false)
	{
		return Enabled() ? Get(c_pszName, bGauge) : nullptr;
	}

	class DynScope
	{
		public:
			explicit DynScope(Stat* s) : m_s(s), m_t0(s ? NowUs() : 0) {}
			~DynScope() { if (m_s) Add(m_s, NowUs() - m_t0); }
			DynScope(const DynScope&) = delete;
			DynScope& operator=(const DynScope&) = delete;
		private:
			Stat* m_s;
			uint64_t m_t0;
	};

	// Start-Phase (immer mitgeschrieben)
	inline size_t PhaseBegin(const char* c_pszName)
	{
		State& g = G();
		std::lock_guard<std::mutex> lock(g.mtx);
		g.phases.push_back(PhaseRec{c_pszName, g.depth++, NowUs(), 0, false});
		return g.phases.size() - 1;
	}

	inline void PhaseEnd(size_t idx)
	{
		State& g = G();
		std::lock_guard<std::mutex> lock(g.mtx);
		PhaseRec& r = g.phases[idx];
		r.durUs = NowUs() - r.startUs;
		r.done = true;
		--g.depth;
	}

	class Phase
	{
		public:
			explicit Phase(const char* c_pszName) : m_idx(PhaseBegin(c_pszName)) {}
			~Phase() { PhaseEnd(m_idx); }
			Phase(const Phase&) = delete;
			Phase& operator=(const Phase&) = delete;
		private:
			size_t m_idx;
	};

	M2_PRINTF_FORMAT(1, 2) inline void Emit(const char* fmt, ...)
	{
		State& g = G();
		if (!g.sink)
			return;
		char buf[512];
		va_list ap;
		va_start(ap, fmt);
		vsnprintf(buf, sizeof(buf), fmt, ap);
		va_end(ap);
		g.sink(buf);
	}

	// Schalter + Senke setzen (Intervall in Sekunden, 0 = aus). proc: "game"/"db"/"auth".
	inline void Configure(const char* c_pszProc, int iIntervalSec, Sink sink)
	{
		State& g = G();
		g.proc = c_pszProc;
		g.sink = sink;
		g.intervalSec.store(iIntervalSec, std::memory_order_relaxed);
		g.lastDumpUs = NowUs();
		g.enabled.store(iIntervalSec > 0 && sink != nullptr, std::memory_order_relaxed);
		if (iIntervalSec > 0)
			Emit("PERF %s: Messung eingeschaltet, Ausgabe alle %d s", g.proc.c_str(), iIntervalSec);
	}

	inline uint64_t Percentile(const uint32_t* b, uint64_t n, double q)
	{
		if (!n)
			return 0;
		uint64_t target = (uint64_t) (q * (double) n);
		if (target >= n)
			target = n - 1;
		uint64_t acc = 0;
		for (int i = 0; i < kBuckets; ++i)
		{
			acc += b[i];
			if (acc > target)
				return BucketUpper(i) - 1;	// groesster Wert der Klasse (Klassen 0..3 sind genau)
		}
		return BucketUpper(kBuckets - 1) - 1;
	}

	// Gibt alle Statistiken mit Eintraegen seit der letzten Ausgabe aus (prefix: nur Namen mit diesem Anfang,
	// nullptr = alle). bReset: Zwischenstand merken (Intervallwerte neu beginnen).
	inline void DumpStats(const char* c_pszPrefix, bool bAdvance)
	{
		State& g = G();
		if (!g.sink)
			return;
		const uint64_t now = NowUs();
		const uint64_t intervalUs = now > g.lastDumpUs ? now - g.lastDumpUs : 1;
		std::vector<Stat*> list;
		{
			std::lock_guard<std::mutex> lock(g.mtx);
			for (auto& s : g.stats)
				list.push_back(&s);
		}
		const size_t plen = c_pszPrefix ? strlen(c_pszPrefix) : 0;
		// nach Summe im Intervall absteigend; Namen mit "top." im Praefix-Bereich (z. B. "quest.q.", "pkt.") je Gruppe
		// auf kTopLines Zeilen begrenzt, die uebrigen Eintraege werden zusammengefasst nicht ausgegeben
		std::sort(list.begin(), list.end(), [](Stat* a, Stat* b) {
			return (a->total.load(std::memory_order_relaxed) - a->sTotal) > (b->total.load(std::memory_order_relaxed) - b->sTotal);
		});
		std::unordered_map<std::string, int> groupLines;
		for (Stat* s : list)
		{
			if (plen && s->name.compare(0, plen, c_pszPrefix) != 0)
				continue;
			const uint64_t cnt = s->count.load(std::memory_order_relaxed);
			const uint64_t tot = s->total.load(std::memory_order_relaxed);
			const uint64_t n = cnt - s->sCount;
			if (!n)
				continue;
			{
				// Gruppe = Name bis einschliesslich des zweiten Punktes bei "pkt."/"quest.q."/"sql.q." (sonst keine Grenze)
				static const char* const kGroups[] = { "pkt.", "quest.q.", "sql.q." };
				bool capped = false;
				for (const char* grp : kGroups)
					if (s->name.compare(0, strlen(grp), grp) == 0)
					{
						if (++groupLines[grp] > kTopLines)
							capped = true;
						break;
					}
				if (capped)
				{
					if (bAdvance)
					{
						s->sCount = cnt;
						s->sTotal = tot;
						for (int i = 0; i < kBuckets; ++i)
							s->sBucket[i] = s->bucket[i].load(std::memory_order_relaxed);
						s->imax.store(0, std::memory_order_relaxed);
					}
					continue;
				}
			}
			uint32_t d[kBuckets];
			for (int i = 0; i < kBuckets; ++i)
				d[i] = s->bucket[i].load(std::memory_order_relaxed) - s->sBucket[i];
			const uint64_t t = tot - s->sTotal;
			const uint64_t mx = bAdvance ? s->imax.exchange(0, std::memory_order_relaxed) : s->imax.load(std::memory_order_relaxed);
			const char* unit = s->bGauge ? "" : "us";
			if (s->bGauge)
				Emit("PERF %s %s n=%llu avg=%llu p50~%llu p95~%llu max=%llu",
					g.proc.c_str(), s->name.c_str(), (unsigned long long) n, (unsigned long long) (t / n),
					(unsigned long long) Percentile(d, n, 0.50), (unsigned long long) Percentile(d, n, 0.95),
					(unsigned long long) mx);
			else
				Emit("PERF %s %s n=%llu sum=%llu%s avg=%llu%s p50~%llu%s p95~%llu%s p99~%llu%s max=%llu%s load=%.2f%%",
					g.proc.c_str(), s->name.c_str(), (unsigned long long) n, (unsigned long long) t, unit,
					(unsigned long long) (t / n), unit,
					(unsigned long long) Percentile(d, n, 0.50), unit, (unsigned long long) Percentile(d, n, 0.95), unit,
					(unsigned long long) Percentile(d, n, 0.99), unit, (unsigned long long) mx, unit,
					100.0 * (double) t / (double) intervalUs);
			if (bAdvance)
			{
				s->sCount = cnt;
				s->sTotal = tot;
				for (int i = 0; i < kBuckets; ++i)
					s->sBucket[i] += d[i];
			}
		}
		if (bAdvance && !plen)
			g.lastDumpUs = now;
	}

	// periodisch aus der Hauptschleife aufrufen (billig: eine Atomic-Lesung, bei Ablauf des Intervalls eine Ausgabe)
	inline void Tick()
	{
		State& g = G();
		if (!g.enabled.load(std::memory_order_relaxed))
			return;
		const uint64_t iv = (uint64_t) g.intervalSec.load(std::memory_order_relaxed) * 1000000ULL;
		if (NowUs() - g.lastDumpUs < iv)
			return;
		DumpStats(nullptr, true);
	}

	// Start-Phasen ausgeben (einmal, wenn der Start fertig ist) und die "boot."-Zaehler dazu.
	inline void DumpBoot(const char* c_pszTitle)
	{
		State& g = G();
		if (!g.enabled.load(std::memory_order_relaxed))
			return;
		std::vector<PhaseRec> copy;
		{
			std::lock_guard<std::mutex> lock(g.mtx);
			copy = g.phases;
		}
		Emit("PERF %s BOOT %s: bis jetzt %.3f s seit Prozessbeginn", g.proc.c_str(), c_pszTitle, (double) NowUs() / 1e6);
		for (const PhaseRec& r : copy)
			Emit("PERF %s BOOT %*s%s: %.3f s (Start +%.3f s)%s", g.proc.c_str(), r.depth * 2, "", r.name.c_str(),
				(double) r.durUs / 1e6, (double) r.startUs / 1e6, r.done ? "" : " [laeuft noch]");
		DumpStats("boot.", true);
	}
}

#define PERF_CAT2(a, b) a##b
#define PERF_CAT(a, b) PERF_CAT2(a, b)

// Dauer des umgebenden Blocks unter festem Namen
#define PERF_SCOPE(name) \
	static ::perf::Stat* PERF_CAT(perf_stat_, __LINE__) = ::perf::Get(name); \
	::perf::Scope PERF_CAT(perf_scope_, __LINE__)(PERF_CAT(perf_stat_, __LINE__))

// Wert (Anzahl, Laenge ...) unter festem Namen sammeln
#define PERF_VALUE(name, v) \
	do { \
		if (::perf::Enabled()) { \
			static ::perf::Stat* perf_vs = ::perf::Get(name, true); \
			::perf::Add(perf_vs, (uint64_t) (v)); \
		} \
	} while (0)

// Start-Phase des umgebenden Blocks
#define PERF_PHASE(name) ::perf::Phase PERF_CAT(perf_phase_, __LINE__)(name)

// Dauer (Mikrosekunden) unter festem Namen eintragen, z. B. aus zwei Zeitstempeln
#define PERF_RECORD(name, us) \
	do { \
		if (::perf::Enabled()) { \
			static ::perf::Stat* perf_rs = ::perf::Get(name); \
			::perf::Add(perf_rs, (uint64_t) (us)); \
		} \
	} while (0)
