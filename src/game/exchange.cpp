#include "stdafx.h"
#include "libgame/grid.h"
#include "utils.h"
#include "desc.h"
#include "desc_client.h"
#include "char.h"
#include "char_manager.h"
#include "item.h"
#include "item_manager.h"
#include "packet_structs.h"
#include "log.h"
#include "db.h"
#include "locale_service.h"
#include "common/length.h"
#include "exchange.h"
#include "DragonSoul.h"

void exchange_packet(LPCHARACTER ch, BYTE sub_header, bool is_me, DWORD arg1, TItemPos arg2, DWORD arg3, void * pvData = NULL);

// 교환 패킷
void exchange_packet(LPCHARACTER ch, BYTE sub_header, bool is_me, DWORD arg1, TItemPos arg2, DWORD arg3, void * pvData)
{
	if (!ch->GetDesc())
		return;

	struct packet_exchange pack_exchg;

	pack_exchg.header 		= GC::EXCHANGE;
	pack_exchg.length = sizeof(pack_exchg);
	pack_exchg.sub_header 	= sub_header;
	pack_exchg.is_me		= is_me;
	pack_exchg.arg1		= arg1;
	pack_exchg.arg2		= arg2;
	pack_exchg.arg3		= arg3;

	if (sub_header == ExchangeSub::GC::ITEM_ADD && pvData)
	{
		thecore_memcpy(&pack_exchg.alSockets, ((LPITEM) pvData)->GetSockets(), sizeof(pack_exchg.alSockets));
		thecore_memcpy(&pack_exchg.aAttr, ((LPITEM) pvData)->GetAttributes(), sizeof(pack_exchg.aAttr));
	}
	else
	{
		memset(&pack_exchg.alSockets, 0, sizeof(pack_exchg.alSockets));
		memset(&pack_exchg.aAttr, 0, sizeof(pack_exchg.aAttr));
	}

	ch->GetDesc()->Packet(&pack_exchg, sizeof(pack_exchg));
}

// 교환을 시작
bool CHARACTER::ExchangeStart(LPCHARACTER victim)
{
	if (this == victim)	// 자기 자신과는 교환을 못한다.
		return false;

	if (IsObserverMode())
	{
		ChatPacket(CHAT_TYPE_INFO, LC_TEXT("관전 상태에서는 교환을 할 수 없습니다."));
		return false;
	}

	if (victim->IsNPC())
		return false;

	//PREVENT_TRADE_WINDOW
	if ( IsOpenSafebox() || GetShopOwner() || GetMyShop() || IsCubeOpen())
	{
		ChatPacket( CHAT_TYPE_INFO, LC_TEXT("다른 거래창이 열려있을경우 거래를 할수 없습니다." ) );
		return false;
	}

	if ( victim->IsOpenSafebox() || victim->GetShopOwner() || victim->GetMyShop() || victim->IsCubeOpen() )
	{
		ChatPacket( CHAT_TYPE_INFO, LC_TEXT("상대방이 다른 거래중이라 거래를 할수 없습니다." ) );
		return false;
	}
	//END_PREVENT_TRADE_WINDOW
	int iDist = DISTANCE_APPROX(GetX() - victim->GetX(), GetY() - victim->GetY());

	// 거리 체크
	if (iDist >= EXCHANGE_MAX_DISTANCE)
		return false;

	if (GetExchange())
		return false;

	if (victim->GetExchange())
	{
		exchange_packet(this, ExchangeSub::GC::ALREADY, 0, 0, NPOS, 0);
		return false;
	}

	if (victim->IsBlockMode(BLOCK_EXCHANGE))
	{
		ChatPacket(CHAT_TYPE_INFO, LC_TEXT("상대방이 교환 거부 상태입니다."));
		return false;
	}

	SetExchange(M2_NEW CExchange(this));
	victim->SetExchange(M2_NEW CExchange(victim));

	victim->GetExchange()->SetCompany(GetExchange());
	GetExchange()->SetCompany(victim->GetExchange());

	//
	SetExchangeTime();
	victim->SetExchangeTime();

	exchange_packet(victim, ExchangeSub::GC::START, 0, GetVID(), NPOS, 0);
	exchange_packet(this, ExchangeSub::GC::START, 0, victim->GetVID(), NPOS, 0);

	return true;
}

