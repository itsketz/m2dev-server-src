#include "stdafx.h"

#include <atomic>
#include <climits>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

#include "auth_password.h"
#include "net_guard.h"

// [F-05a] see auth_password.h

static_assert(pwhash::kPasswordMaxLen == PASSWD_MAX_LEN, "password_hash.h: kPasswordMaxLen != PASSWD_MAX_LEN");
static_assert(pwhash::kLoginMaxLen == LOGIN_MAX_LEN, "password_hash.h: kLoginMaxLen != LOGIN_MAX_LEN");

namespace authpw
{
	namespace
	{
		SConfig s_cfg;

		// shared between main thread and workers (s_mtx)
		std::mutex s_mtx;
		std::condition_variable s_cv;
		std::deque<std::unique_ptr<SAuthPasswordJob>> s_dqIn;
		std::deque<std::unique_ptr<SAuthPasswordJob>> s_dqOut;
		bool s_bQuit = false;

		std::vector<std::thread> s_vecThreads;
		std::atomic<void (*)()> s_pfnNotify{nullptr};
		std::atomic<bool> s_bUpgradeAllowed{true};
		std::atomic<unsigned long long> s_ullOps{pwhash::kDefaultOpsLimit};
		std::atomic<std::size_t> s_uMemBytes{pwhash::kDefaultMemLimitMB * 1024 * 1024};

		// main thread only
		bool s_bRunning = false;
		std::size_t s_uInFlight = 0;
		std::map<uint32_t, int> s_mapPerIP;

		bool ParseInt(const char* c_pszValue, long long& rValue)
		{
			if (!c_pszValue || !*c_pszValue)
				return false;
			char* pEnd = nullptr;
			long long v = strtoll(c_pszValue, &pEnd, 10);
			while (pEnd && (*pEnd == ' ' || *pEnd == '\t' || *pEnd == '\r' || *pEnd == '\n'))
				++pEnd;
			if (!pEnd || *pEnd)
				return false;
			rValue = v;
			return true;
		}

		template <typename T>
		void Clamp(const char* c_pszKey, T& rValue, T minValue, T maxValue)
		{
			if (rValue < minValue || rValue > maxValue)
			{
				T newValue = rValue < minValue ? minValue : maxValue;
				sys_err("%s: %lld outside %lld-%lld, using %lld", c_pszKey, (long long) rValue, (long long) minValue,
						(long long) maxValue, (long long) newValue);
				rValue = newValue;
			}
		}

		void Work(SAuthPasswordJob& job)
		{
			job.qwStartUs = perf::NowUs();

			const std::size_t uLen = strnlen(job.szPassword, sizeof(job.szPassword));
			const unsigned long long ullOps = s_ullOps.load(std::memory_order_relaxed);
			const std::size_t uMem = s_uMemBytes.load(std::memory_order_relaxed);

			if (job.bRegister)
			{
				// [F-05b] neues Konto: nur hashen
				if (pwhash::HashArgon2id(job.szPassword, uLen, ullOps, uMem, job.szNewHash))
					job.bNewHash = true;
				else
					job.bHashError = true;
				sodium_memzero(job.szPassword, sizeof(job.szPassword));
				job.qwDoneUs = perf::NowUs();
				return;
			}

			job.eFormat = pwhash::DetectFormat(job.szStored);
			job.eVerify = pwhash::Verify(job.szStored, job.szPassword, uLen, ullOps, uMem);

			if (job.eVerify == pwhash::EVerify::OK_REHASH && s_bUpgradeAllowed.load(std::memory_order_relaxed))
			{
				if (pwhash::HashArgon2id(job.szPassword, uLen, ullOps, uMem, job.szNewHash))
					job.bNewHash = true;
				else
					job.bHashError = true;
			}

			sodium_memzero(job.szPassword, sizeof(job.szPassword));
			job.qwDoneUs = perf::NowUs();
		}

