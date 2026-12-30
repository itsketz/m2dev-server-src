// vim:ts=4 sw=4
#include "stdafx.h"
#include "ClientManager.h"
#include "Main.h"
#include "Config.h"
#include "DBManager.h"
#include "QID.h"
#include "GuildManager.h"


void CClientManager::GuildCreate(CPeer * peer, DWORD dwGuildID)
{
	sys_log(0, "GuildCreate %u", dwGuildID);
	ForwardPacket(DG::GUILD_LOAD, &dwGuildID, sizeof(DWORD));

	CGuildManager::instance().Load(dwGuildID);
}

void CClientManager::GuildChangeGrade(CPeer* peer, TPacketGuild* p)
{
	sys_log(0, "GuildChangeGrade %u %u", p->dwGuild, p->dwInfo);
	ForwardPacket(DG::GUILD_CHANGE_GRADE, p, sizeof(TPacketGuild));
}

void CClientManager::GuildAddMember(CPeer* peer, TPacketGDGuildAddMember * p)
{
	CGuildManager::instance().TouchGuild(p->dwGuild);
	sys_log(0, "GuildAddMember %u %u", p->dwGuild, p->dwPID);

	// [2b-19] Frueher INSERT und SELECT per DirectQuery (eigene Verbindung m_directSQL), das Loeschen
	// (GuildRemoveMember/GuildDisband) per AsyncQuery (m_asyncSQL): keine Reihenfolge, ein sofortiger
	// Wiedereintritt scheiterte am UNIQUE-Schluessel pid, solange der DELETE noch wartete. Jetzt laufen
	// Einfuegen und Loeschen in DERSELBEN Warteschlange (m_mainSQL, FIFO): INSERT per ReturnQuery, im
	// Ergebnis (RESULT_GUILD_ADD_MEMBER) bei Erfolg der SELECT der Mitgliedsdaten, erst dessen Ergebnis
	// (RESULT_GUILD_ADD_MEMBER_DATA) leitet DG::GUILD_ADD_MEMBER an die Kerne weiter. Der game-Kern wartet
	// schon immer auf diese Antwort (CGuild::RequestAddMember -> CInputDB::GuildAddMember).
	char szQuery[512];

	snprintf(szQuery, sizeof(szQuery), 
			"INSERT INTO guild_member%s VALUES(%u, %u, %d, 0, 0)",
			GetTablePostfix(), p->dwPID, p->dwGuild, p->bGrade);

	CDBManager::instance().ReturnQuery(szQuery, QID_GUILD_ADD_MEMBER, 0, new TPacketGDGuildAddMember(*p));
}

void CClientManager::RESULT_GUILD_ADD_MEMBER(SQLMsg * msg)
{
	CQueryInfo * qi = (CQueryInfo *) msg->pvUserData;
	std::unique_ptr<TPacketGDGuildAddMember> p((TPacketGDGuildAddMember *) qi->pvData);

	// [2b-19] Fehler (z. B. Duplicate entry fuer pid: Spieler steht noch/schon in einer Gilde) meldet
	// AsyncSQL bereits mit Text; hier nur der Zusammenhang. Ohne Erfolg keine Weiterleitung (wie frueher,
	// als der anschliessende SELECT nichts fand).
	if (msg->uiSQLErrno != 0)
	{
		sys_err("GuildAddMember failed: guild %u pid %u (errno %u)", p->dwGuild, p->dwPID, msg->uiSQLErrno);
		return;
	}

	char szQuery[512];
	snprintf(szQuery, sizeof(szQuery), 
			"SELECT pid, grade, is_general, offer, level, job, name FROM guild_member%s, player%s WHERE guild_id = %u and pid = id and pid = %u", GetTablePostfix(), GetTablePostfix(), p->dwGuild, p->dwPID);

	CDBManager::instance().ReturnQuery(szQuery, QID_GUILD_ADD_MEMBER_DATA, 0, p.release());
}