CExchange::CExchange(LPCHARACTER pOwner)
{
	m_pCompany = NULL;

	m_bAccept = false;

	for (int i = 0; i < EXCHANGE_ITEM_MAX_NUM; ++i)
	{
		m_adwItemID[i] = 0;
		m_abItemSize[i] = 0;
		m_aItemPos[i] = NPOS;
		m_abItemDisplayPos[i] = 0;
	}

	m_lGold = 0;
	m_lWon = 0;	// [F-15]

	m_pOwner = pOwner;
	pOwner->SetExchange(this);

	m_pGrid = M2_NEW CGrid(EXCHANGE_GRID_WIDTH, EXCHANGE_GRID_HEIGHT);	// [F-18] vorher fest (4,3)
}

CExchange::~CExchange()
{
	M2_DELETE(m_pGrid);
}

// [F-03b] Item des Platzes i ueber seine ID - NULL, wenn der Platz leer ist oder das Item inzwischen
// zerstoert wurde. Ob es noch an seiner Stelle beim Besitzer liegt, prueft Check().
LPITEM CExchange::GetExchangeItem(int i) const
{
	if (i < 0 || i >= EXCHANGE_ITEM_MAX_NUM || !m_adwItemID[i])
		return NULL;

	return ITEM_MANAGER::instance().Find(m_adwItemID[i]);
}

bool CExchange::AddItem(TItemPos item_pos, BYTE display_pos)
{
	assert(m_pOwner != NULL && GetCompany());

	if (!item_pos.IsValidItemPosition())
		return false;

	// 장비는 교환할 수 없음
	if (item_pos.IsEquipPosition())
		return false;

	LPITEM item;

	if (!(item = m_pOwner->GetItem(item_pos)))
		return false;

	if (IS_SET(item->GetAntiFlag(), ITEM_ANTIFLAG_GIVE))
	{
		m_pOwner->ChatPacket(CHAT_TYPE_INFO, LC_TEXT("아이템을 건네줄 수 없습니다."));
		return false;
	}

	if (true == item->isLocked())
	{
		return false;
	}

	// [F-03b] der Handel merkt sich die ID - Items ohne ID (nur voruebergehend erzeugte) nicht handelbar
	if (!item->GetID())
	{
		sys_err("EXCHANGE AddItem: item %s without id (owner %s)", item->GetName(), m_pOwner->GetName());
		return false;
	}

	// 이미 교환창에 추가된 아이템인가?
	if (item->IsExchanging())
	{
		sys_log(0, "EXCHANGE under exchanging");
		return false;
	}

	// [F-18] Feldnummer ausdruecklich pruefen (vorher nur indirekt ueber CGrid::IsEmpty)
	if (display_pos >= EXCHANGE_ITEM_MAX_NUM)
	{
		sys_err("EXCHANGE AddItem: display_pos %u out of range (max %d, owner %s)", display_pos, EXCHANGE_ITEM_MAX_NUM, m_pOwner->GetName());
		return false;
	}

	if (!m_pGrid->IsEmpty(display_pos, 1, item->GetSize()))
	{
		sys_log(0, "EXCHANGE not empty item_pos %d %d %d", display_pos, 1, item->GetSize());
		return false;
	}

	Accept(false);
	GetCompany()->Accept(false);

	for (int i = 0; i < EXCHANGE_ITEM_MAX_NUM; ++i)
	{
		if (m_adwItemID[i])
			continue;

		m_adwItemID[i]		= item->GetID();
		m_abItemSize[i]		= item->GetSize();
		m_aItemPos[i]		= item_pos;
		m_abItemDisplayPos[i]	= display_pos;
		m_pGrid->Put(display_pos, 1, item->GetSize());

		item->SetExchanging(true);

		exchange_packet(m_pOwner, 
				ExchangeSub::GC::ITEM_ADD,
				true,
				item->GetVnum(),
				TItemPos(RESERVED_WINDOW, display_pos),
				item->GetCount(),
				item);

		exchange_packet(GetCompany()->GetOwner(),
				ExchangeSub::GC::ITEM_ADD, 
				false, 
				item->GetVnum(),
				TItemPos(RESERVED_WINDOW, display_pos),
				item->GetCount(),
				item);

		sys_log(0, "EXCHANGE AddItem success %s pos(%d, %d) %d", item->GetName(), item_pos.window_type, item_pos.cell, display_pos);

		return true;
	}

	// 추가할 공간이 없음
	return false;
}

