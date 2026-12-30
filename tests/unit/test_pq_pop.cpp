// [B4-08] Unit-Test zum Muster in db/GuildManager.cpp Update (m_pqWaitStart): Element lesen, pop(), Element benutzen.
//   ohne Argument : Kopie vor pop() - jeder wartende Krieg wird genau einmal gestartet (Exit 0 = richtig)
//   --old-wrong   : alte Referenz, zwei Eintraege -> startet den falschen Krieg (Exit 0, wenn der Fehler auftritt)
//   --old-dangling: alte Referenz, letzter Eintrag -> liest ein entferntes Element (ASan bricht ab;
//                   braucht -D_GLIBCXX_SANITIZE_VECTOR, unter libc++ ist die Markierung immer an)
#include <cstdio>
#include <cstring>
#include <ctime>
#include <functional>
#include <queue>
#include <utility>
#include <vector>

struct Info	// wie TGuildWaitStartInfo (db/GuildManager.h): Vergleich nur ueber die Gilden
{
	unsigned int GID[2];
	bool operator < (const Info& r) const { return GID[0] < r.GID[0] || (GID[0] == r.GID[0] && GID[1] < r.GID[1]); }
};
typedef std::pair<time_t, Info> Pair;
typedef std::priority_queue<Pair, std::vector<Pair>, std::greater<Pair> > Queue;

static std::vector<unsigned int> Drain(Queue& q, bool old)
{
	std::vector<unsigned int> started;

	while (!q.empty())
	{
		if (old)
		{
			const Info& ws = q.top().second;
			q.pop();
			started.push_back(ws.GID[0]);
		}
		else
		{
			const Info ws = q.top().second;
			q.pop();
			started.push_back(ws.GID[0]);
		}
	}

	return started;
}

int main(int argc, char** argv)
{
	Queue q;
	q.push(Pair(100, Info{ {101, 102} }));

	if (argc > 1 && 0 == std::strcmp(argv[1], "--old-dangling"))
	{
		Drain(q, true);
		std::printf("alte Referenz ohne Fehlerbericht benutzt\n");
		return 0;
	}

	q.push(Pair(100, Info{ {103, 104} }));
	const bool old = argc > 1 && 0 == std::strcmp(argv[1], "--old-wrong");

	if (old)	// nur der erste Durchlauf: der zweite laese ein entferntes Element
	{
		const Info& ws = q.top().second;
		q.pop();
		std::printf("alte Referenz: gestartet wird %u (richtig: 101)\n", ws.GID[0]);
		return ws.GID[0] == 103 ? 0 : 1;
	}

	const bool ok = Drain(q, false) == std::vector<unsigned int>{ 101, 103 };
	std::printf("%s zwei wartende Kriege, Kopie vor pop(): 101 und 103 je einmal\n", ok ? "PASS" : "FAIL");
	return ok ? 0 : 1;
}