void CClientManager::RESULT_GUILD_ADD_MEMBER_DATA(SQLMsg * msg)
{
	CQueryInfo * qi = (CQueryInfo *) msg->pvUserData;
	std::unique_ptr<TPacketGDGuildAddMember> p((TPacketGDGuildAddMember *) qi->pvData);

	SQLResult * res = msg->Get();

	// [2b-19] Zwischen INSERT und diesem SELECT kann ein Austritt eingereiht worden sein (gleiche
	// Warteschlange): dann ist die Zeile schon wieder weg - keine Weiterleitung, wie frueher.
	if (msg->uiSQLErrno != 0 || !res || !res->pSQLResult || res->uiNumRows == 0)
	{
		sys_err("Query failed when getting guild member data %s", msg->stQuery.c_str());
		return;
	}

	MYSQL_ROW row = mysql_fetch_row(res->pSQLResult);

	if (!row || !row[0] || !row[1])
		return;

	TPacketDGGuildMember dg;

	dg.dwGuild = p->dwGuild;
	str_to_number(dg.dwPID, row[0]);
	str_to_number(dg.bGrade, row[1]);
	str_to_number(dg.isGeneral, row[2]);
	str_to_number(dg.dwOffer, row[3]);
	str_to_number(dg.bLevel, row[4]);
	str_to_number(dg.bJob, row[5]);
	strlcpy(dg.szName, row[6], sizeof(dg.szName));

	ForwardPacket(DG::GUILD_ADD_MEMBER, &dg, sizeof(TPacketDGGuildMember));
}

void CClientManager::GuildRemoveMember(CPeer* peer, TPacketGuild* p)
{
	sys_log(0, "GuildRemoveMember %u %u", p->dwGuild, p->dwInfo);

	// [2b-19] OrderedQuery statt AsyncQuery: dieselbe Warteschlange wie das Einfuegen (GuildAddMember),
	// ein sofortiger Wiedereintritt sieht den DELETE sicher. Die Austrittszeit mit, damit die Abfragen
	// eines Austritts untereinander in ihrer Reihenfolge bleiben.
	char szQuery[512];
	snprintf(szQuery, sizeof(szQuery), "DELETE FROM guild_member%s WHERE pid=%u and guild_id=%u", GetTablePostfix(), p->dwInfo, p->dwGuild);
	CDBManager::instance().OrderedQuery(szQuery);

	snprintf(szQuery, sizeof(szQuery), "REPLACE INTO quest%s (dwPID, szName, szState, lValue) VALUES(%u, 'guild_manage', 'withdraw_time', %u)", GetTablePostfix(), p->dwInfo, (DWORD) GetCurrentTime());
	CDBManager::instance().OrderedQuery(szQuery);

	ForwardPacket(DG::GUILD_REMOVE_MEMBER, p, sizeof(TPacketGuild));
}

void CClientManager::GuildSkillUpdate(CPeer* peer, TPacketGuildSkillUpdate* p)
{
	sys_log(0, "GuildSkillUpdate %d", p->amount);
	ForwardPacket(DG::GUILD_SKILL_UPDATE, p, sizeof(TPacketGuildSkillUpdate));
}

void CClientManager::GuildExpUpdate(CPeer* peer, TPacketGuildExpUpdate* p)
{
	sys_log(0, "GuildExpUpdate %d", p->amount);
	ForwardPacket(DG::GUILD_EXP_UPDATE, p, sizeof(TPacketGuildExpUpdate), 0, peer);
}

void CClientManager::GuildChangeMemberData(CPeer* peer, TPacketGuildChangeMemberData* p)
{
	sys_log(0, "GuildChangeMemberData %u %u %d %d", p->pid, p->offer, p->level, p->grade);
	ForwardPacket(DG::GUILD_CHANGE_MEMBER_DATA, p, sizeof(TPacketGuildChangeMemberData), 0, peer);
}