bool CExchange::RemoveItem(BYTE pos)
{
	if (pos >= EXCHANGE_ITEM_MAX_NUM)
		return false;

	if (!m_adwItemID[pos])
		return false;

	TItemPos PosOfInventory = m_aItemPos[pos];

	if (LPITEM item = GetExchangeItem(pos))
		item->SetExchanging(false);

	m_pGrid->Get(m_abItemDisplayPos[pos], 1, m_abItemSize[pos]);

	exchange_packet(GetOwner(),	ExchangeSub::GC::ITEM_DEL, true, pos, NPOS, 0);
	exchange_packet(GetCompany()->GetOwner(), ExchangeSub::GC::ITEM_DEL, false, pos, PosOfInventory, 0);

	Accept(false);
	GetCompany()->Accept(false);

	m_adwItemID[pos]    = 0;
	m_abItemSize[pos]   = 0;
	m_aItemPos[pos]	    = NPOS;
	m_abItemDisplayPos[pos] = 0;
	return true;
}

bool CExchange::AddGold(long gold)
{
	if (gold <= 0)
		return false;

	if (GetOwner()->GetGold() < gold)
	{
		// 가지고 있는 돈이 부족.
		exchange_packet(GetOwner(), ExchangeSub::GC::LESS_GOLD, 0, 0, NPOS, 0);
		return false;
	}

	if ( LC_IsCanada() == true || LC_IsEurope() == true )
	{
		if ( m_lGold > 0 )
		{
			return false;
		}
	}

	Accept(false);
	GetCompany()->Accept(false);

	m_lGold = gold;

	exchange_packet(GetOwner(), ExchangeSub::GC::GOLD_ADD, true, m_lGold, NPOS, 0);
	exchange_packet(GetCompany()->GetOwner(), ExchangeSub::GC::GOLD_ADD, false, m_lGold, NPOS, 0);
	return true;
}

// [F-15] Won anbieten - wie AddGold (gleiche Regel "nur einmal" fuer Europa/Kanada, Annahme beider
// Seiten zuruecksetzen). Bestand wird beim Abschluss in Check() erneut geprueft.
bool CExchange::AddWon(long won)
{
	if (won <= 0 || won > WON_MAX)
		return false;

	if (GetOwner()->GetWon() < won)
	{
		exchange_packet(GetOwner(), ExchangeSub::GC::LESS_WON, 0, 0, NPOS, 0);
		return false;
	}

	if ( LC_IsCanada() == true || LC_IsEurope() == true )
	{
		if ( m_lWon > 0 )
		{
			return false;
		}
	}

	Accept(false);
	GetCompany()->Accept(false);

	m_lWon = won;

	exchange_packet(GetOwner(), ExchangeSub::GC::WON_ADD, true, m_lWon, NPOS, 0);
	exchange_packet(GetCompany()->GetOwner(), ExchangeSub::GC::WON_ADD, false, m_lWon, NPOS, 0);
	return true;
}

// 돈이 충분히 있는지, 교환하려는 아이템이 실제로 있는지 확인 한다.
bool CExchange::Check(int * piItemCount)
{
	if (GetOwner()->GetGold() < m_lGold)
		return false;

	if (GetOwner()->GetWon() < m_lWon)	// [F-15]
		return false;

	int item_count = 0;

	for (int i = 0; i < EXCHANGE_ITEM_MAX_NUM; ++i)
	{
		if (!m_adwItemID[i])
			continue;

		if (!m_aItemPos[i].IsValidItemPosition())
			return false;

		// [F-03b] Item muss noch existieren und unveraendert an seiner Stelle beim Besitzer liegen
		LPITEM item = GetExchangeItem(i);

		if (!item || item != GetOwner()->GetItem(m_aItemPos[i]) || !item->IsExchanging())
			return false;

		++item_count;
	}

	*piItemCount = item_count;
	return true;
}