		void ThreadMain()
		{
			for (;;)
			{
				std::unique_ptr<SAuthPasswordJob> job;
				{
					std::unique_lock<std::mutex> lock(s_mtx);
					s_cv.wait(lock, [] { return s_bQuit || !s_dqIn.empty(); });
					if (s_bQuit)
						return;
					job = std::move(s_dqIn.front());
					s_dqIn.pop_front();
				}

				Work(*job);

				{
					std::lock_guard<std::mutex> lock(s_mtx);
					s_dqOut.push_back(std::move(job));
				}

				if (auto pfn = s_pfnNotify.load(std::memory_order_acquire))
					pfn();
			}
		}
	}

	const SConfig& Config()
	{
		return s_cfg;
	}

	bool ParseConfigToken(const char* c_pszToken, const char* c_pszValue)
	{
		struct SKey { const char* name; int which; };
		static const SKey kKeys[] = {
			{ "AUTH_PASSWORD_OPSLIMIT", 0 },
			{ "AUTH_PASSWORD_MEMLIMIT_MB", 1 },
			{ "AUTH_PASSWORD_THREADS", 2 },
			{ "AUTH_PASSWORD_QUEUE", 3 },
			{ "AUTH_PASSWORD_PER_IP", 4 },
		};

		for (const SKey& k : kKeys)
		{
			if (strcasecmp(c_pszToken, k.name) != 0)
				continue;

			long long v = 0;
			if (!ParseInt(c_pszValue, v))
			{
				sys_err("%s: value is not a number, keeping the default", k.name);
				return true;
			}

			switch (k.which)
			{
				case 0: s_cfg.ullOpsLimit = v < 0 ? 0 : (unsigned long long) v; break;
				case 1: s_cfg.uMemLimitMB = v < 0 ? 0 : (std::size_t) v; break;
				case 2: s_cfg.iThreads = (int) std::max<long long>(std::min<long long>(v, INT_MAX), INT_MIN); break;
				case 3: s_cfg.iQueueMax = (int) std::max<long long>(std::min<long long>(v, INT_MAX), INT_MIN); break;
				case 4: s_cfg.iPerIP = (int) std::max<long long>(std::min<long long>(v, INT_MAX), INT_MIN); break;
			}
			return true;
		}
		return false;
	}

	bool Start(void (*pfnNotify)())
	{
		if (s_bRunning)
			return true;

		Clamp("AUTH_PASSWORD_OPSLIMIT", s_cfg.ullOpsLimit, pwhash::kMinOpsLimit, pwhash::kMaxOpsLimit);
		Clamp("AUTH_PASSWORD_MEMLIMIT_MB", s_cfg.uMemLimitMB, pwhash::kMinMemLimitMB, pwhash::kMaxMemLimitMB);
		Clamp("AUTH_PASSWORD_THREADS", s_cfg.iThreads, 1, 16);
		Clamp("AUTH_PASSWORD_QUEUE", s_cfg.iQueueMax, 1, 4096);
		Clamp("AUTH_PASSWORD_PER_IP", s_cfg.iPerIP, 0, 64);

		// more workers than CPU cores starve the main loop of the auth (measured: 16 workers on 2 cores
		// -> new connections waited up to 1.4 s for the key exchange during a login burst)
		const unsigned int uCores = std::thread::hardware_concurrency();
		if (uCores > 0 && (unsigned int) s_cfg.iThreads > uCores)
			sys_err("AUTH_PASSWORD_THREADS: %d workers on %u CPU core(s) - more workers than cores slow down the auth main loop "
					"during login bursts (recommended: at most %u)", s_cfg.iThreads, uCores, uCores);

		s_ullOps.store(s_cfg.ullOpsLimit);
		s_uMemBytes.store(s_cfg.uMemLimitMB * 1024 * 1024);
		s_pfnNotify.store(pfnNotify, std::memory_order_release);

		{
			std::lock_guard<std::mutex> lock(s_mtx);
			s_bQuit = false;
		}

		try
		{
			for (int i = 0; i < s_cfg.iThreads; ++i)
				s_vecThreads.emplace_back(ThreadMain);
		}
		catch (const std::exception& e)
		{
			sys_err("AUTH_PASSWORD: cannot start worker thread: %s", e.what());
			if (s_vecThreads.empty())
				return false;
		}

		s_bRunning = true;
		sys_log(0, "AUTH_PASSWORD: argon2id opslimit %llu memlimit %zu MiB, %zu thread(s) (peak memory %zu MiB), queue %d, per IP %d%s",
				s_cfg.ullOpsLimit, s_cfg.uMemLimitMB, s_vecThreads.size(), s_vecThreads.size() * s_cfg.uMemLimitMB,
				s_cfg.iQueueMax, s_cfg.iPerIP, s_cfg.iPerIP == 0 ? " (off)" : "");
		return true;
	}