void CClientManager::GuildDisband(CPeer* peer, TPacketGuild* p)
{
	sys_log(0, "GuildDisband %u", p->dwGuild);

	// [2b-19] Alle Abfragen per OrderedQuery (Warteschlange des Einfuegens, siehe GuildAddMember); sie
	// bleiben untereinander in Reihenfolge (REPLACE ... SELECT FROM guild_member vor dem DELETE).
	char szQuery[512];

	snprintf(szQuery, sizeof(szQuery), "DELETE FROM guild%s WHERE id=%u", GetTablePostfix(), p->dwGuild);
	CDBManager::instance().OrderedQuery(szQuery);

	snprintf(szQuery, sizeof(szQuery), "DELETE FROM guild_grade%s WHERE guild_id=%u", GetTablePostfix(), p->dwGuild);
	CDBManager::instance().OrderedQuery(szQuery);

	snprintf(szQuery, sizeof(szQuery), "REPLACE INTO quest%s (dwPID, szName, szState, lValue) SELECT pid, 'guild_manage', 'withdraw_time', %u FROM guild_member%s WHERE guild_id = %u", GetTablePostfix(), (DWORD) GetCurrentTime(), GetTablePostfix(), p->dwGuild);
	CDBManager::instance().OrderedQuery(szQuery);

	snprintf(szQuery, sizeof(szQuery), "DELETE FROM guild_member%s WHERE guild_id=%u", GetTablePostfix(), p->dwGuild);
	CDBManager::instance().OrderedQuery(szQuery);
	
	snprintf(szQuery, sizeof(szQuery), "DELETE FROM guild_comment%s WHERE guild_id=%u", GetTablePostfix(), p->dwGuild);
	CDBManager::instance().OrderedQuery(szQuery);

	ForwardPacket(DG::GUILD_DISBAND, p, sizeof(TPacketGuild));
}

const char* __GetWarType(int n)
{
	switch (n)
	{
		case 0 :
			return "패왕";
		case 1 :
			return "맹장";
		case 2 :
			return "수호";
		default :
			return "없는 번호";
	}
}

void CClientManager::GuildWar(CPeer* peer, TPacketGuildWar* p)
{
	switch (p->bWar)
	{
		case GUILD_WAR_SEND_DECLARE:
			sys_log(0, "GuildWar: GUILD_WAR_SEND_DECLARE type(%s) guild(%d - %d)",  __GetWarType(p->bType), p->dwGuildFrom, p->dwGuildTo);
			CGuildManager::instance().AddDeclare(p->bType, p->dwGuildFrom, p->dwGuildTo);
			break;

		case GUILD_WAR_REFUSE:
			sys_log(0, "GuildWar: GUILD_WAR_REFUSE type(%s) guild(%d - %d)", __GetWarType(p->bType), p->dwGuildFrom, p->dwGuildTo);
			CGuildManager::instance().RemoveDeclare(p->dwGuildFrom, p->dwGuildTo);
			break;

		case GUILD_WAR_WAIT_START:
			sys_log(0, "GuildWar: GUILD_WAR_WAIT_START type(%s) guild(%d - %d)", __GetWarType(p->bType), p->dwGuildFrom, p->dwGuildTo);
		case GUILD_WAR_RESERVE:	// 길드전 예약
			if (p->bWar != GUILD_WAR_WAIT_START)
				sys_log(0, "GuildWar: GUILD_WAR_RESERVE type(%s) guild(%d - %d)", __GetWarType(p->bType), p->dwGuildFrom, p->dwGuildTo);
			CGuildManager::instance().RemoveDeclare(p->dwGuildFrom, p->dwGuildTo);

			if (!CGuildManager::instance().ReserveWar(p))
				p->bWar = GUILD_WAR_CANCEL;
			else
				p->bWar = GUILD_WAR_RESERVE;

			break;

		case GUILD_WAR_ON_WAR:		// 길드전을 시작 시킨다. (필드전은 바로 시작 됨)
			sys_log(0, "GuildWar: GUILD_WAR_ON_WAR type(%s) guild(%d - %d)", __GetWarType(p->bType), p->dwGuildFrom, p->dwGuildTo);
			CGuildManager::instance().RemoveDeclare(p->dwGuildFrom, p->dwGuildTo);
			CGuildManager::instance().StartWar(p->bType, p->dwGuildFrom, p->dwGuildTo);
			break;

		case GUILD_WAR_OVER:		// 길드전 정상 종료
			sys_log(0, "GuildWar: GUILD_WAR_OVER type(%s) guild(%d - %d)", __GetWarType(p->bType), p->dwGuildFrom, p->dwGuildTo);
			CGuildManager::instance().RecvWarOver(p->dwGuildFrom, p->dwGuildTo, p->bType, p->lWarPrice);
			break;

		case GUILD_WAR_END:		// 길드전 비정상 종료
			sys_log(0, "GuildWar: GUILD_WAR_END type(%s) guild(%d - %d)", __GetWarType(p->bType), p->dwGuildFrom, p->dwGuildTo);
			CGuildManager::instance().RecvWarEnd(p->dwGuildFrom, p->dwGuildTo);
			return; // NOTE: RecvWarEnd에서 패킷을 보내므로 따로 브로드캐스팅 하지 않는다.

		case GUILD_WAR_CANCEL :
			sys_log(0, "GuildWar: GUILD_WAR_CANCEL type(%s) guild(%d - %d)", __GetWarType(p->bType), p->dwGuildFrom, p->dwGuildTo);
			CGuildManager::instance().CancelWar(p->dwGuildFrom, p->dwGuildTo);
			break;
	}

	ForwardPacket(DG::GUILD_WAR, p, sizeof(TPacketGuildWar));
}