bool CExchange::CheckSpace()
{
	// [F-16] Eine Pruef-Flaeche je Inventarseite (5x9) - wie GetEmptyInventory/IsEmptyItemGrid duerfen
	// Gegenstaende nicht ueber eine Seitengrenze reichen. Vorher fest 2 Seiten (INVENTORY_MAX_NUM / 2).
	static_assert(INVENTORY_PAGE_COUNT == 4 && INVENTORY_PAGE_SIZE % 5 == 0, "[F-16] s_grids an INVENTORY_PAGE_COUNT anpassen");
	static CGrid s_grids[INVENTORY_PAGE_COUNT] = {
		{ 5, INVENTORY_PAGE_SIZE / 5 }, { 5, INVENTORY_PAGE_SIZE / 5 }, { 5, INVENTORY_PAGE_SIZE / 5 }, { 5, INVENTORY_PAGE_SIZE / 5 },
	};

	for (int page = 0; page < INVENTORY_PAGE_COUNT; ++page)
		s_grids[page].Clear();

	LPCHARACTER	victim = GetCompany()->GetOwner();
	LPITEM item;

	int i;

	for (i = 0; i < INVENTORY_MAX_NUM; ++i)
	{
		if (!(item = victim->GetInventoryItem(i)))
			continue;

		s_grids[i / INVENTORY_PAGE_SIZE].Put(i % INVENTORY_PAGE_SIZE, 1, item->GetSize());
	}

	// 아... 뭔가 개병신 같지만... 용혼석 인벤을 노멀 인벤 보고 따라 만든 내 잘못이다 ㅠㅠ
	static std::vector <WORD> s_vDSGrid(DRAGON_SOUL_INVENTORY_MAX_NUM);
	
	// 일단 용혼석을 교환하지 않을 가능성이 크므로, 용혼석 인벤 복사는 용혼석이 있을 때 하도록 한다.
	bool bDSInitialized = false;
	
	for (i = 0; i < EXCHANGE_ITEM_MAX_NUM; ++i)
	{
		if (!m_adwItemID[i])
			continue;

		if (!(item = GetExchangeItem(i)))	// [F-03b] zerstoert - Check() hat den Handel dann schon abgelehnt
			return false;

		if (item->IsDragonSoul())
		{
			if (!victim->DragonSoul_IsQualified())
			{
				return false;
			}

			if (!bDSInitialized)
			{
				bDSInitialized = true;
				victim->CopyDragonSoulItemGrid(s_vDSGrid);
			}

			bool bExistEmptySpace = false;
			WORD wBasePos = DSManager::instance().GetBasePosition(item);
			if (wBasePos >= DRAGON_SOUL_INVENTORY_MAX_NUM)
				return false;
			
			for (int iSlot = 0; iSlot < DRAGON_SOUL_BOX_SIZE; iSlot++)
			{
				WORD wPos = wBasePos + iSlot;
				// if (0 == s_vDSGrid[wBasePos])
				if (0 == s_vDSGrid[wPos]) // Fix
				{
					bool bEmpty = true;
					for (int j = 1; j < item->GetSize(); j++)
					{
						if (s_vDSGrid[wPos + j * DRAGON_SOUL_BOX_COLUMN_NUM])
						{
							bEmpty = false;
							break;
						}
					}
					if (bEmpty)
					{
						for (int j = 0; j < item->GetSize(); j++)
						{
							s_vDSGrid[wPos + j * DRAGON_SOUL_BOX_COLUMN_NUM] =  wPos + 1;
						}
						bExistEmptySpace = true;
						break;
					}
				}
				if (bExistEmptySpace)
					break;
			}
			if (!bExistEmptySpace)
				return false;
		}
		else
		{
			// [F-16] erste Seite mit passendem freien Platz (Reihenfolge wie GetEmptyInventory)
			bool bPlaced = false;

			for (int page = 0; page < INVENTORY_PAGE_COUNT && !bPlaced; ++page)
			{
				const int iPos = s_grids[page].FindBlank(1, item->GetSize());

				if (iPos >= 0)
				{
					s_grids[page].Put(iPos, 1, item->GetSize());
					bPlaced = true;
				}
			}

			if (!bPlaced)
				return false;
		}
	}

	return true;
}