	void Stop()
	{
		if (!s_bRunning)
			return;

		{
			std::lock_guard<std::mutex> lock(s_mtx);
			s_bQuit = true;
		}
		s_cv.notify_all();

		for (std::thread& t : s_vecThreads)
			t.join();
		s_vecThreads.clear();
		s_pfnNotify.store(nullptr, std::memory_order_release);

		std::size_t uDropped = 0;
		{
			std::lock_guard<std::mutex> lock(s_mtx);
			uDropped = s_dqIn.size() + s_dqOut.size();
			s_dqIn.clear();		// destructors wipe passwords and hashes
			s_dqOut.clear();
		}
		s_uInFlight = 0;
		s_mapPerIP.clear();
		s_bRunning = false;
		sys_log(0, "AUTH_PASSWORD: workers stopped (%zu unfinished login(s) dropped)", uDropped);
	}

	bool IsRunning()
	{
		return s_bRunning;
	}

	ESubmit Submit(std::unique_ptr<SAuthPasswordJob>& rJob)
	{
		if (!s_bRunning)
			return ESubmit::NOT_RUNNING;

		if (s_uInFlight >= (std::size_t) s_cfg.iQueueMax)
			return ESubmit::QUEUE_FULL;

		const bool bCountIP = s_cfg.iPerIP > 0 && !netguard::IsExempt(rJob->dwAddr);
		if (bCountIP)
		{
			auto it = s_mapPerIP.find(rJob->dwAddr);
			if (it != s_mapPerIP.end() && it->second >= s_cfg.iPerIP)
				return ESubmit::PER_IP_LIMIT;
		}

		// the counter of the address is always kept (also when exempt/off) so PopResults can release it
		++s_mapPerIP[rJob->dwAddr];
		++s_uInFlight;

		rJob->qwSubmitUs = perf::NowUs();
		{
			std::lock_guard<std::mutex> lock(s_mtx);
			s_dqIn.push_back(std::move(rJob));
		}
		s_cv.notify_one();
		return ESubmit::OK;
	}

	void PopResults(std::vector<std::unique_ptr<SAuthPasswordJob>>& rvecOut)
	{
		if (!s_bRunning)
			return;

		const std::size_t uFirst = rvecOut.size();
		{
			std::lock_guard<std::mutex> lock(s_mtx);
			while (!s_dqOut.empty())
			{
				rvecOut.push_back(std::move(s_dqOut.front()));
				s_dqOut.pop_front();
			}
		}

		for (std::size_t i = uFirst; i < rvecOut.size(); ++i)
		{
			const auto& job = rvecOut[i];
			if (s_uInFlight)
				--s_uInFlight;

			auto it = s_mapPerIP.find(job->dwAddr);
			if (it != s_mapPerIP.end() && --it->second <= 0)
				s_mapPerIP.erase(it);
		}
	}

	std::size_t InFlight()
	{
		return s_uInFlight;
	}

	void SetUpgradeAllowed(bool b)
	{
		s_bUpgradeAllowed.store(b, std::memory_order_relaxed);
	}

	bool IsUpgradeAllowed()
	{
		return s_bUpgradeAllowed.load(std::memory_order_relaxed);
	}
}