// [B4-07] Notfall-Absage: das Ergebnis geht an den Kern des GM; nur eine ausgefuehrte Absage auch an alle anderen.
void CClientManager::GuildWarForceCancel(CPeer* peer, TPacketGDGuildWarForceCancel * p)
{
	p->szGMName[sizeof(p->szGMName) - 1] = '\0';
	p->szGMHost[sizeof(p->szGMHost) - 1] = '\0';
	p->szReason[sizeof(p->szReason) - 1] = '\0';

	TPacketDGGuildWarForceCancel res;
	memset(&res, 0, sizeof(res));
	res.dwGMPID = p->dwGMPID;
	strlcpy(res.szGMName, p->szGMName, sizeof(res.szGMName));
	strlcpy(res.szGMHost, p->szGMHost, sizeof(res.szGMHost));

	CGuildManager::instance().ForceCancelWar(*p, res);

	if (res.bResult == GW_FORCE_DONE)
		ForwardPacket(DG::GUILD_WAR_FORCE_CANCEL, &res, sizeof(res), 0, peer);

	res.bRequester = 1;
	peer->EncodeHeader(DG::GUILD_WAR_FORCE_CANCEL, 0, sizeof(res));
	peer->Encode(&res, sizeof(res));
}

void CClientManager::GuildWarScore(CPeer* peer, TPacketGuildWarScore * p)
{
	CGuildManager::instance().UpdateScore(p->dwGuildGainPoint, p->dwGuildOpponent, p->lScore, p->lBetScore);
}

void CClientManager::GuildChangeLadderPoint(TPacketGuildLadderPoint* p)
{
	sys_log(0, "GuildChangeLadderPoint Recv %u %d", p->dwGuild, p->lChange);
	CGuildManager::instance().ChangeLadderPoint(p->dwGuild, p->lChange);
}

void CClientManager::GuildUseSkill(TPacketGuildUseSkill* p)
{
	sys_log(0, "GuildUseSkill Recv %u %d", p->dwGuild, p->dwSkillVnum);
	CGuildManager::instance().UseSkill(p->dwGuild, p->dwSkillVnum, p->dwCooltime);
	SendGuildSkillUsable(p->dwGuild, p->dwSkillVnum, false);
}

void CClientManager::SendGuildSkillUsable(DWORD guild_id, DWORD dwSkillVnum, bool bUsable)
{
	sys_log(0, "SendGuildSkillUsable Send %u %d %s", guild_id, dwSkillVnum, bUsable?"true":"false");

	TPacketGuildSkillUsableChange p;

	p.dwGuild = guild_id;
	p.dwSkillVnum = dwSkillVnum;
	p.bUsable = bUsable;

	ForwardPacket(DG::GUILD_SKILL_USABLE_CHANGE, &p, sizeof(TPacketGuildSkillUsableChange));
}

void CClientManager::GuildChangeMaster(TPacketChangeGuildMaster* p)
{
	if (CGuildManager::instance().ChangeMaster(p->dwGuildID, p->idFrom, p->idTo) == true)
	{
		TPacketChangeGuildMaster packet;
		packet.dwGuildID = p->dwGuildID;
		packet.idFrom = 0;
		packet.idTo = 0;

		ForwardPacket(DG::ACK_CHANGE_GUILD_MASTER, &packet, sizeof(packet));
	}
}