// 교환 끝 (아이템과 돈 등을 실제로 옮긴다)
bool CExchange::Done()
{
	int		empty_pos, i;
	LPITEM	item;

	LPCHARACTER	victim = GetCompany()->GetOwner();

	for (i = 0; i < EXCHANGE_ITEM_MAX_NUM; ++i)
	{
		if (!m_adwItemID[i])
			continue;

		if (!(item = GetExchangeItem(i)))	// [F-03b] kann nach Check() nicht vorkommen
		{
			sys_err("Exchange::Done : item id %u of %s no longer exists", m_adwItemID[i], m_pOwner->GetName());
			m_adwItemID[i] = 0;
			continue;
		}

		if (item->IsDragonSoul())
			empty_pos = victim->GetEmptyDragonSoulInventory(item);
		else
			empty_pos = victim->GetEmptyInventory(item->GetSize());

		if (empty_pos < 0)
		{
			sys_err("Exchange::Done : Cannot find blank position in inventory %s <-> %s item %s", 
					m_pOwner->GetName(), victim->GetName(), item->GetName());
			continue;
		}

		assert(empty_pos >= 0);

		m_pOwner->SyncQuickslot(QUICKSLOT_TYPE_ITEM, item->GetCell(), 255);

		item->RemoveFromCharacter();
		if (item->IsDragonSoul())
			item->AddToCharacter(victim, TItemPos(DRAGON_SOUL_INVENTORY, empty_pos));
		else
			item->AddToCharacter(victim, TItemPos(INVENTORY, empty_pos));
		ITEM_MANAGER::instance().FlushDelayedSave(item);

		item->SetExchanging(false);
		{
			char exchange_buf[51];

			snprintf(exchange_buf, sizeof(exchange_buf), "%s %u %u", item->GetName(), GetOwner()->GetPlayerID(), item->GetCount());
			LogManager::instance().ItemLog(victim, item, "EXCHANGE_TAKE", exchange_buf);

			snprintf(exchange_buf, sizeof(exchange_buf), "%s %u %u", item->GetName(), victim->GetPlayerID(), item->GetCount());
			LogManager::instance().ItemLog(GetOwner(), item, "EXCHANGE_GIVE", exchange_buf);

			if (item->GetVnum() >= 80003 && item->GetVnum() <= 80007)
			{
				LogManager::instance().GoldBarLog(victim->GetPlayerID(), item->GetID(), EXCHANGE_TAKE, "");
				LogManager::instance().GoldBarLog(GetOwner()->GetPlayerID(), item->GetID(), EXCHANGE_GIVE, "");
			}
		}

		m_adwItemID[i] = 0;
	}

	if (m_lGold)
	{
		GetOwner()->PointChange(POINT_GOLD, -m_lGold, true);
		victim->PointChange(POINT_GOLD, m_lGold, true);

		if (m_lGold > 1000)
		{
			char exchange_buf[51];
			snprintf(exchange_buf, sizeof(exchange_buf), "%u %s", GetOwner()->GetPlayerID(), GetOwner()->GetName());
			LogManager::instance().CharLog(victim, m_lGold, "EXCHANGE_GOLD_TAKE", exchange_buf);

			snprintf(exchange_buf, sizeof(exchange_buf), "%u %s", victim->GetPlayerID(), victim->GetName());
			LogManager::instance().CharLog(GetOwner(), m_lGold, "EXCHANGE_GOLD_GIVE", exchange_buf);
		}
	}

	// [F-15] Won: Grenzen sind in Accept() vor jeder Buchung geprueft; jede Uebergabe wird protokolliert
	if (m_lWon)
	{
		GetOwner()->PointChange(POINT_WON, -m_lWon, true);
		victim->PointChange(POINT_WON, m_lWon, true);

		char exchange_buf[51];
		snprintf(exchange_buf, sizeof(exchange_buf), "%u %s", GetOwner()->GetPlayerID(), GetOwner()->GetName());
		LogManager::instance().CharLog(victim, m_lWon, "EXCHANGE_WON_TAKE", exchange_buf);

		snprintf(exchange_buf, sizeof(exchange_buf), "%u %s", victim->GetPlayerID(), victim->GetName());
		LogManager::instance().CharLog(GetOwner(), m_lWon, "EXCHANGE_WON_GIVE", exchange_buf);
	}

	m_pGrid->Clear();
	return true;
}

// 교환을 동의
bool CExchange::Accept(bool bAccept)
{
	if (m_bAccept == bAccept)
		return true;

	m_bAccept = bAccept;

	// 둘 다 동의 했으므로 교환 성립
	if (m_bAccept && GetCompany()->m_bAccept)
	{
		int	iItemCount;

		LPCHARACTER victim = GetCompany()->GetOwner();

		//PREVENT_PORTAL_AFTER_EXCHANGE
		GetOwner()->SetExchangeTime();
		victim->SetExchangeTime();		
		//END_PREVENT_PORTAL_AFTER_EXCHANGE

		// exchange_check 에서는 교환할 아이템들이 제자리에 있나 확인하고,
		// 엘크도 충분히 있나 확인한다, 두번째 인자로 교환할 아이템 개수
		// 를 리턴한다.
		if (!Check(&iItemCount))
		{
			GetOwner()->ChatPacket(CHAT_TYPE_INFO, LC_TEXT("돈이 부족하거나 아이템이 제자리에 없습니다."));
			victim->ChatPacket(CHAT_TYPE_INFO, LC_TEXT("상대방의 돈이 부족하거나 아이템이 제자리에 없습니다."));
			goto EXCHANGE_END;
		}

		// 리턴 받은 아이템 개수로 상대방의 소지품에 남은 자리가 있나 확인한다.
		if (!CheckSpace())
		{
			GetOwner()->ChatPacket(CHAT_TYPE_INFO, LC_TEXT("상대방의 소지품에 빈 공간이 없습니다."));
			victim->ChatPacket(CHAT_TYPE_INFO, LC_TEXT("소지품에 빈 공간이 없습니다."));
			goto EXCHANGE_END;
		}

		// 상대방도 마찬가지로..
		if (!GetCompany()->Check(&iItemCount))
		{
			victim->ChatPacket(CHAT_TYPE_INFO, LC_TEXT("돈이 부족하거나 아이템이 제자리에 없습니다."));
			GetOwner()->ChatPacket(CHAT_TYPE_INFO, LC_TEXT("상대방의 돈이 부족하거나 아이템이 제자리에 없습니다."));
			goto EXCHANGE_END;
		}

		if (!GetCompany()->CheckSpace())
		{
			victim->ChatPacket(CHAT_TYPE_INFO, LC_TEXT("상대방의 소지품에 빈 공간이 없습니다."));
			GetOwner()->ChatPacket(CHAT_TYPE_INFO, LC_TEXT("소지품에 빈 공간이 없습니다."));
			goto EXCHANGE_END;
		}

		// [F-03a] Gold-Obergrenze beim Abschluss erneut pruefen: ELK_ADD prueft das Gold des Partners nur beim
		// Eintragen. Bekam er danach Gold (Aufheben, Quest, GM), zog Done dem Geber das Gold ab, waehrend
		// PointChange beim Empfaenger still abbrach ([OVERFLOW_GOLD]) - Gold verloren (nachgestellt: 5000).
		// Gleiche Regel wie ELK_ADD/PointChange (Gold + Zugang < GOLD_MAX); Done bucht erst den Zugang, dann
		// den eigenen Abgang, deshalb ohne Abzug des eigenen Angebots. Abbruch, bevor sich etwas bewegt.
		{
			const int64_t llOwnerTotal = static_cast<int64_t>(GetOwner()->GetGold()) + static_cast<int64_t>(GetCompany()->m_lGold);
			const int64_t llVictimTotal = static_cast<int64_t>(victim->GetGold()) + static_cast<int64_t>(m_lGold);

			if (llOwnerTotal >= GOLD_MAX || llVictimTotal >= GOLD_MAX)
			{
				LPCHARACTER pkOver = llOwnerTotal >= GOLD_MAX ? GetOwner() : victim;
				LPCHARACTER pkOther = pkOver == GetOwner() ? victim : GetOwner();

				sys_err("[OVERFLOW_GOLD] exchange refused: %s (%u) gold %d would exceed GOLD_MAX (gold offers: %s %ld, %s %ld)",
						pkOver->GetName(), pkOver->GetPlayerID(), pkOver->GetGold(),
						GetOwner()->GetName(), m_lGold, victim->GetName(), GetCompany()->m_lGold);
				pkOver->ChatPacket(CHAT_TYPE_INFO, LC_TEXT("액수가 20억 냥을 초과하여 거래를 할수가 없습니다.."));
				pkOther->ChatPacket(CHAT_TYPE_INFO, LC_TEXT("상대방의 총금액이 20억 냥을 초과하여 거래를 할수가 없습니다.."));
				goto EXCHANGE_END;
			}
		}

		// [F-15] Won-Obergrenze genauso (Bestand + Zugang <= WON_MAX), Abbruch bevor sich etwas bewegt
		{
			const int64_t llOwnerWon = static_cast<int64_t>(GetOwner()->GetWon()) + static_cast<int64_t>(GetCompany()->m_lWon);
			const int64_t llVictimWon = static_cast<int64_t>(victim->GetWon()) + static_cast<int64_t>(m_lWon);

			if (llOwnerWon > WON_MAX || llVictimWon > WON_MAX)
			{
				LPCHARACTER pkOver = llOwnerWon > WON_MAX ? GetOwner() : victim;
				LPCHARACTER pkOther = pkOver == GetOwner() ? victim : GetOwner();

				sys_err("[OVERFLOW_WON] exchange refused: %s (%u) won %d would exceed WON_MAX (won offers: %s %ld, %s %ld)",
						pkOver->GetName(), pkOver->GetPlayerID(), pkOver->GetWon(),
						GetOwner()->GetName(), m_lWon, victim->GetName(), GetCompany()->m_lWon);
				pkOver->ChatPacket(CHAT_TYPE_INFO, LC_TEXT("You cannot trade: you would have more than %d Won."), WON_MAX);
				pkOther->ChatPacket(CHAT_TYPE_INFO, LC_TEXT("You cannot trade: your trade partner would have more than %d Won."), WON_MAX);
				goto EXCHANGE_END;
			}
		}

		if (db_clientdesc->GetSocket() == INVALID_SOCKET)
		{
			sys_err("Cannot use exchange feature while DB cache connection is dead.");
			victim->ChatPacket(CHAT_TYPE_INFO, "Unknown error");
			GetOwner()->ChatPacket(CHAT_TYPE_INFO, "Unknown error");
			goto EXCHANGE_END;
		}

		if (Done())
		{
			if (GetCompany()->Done())
			{
				// [F-03] Beide Seiten SOFORT speichern (vorher nur der Geber von Gold, und erst am Ende des Pulses):
				// die Items gehen per FlushDelayedSave sofort an db, die Spielerdaten (Gold) lagen bis zu 3 min
				// (save_event) nur im Speicher. Absturz des Kerns danach -> Empfaenger verlor das Gold, und im
				// selben Puls konnte der Zahler sein Gold behalten, waehrend das Item schon beim Empfaenger stand.
				// [F-03d] und db schreibt beide samt Items sofort in die Datenbank (Absturz von db).
				CHARACTER_MANAGER::instance().SaveAndFlushTrade(GetOwner(), victim);

				// INTERNATIONAL_VERSION
				GetOwner()->ChatPacket(CHAT_TYPE_INFO, LC_TEXT("%s 님과의 교환이 성사 되었습니다."), victim->GetName());
				victim->ChatPacket(CHAT_TYPE_INFO, LC_TEXT("%s 님과의 교환이 성사 되었습니다."), GetOwner()->GetName());
				// END_OF_INTERNATIONAL_VERSION
			}
		}

EXCHANGE_END:
		Cancel();
		return false;
	}
	else
	{
		// 아니면 accept에 대한 패킷을 보내자.
		exchange_packet(GetOwner(), ExchangeSub::GC::ACCEPT, true, m_bAccept, NPOS, 0);
		exchange_packet(GetCompany()->GetOwner(), ExchangeSub::GC::ACCEPT, false, m_bAccept, NPOS, 0);
		return true;
	}
}

// 교환 취소
void CExchange::Cancel()
{
	exchange_packet(GetOwner(), ExchangeSub::GC::END, 0, 0, NPOS, 0);
	GetOwner()->SetExchange(NULL);

	for (int i = 0; i < EXCHANGE_ITEM_MAX_NUM; ++i)
	{
		if (LPITEM item = GetExchangeItem(i))	// [F-03b] bereits zerstoerte Items werden uebersprungen
			item->SetExchanging(false);
	}

	if (GetCompany())
	{
		GetCompany()->SetCompany(NULL);
		GetCompany()->Cancel();
	}

	M2_DELETE(this);
}

