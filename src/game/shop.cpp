#include "stdafx.h"
#include "libgame/grid.h"
#include "constants.h"
#include "utils.h"
#include "config.h"
#include "shop.h"
#include "desc.h"
#include "desc_manager.h"
#include "char.h"
#include "char_manager.h"
#include "item.h"
#include "item_manager.h"
#include "buffer_manager.h"
#include "packet_structs.h"
#include "log.h"
#include "db.h"
#include "questmanager.h"
#include "mob_manager.h"
#include "locale_service.h"

/* ------------------------------------------------------------------------------------ */
CShop::CShop()
	: m_dwVnum(0), m_dwNPCVnum(0), m_pkPC(NULL)
{
	m_pGrid = M2_NEW CGrid(5, 9);
}

CShop::~CShop()
{
	TPacketGCShop pack;

	pack.header		= GC::SHOP;
	pack.subheader	= ShopSub::GC::END;
	pack.length		= sizeof(TPacketGCShop);

	Broadcast(&pack, sizeof(pack));

	GuestMapType::iterator it;

	it = m_map_guest.begin();

	while (it != m_map_guest.end())
	{
		LPCHARACTER ch = it->first;
		ch->SetShop(NULL);
		++it;
	}

	M2_DELETE(m_pGrid);
}

void CShop::SetPCShop(LPCHARACTER ch)
{
	m_pkPC = ch;
}

bool CShop::Create(DWORD dwVnum, DWORD dwNPCVnum, TShopItemTable * pTable)
{
	/*
	   if (NULL == CMobManager::instance().Get(dwNPCVnum))
	   {
	   sys_err("No such a npc by vnum %d", dwNPCVnum);
	   return false;
	   }
	 */
	sys_log(0, "SHOP #%d (Shopkeeper %d)", dwVnum, dwNPCVnum);

	m_dwVnum = dwVnum;
	m_dwNPCVnum = dwNPCVnum;

	BYTE bItemCount;

	for (bItemCount = 0; bItemCount < SHOP_HOST_ITEM_MAX_NUM; ++bItemCount)
		if (0 == (pTable + bItemCount)->vnum)
			break;

	SetShopItems(pTable, bItemCount);
	return true;
}

void CShop::SetShopItems(TShopItemTable * pTable, BYTE bItemCount)
{
	if (bItemCount > SHOP_HOST_ITEM_MAX_NUM)
		return;

	m_pGrid->Clear();

	m_itemVector.resize(SHOP_HOST_ITEM_MAX_NUM);
	memset(&m_itemVector[0], 0, sizeof(SHOP_ITEM) * m_itemVector.size());

	TShopItemTable * const pFirst = pTable;

	for (int i = 0; i < bItemCount; ++i)
	{
		// [R2-01] Eintrag ueber den Index waehlen: vorher wurde pTable nur am Schleifenende erhoeht, nach jedem
		// "continue" lasen alle folgenden Durchlaeufe denselben (abgelehnten) Eintrag.
		pTable = pFirst + i;

		LPITEM pkItem = NULL;
		const TItemTable * item_table;

		if (m_pkPC)
		{
			pkItem = m_pkPC->GetItem(pTable->pos);

			if (!pkItem)
			{
				sys_err("cannot find item on pos (%d, %d) (name: %s)", pTable->pos.window_type, pTable->pos.cell, m_pkPC->GetName());
				continue;
			}

			item_table = pkItem->GetProto();
		}
		else
		{
			if (!pTable->vnum)
				continue;

			item_table = ITEM_MANAGER::instance().GetTable(pTable->vnum);
		}

		if (!item_table)
		{
			sys_err("Shop: no item table by item vnum #%d", pTable->vnum);
			continue;
		}

		int iPos;

		if (IsPCShop())
		{
			sys_log(0, "MyShop: use position %d", pTable->display_pos);
			iPos = pTable->display_pos;
		}
		else
			iPos = m_pGrid->FindBlank(1, item_table->bSize);

		if (iPos < 0)
		{
			sys_err("not enough shop window");
			continue;
		}

		// [R2-01] Raster ist 5 x 9 = 45 Felder, m_itemVector nur SHOP_HOST_ITEM_MAX_NUM (40) -> Feld 40..44 waere
		// hinter den Vektor geschrieben worden (Privatladen: display_pos vom Client, NPC-Laden: FindBlank)
		if (iPos >= static_cast<int>(m_itemVector.size()))
		{
			sys_err("Shop: position %d out of range (max %d)", iPos, static_cast<int>(m_itemVector.size()) - 1);
			continue;
		}

		if (!m_pGrid->IsEmpty(iPos, 1, item_table->bSize))
		{
			if (IsPCShop())
			{
				sys_err("not empty position for pc shop %s[%d]", m_pkPC->GetName(), m_pkPC->GetPlayerID());
			}
			else
			{
				sys_err("not empty position for npc shop");
			}
			continue;
		}

		m_pGrid->Put(iPos, 1, item_table->bSize);

		SHOP_ITEM & item = m_itemVector[iPos];

		item.pkItem = pkItem;
		item.itemid = 0;

		if (item.pkItem)
		{
			item.vnum = pkItem->GetVnum();
			item.count = pkItem->GetCount(); // PC 샵의 경우 아이템 개수는 진짜 아이템의 개수여야 한다.
			item.price = pTable->price; // 가격도 사용자가 정한대로..
			item.won_price = pTable->won_price;	// [F-15] in OpenMyShop auf 0..WON_MAX geprueft
			item.itemid	= pkItem->GetID();
		}
		else
		{
			item.vnum = pTable->vnum;
			item.count = pTable->count;
			item.won_price = 0;	// [F-15] NPC-Laden: nur Yang

			if (IS_SET(item_table->dwFlags, ITEM_FLAG_COUNT_PER_1GOLD))
			{
				if (item_table->dwGold == 0)
					item.price = item.count;
				else
					item.price = item.count / item_table->dwGold;
			}
			else
				item.price = item_table->dwGold * item.count;
		}

		char name[128];
		snprintf(name, sizeof(name), "%-20s(#%-5d) (x %d)", item_table->szName, (int) item.vnum, item.count);

		sys_log(0, "SHOP_ITEM: %s PRICE %-5ld", name, item.price);
	}
}

int CShop::Buy(LPCHARACTER ch, BYTE pos)
{
	if (pos >= m_itemVector.size())
	{
		sys_log(0, "Shop::Buy : invalid position %d : %s", pos, ch->GetName());
		return ShopSub::GC::INVALID_POS;
	}

	sys_log(0, "Shop::Buy : name %s pos %d", ch->GetName(), pos);

	GuestMapType::iterator it = m_map_guest.find(ch);

	if (it == m_map_guest.end())
		return ShopSub::GC::END;

	SHOP_ITEM& r_item = m_itemVector[pos];

	// if (r_item.price <= 0)
	if (r_item.price < 0) // Fix
	{
		LogManager::instance().HackLog("SHOP_BUY_GOLD_OVERFLOW", ch);
		return ShopSub::GC::NOT_ENOUGH_MONEY;
	}

	LPITEM pkSelectedItem = ITEM_MANAGER::instance().Find(r_item.itemid);

	if (IsPCShop())
	{
		if (!pkSelectedItem)
		{
			sys_log(0, "Shop::Buy : Critical: This user seems to be a hacker : invalid pcshop item : BuyerPID:%d SellerPID:%d",
					ch->GetPlayerID(),
					m_pkPC->GetPlayerID());

			return false;
		}

		if ((pkSelectedItem->GetOwner() != m_pkPC))
		{
			sys_log(0, "Shop::Buy : Critical: This user seems to be a hacker : invalid pcshop item : BuyerPID:%d SellerPID:%d",
					ch->GetPlayerID(),
					m_pkPC->GetPlayerID());

			return false;
		}
	}

	// [R2-04] Preis in 64 Bit rechnen (x3 fuer fremdes Reich) und auf 0..GOLD_MAX-1 begrenzen: ein Preis ab 2^31
	// wurde vorher durch "(int) dwPrice" negativ -> Vergleich bestanden, PointChange haette dem Kaeufer gutgeschrieben.
	int64_t llPrice = static_cast<int64_t>(r_item.price);

	if (it->second)	// if other empire, price is triple
		llPrice *= 3;

	if (llPrice < 0 || llPrice >= GOLD_MAX)
	{
		sys_err("Shop::Buy : price out of range %lld (buyer %s)", static_cast<long long>(llPrice), ch->GetName());
		LogManager::instance().HackLog("SHOP_BUY_GOLD_OVERFLOW", ch);
		return ShopSub::GC::NOT_ENOUGH_MONEY;
	}

	DWORD dwPrice = static_cast<DWORD>(llPrice);	// ab hier < GOLD_MAX, die (int)-Umwandlungen sind verlustfrei

	if (static_cast<int64_t>(ch->GetGold()) < llPrice)
	{
		sys_log(1, "Shop::Buy : Not enough money : %s has %d, price %d", ch->GetName(), ch->GetGold(), dwPrice);
		return ShopSub::GC::NOT_ENOUGH_MONEY;
	}

	// [F-15] Won-Anteil (nur Privatladen; Preis "x Won y Yang", beide Teile zusammen gebucht)
	DWORD dwWonPrice = m_pkPC ? r_item.won_price : 0;

	if (dwWonPrice > static_cast<DWORD>(WON_MAX))
	{
		sys_err("Shop::Buy : invalid won price %u (seller %s)", dwWonPrice, m_pkPC ? m_pkPC->GetName() : "");
		return ShopSub::GC::END;
	}

	if (static_cast<int64_t>(ch->GetWon()) < static_cast<int64_t>(dwWonPrice))
	{
		sys_log(1, "Shop::Buy : Not enough won : %s has %d, won price %u", ch->GetName(), ch->GetWon(), dwWonPrice);
		return ShopSub::GC::NOT_ENOUGH_WON;
	}

	LPITEM item;

	if (m_pkPC) // 피씨가 운영하는 샵은 피씨가 실제 아이템을 가지고있어야 한다.
		item = r_item.pkItem;
	else
		item = ITEM_MANAGER::instance().CreateItem(r_item.vnum, r_item.count);

	if (!item)
		return ShopSub::GC::SOLD_OUT;

	if (!m_pkPC)
	{
		if (quest::CQuestManager::instance().GetEventFlag("hivalue_item_sell") == 0)
		{
			//축복의 구슬 && 만년한철 이벤트 
			if (item->GetVnum() == 70024 || item->GetVnum() == 70035)
			{
				return ShopSub::GC::END;
			}
		}
	}

	int iEmptyPos;
	if (item->IsDragonSoul())
	{
		iEmptyPos = ch->GetEmptyDragonSoulInventory(item);
	}
	else
	{
		iEmptyPos = ch->GetEmptyInventory(item->GetSize());
	}

	if (iEmptyPos < 0)
	{
		if (m_pkPC)
		{
			sys_log(1, "Shop::Buy at PC Shop : Inventory full : %s size %d", ch->GetName(), item->GetSize());
			return ShopSub::GC::INVENTORY_FULL;
		}
		else
		{
			sys_log(1, "Shop::Buy : Inventory full : %s size %d", ch->GetName(), item->GetSize());
			M2_DESTROY_ITEM(item);
			return ShopSub::GC::INVENTORY_FULL;
		}
	}

	// [F-03a] Privatladen: Verkaeufer darf durch den Erloes GOLD_MAX nicht erreichen - sonst zog PointChange
	// dem Kaeufer das Gold ab und brach beim Verkaeufer still ab ([OVERFLOW_GOLD], Gold verloren). Geprueft
	// vor jeder Buchung mit dem vollen Preis (Erloes nach Steuer ist hoechstens so hoch).
	if (m_pkPC && static_cast<int64_t>(m_pkPC->GetGold()) + static_cast<int64_t>(dwPrice) >= GOLD_MAX)
	{
		sys_err("[OVERFLOW_GOLD] shop buy refused: seller %s (%u) gold %d price %u buyer %s",
				m_pkPC->GetName(), m_pkPC->GetPlayerID(), m_pkPC->GetGold(), dwPrice, ch->GetName());
		ch->ChatPacket(CHAT_TYPE_INFO, LC_TEXT("상대방의 총금액이 20억 냥을 초과하여 거래를 할수가 없습니다.."));
		m_pkPC->ChatPacket(CHAT_TYPE_INFO, LC_TEXT("20억냥이 초과하여 물품을 팔수 없습니다."));
		return ShopSub::GC::END;	// Item (r_item.pkItem) bleibt beim Verkaeufer, es wurde nichts gebucht
	}

	// [F-15] gleiche Regel fuer Won: Verkaeufer darf WON_MAX nicht ueberschreiten -> Kauf abgelehnt
	if (m_pkPC && dwWonPrice && static_cast<int64_t>(m_pkPC->GetWon()) + static_cast<int64_t>(dwWonPrice) > WON_MAX)
	{
		sys_err("[OVERFLOW_WON] shop buy refused: seller %s (%u) won %d won price %u buyer %s",
				m_pkPC->GetName(), m_pkPC->GetPlayerID(), m_pkPC->GetWon(), dwWonPrice, ch->GetName());
		ch->ChatPacket(CHAT_TYPE_INFO, LC_TEXT("You cannot buy this: the seller would have more than %d Won."), WON_MAX);
		m_pkPC->ChatPacket(CHAT_TYPE_INFO, LC_TEXT("You cannot sell: you would have more than %d Won."), WON_MAX);
		return ShopSub::GC::END;
	}

	ch->PointChange(POINT_GOLD, -(int) dwPrice, false);

	if (dwWonPrice)
		ch->PointChange(POINT_WON, -static_cast<int>(dwWonPrice), false);	// [F-15] Bestand oben geprueft

	//세금 계산
	DWORD dwTax = 0;
	int iVal = 0;

	if (LC_IsYMIR() ||  LC_IsKorea())
	{
		if (0 < (iVal = quest::CQuestManager::instance().GetEventFlag("trade_tax")))
		{
			if (iVal > 100)
				iVal = 100;

			dwTax = static_cast<DWORD>(static_cast<uint64_t>(dwPrice) * iVal / 100);	// [R2-04] 64 Bit
			dwPrice = dwPrice - dwTax;
		}
		else
		{
			iVal = 3;
			dwTax = static_cast<DWORD>(static_cast<uint64_t>(dwPrice) * iVal / 100);	// [R2-04] 64 Bit
			dwPrice = dwPrice - dwTax;			
		}
	}
	else
	{
		iVal = quest::CQuestManager::instance().GetEventFlag("personal_shop");

		if (0 < iVal)
		{
			if (iVal > 100)
				iVal = 100;

			dwTax = static_cast<DWORD>(static_cast<uint64_t>(dwPrice) * iVal / 100);	// [R2-04] 64 Bit
			dwPrice = dwPrice - dwTax;
		}
		else
		{
			iVal = 0;
			dwTax = 0;
		}
	}

	// [F-15] gleicher Steuersatz fuer den Won-Anteil (ganzzahlig abgerundet)
	const DWORD dwWonPaid = dwWonPrice;

	if (dwWonPrice && iVal > 0)
		dwWonPrice -= dwWonPrice * iVal / 100;

	if (m_pkPC)
	{
		m_pkPC->SyncQuickslot(QUICKSLOT_TYPE_ITEM, item->GetCell(), 255);

		char buf[512];

		if (item->GetVnum() >= 80003 && item->GetVnum() <= 80007)
		{
			snprintf(buf, sizeof(buf), "%s FROM: %u TO: %u PRICE: %u", item->GetName(), ch->GetPlayerID(), m_pkPC->GetPlayerID(), dwPrice);
			LogManager::instance().GoldBarLog(ch->GetPlayerID(), item->GetID(), SHOP_BUY, buf);
			LogManager::instance().GoldBarLog(m_pkPC->GetPlayerID(), item->GetID(), SHOP_SELL, buf);
		}
		
		item->RemoveFromCharacter();
		if (item->IsDragonSoul())
			item->AddToCharacter(ch, TItemPos(DRAGON_SOUL_INVENTORY, iEmptyPos));
		else
			item->AddToCharacter(ch, TItemPos(INVENTORY, iEmptyPos));
		ITEM_MANAGER::instance().FlushDelayedSave(item);
		

		snprintf(buf, sizeof(buf), "%s %u(%s) %u %u", item->GetName(), m_pkPC->GetPlayerID(), m_pkPC->GetName(), dwPrice, item->GetCount());
		LogManager::instance().ItemLog(ch, item, "SHOP_BUY", buf);

		snprintf(buf, sizeof(buf), "%s %u(%s) %u %u", item->GetName(), ch->GetPlayerID(), ch->GetName(), dwPrice, item->GetCount());
		LogManager::instance().ItemLog(m_pkPC, item, "SHOP_SELL", buf);

		r_item.pkItem = NULL;
		BroadcastUpdateItem(pos);

		m_pkPC->PointChange(POINT_GOLD, dwPrice, false);

		if (dwWonPaid)	// [F-15]
		{
			m_pkPC->PointChange(POINT_WON, static_cast<int>(dwWonPrice), false);

			snprintf(buf, sizeof(buf), "%u %u(%s) paid %u got %u", item->GetID(), m_pkPC->GetPlayerID(), m_pkPC->GetName(), dwWonPaid, dwWonPrice);
			LogManager::instance().CharLog(ch, dwWonPaid, "SHOP_WON_BUY", buf);

			snprintf(buf, sizeof(buf), "%u %u(%s) paid %u got %u", item->GetID(), ch->GetPlayerID(), ch->GetName(), dwWonPaid, dwWonPrice);
			LogManager::instance().CharLog(m_pkPC, dwWonPrice, "SHOP_WON_SELL", buf);
		}

		if (iVal > 0)
			m_pkPC->ChatPacket(CHAT_TYPE_INFO, LC_TEXT("판매금액의 %d %% 가 세금으로 나가게됩니다"), iVal);

	}
	else
	{
		if (item->IsDragonSoul())
			item->AddToCharacter(ch, TItemPos(DRAGON_SOUL_INVENTORY, iEmptyPos));
		else
			item->AddToCharacter(ch, TItemPos(INVENTORY, iEmptyPos));
		ITEM_MANAGER::instance().FlushDelayedSave(item);
		LogManager::instance().ItemLog(ch, item, "BUY", item->GetName());

		if (item->GetVnum() >= 80003 && item->GetVnum() <= 80007)
		{
			LogManager::instance().GoldBarLog(ch->GetPlayerID(), item->GetID(), PERSONAL_SHOP_BUY, "");
		}

		DBManager::instance().SendMoneyLog(MONEY_LOG_SHOP, item->GetVnum(), -(int) dwPrice);
	}

	if (item)
		sys_log(0, "SHOP: BUY: name %s %s(x %d):%u price %u won %u", ch->GetName(), item->GetName(), item->GetCount(), item->GetID(), dwPrice, dwWonPaid);

    // [F-03] Sofort speichern: das Item ging per FlushDelayedSave sofort an db, das Gold (Kaeufer, beim
    // Privatladen auch Verkaeufer - vorher gar nicht gespeichert) erst am Pulsende bzw. per save_event.
    // [F-03d] und db schreibt Kaeufer (und Verkaeufer) samt Items sofort in die Datenbank.
    CHARACTER_MANAGER::instance().SaveAndFlushTrade(ch, m_pkPC);

    return (ShopSub::GC::OK);
}

bool CShop::AddGuest(LPCHARACTER ch, DWORD owner_vid, bool bOtherEmpire)
{
	if (!ch)
		return false;

	if (ch->GetExchange())
		return false;

	if (ch->GetShop())
		return false;

	ch->SetShop(this);

	m_map_guest.insert(GuestMapType::value_type(ch, bOtherEmpire));

	TPacketGCShop pack;

	pack.header		= GC::SHOP;
	pack.length = sizeof(pack);
	pack.subheader	= ShopSub::GC::START;

	TPacketGCShopStart pack2;

	memset(&pack2, 0, sizeof(pack2));
	pack2.owner_vid = owner_vid;

	for (DWORD i = 0; i < m_itemVector.size() && i < SHOP_HOST_ITEM_MAX_NUM; ++i)
	{
		const SHOP_ITEM & item = m_itemVector[i];

		//HIVALUE_ITEM_EVENT
		if (quest::CQuestManager::instance().GetEventFlag("hivalue_item_sell") == 0)
		{
			//축복의 구슬 && 만년한철 이벤트 
			if (item.vnum == 70024 || item.vnum == 70035)
			{				
				continue;
			}
		}
		//END_HIVALUE_ITEM_EVENT
		if (m_pkPC && !item.pkItem)
			continue;

		pack2.items[i].vnum = item.vnum;

		if (bOtherEmpire) // no empire price penalty for pc shop
			pack2.items[i].price = item.price * 3;
		else
			pack2.items[i].price = item.price;

		pack2.items[i].count = item.count;
		pack2.items[i].won_price = item.won_price;	// [F-15]

		if (item.pkItem)
		{
			thecore_memcpy(pack2.items[i].alSockets, item.pkItem->GetSockets(), sizeof(pack2.items[i].alSockets));
			thecore_memcpy(pack2.items[i].aAttr, item.pkItem->GetAttributes(), sizeof(pack2.items[i].aAttr));
		}
	}

	pack.length = sizeof(pack) + sizeof(pack2);

	ch->GetDesc()->BufferedPacket(&pack, sizeof(TPacketGCShop));
	ch->GetDesc()->Packet(&pack2, sizeof(TPacketGCShopStart));
	return true;
}

void CShop::RemoveGuest(LPCHARACTER ch)
{
	if (ch->GetShop() != this)
		return;

	m_map_guest.erase(ch);
	ch->SetShop(NULL);

	TPacketGCShop pack;

	pack.header		= GC::SHOP;
	pack.subheader	= ShopSub::GC::END;
	pack.length		= sizeof(TPacketGCShop);

	ch->GetDesc()->Packet(&pack, sizeof(pack));
}

void CShop::Broadcast(const void * data, int bytes)
{
	sys_log(1, "Shop::Broadcast %p %d", data, bytes);

	GuestMapType::iterator it;

	it = m_map_guest.begin();

	while (it != m_map_guest.end())
	{
		LPCHARACTER ch = it->first;

		if (ch->GetDesc())
			ch->GetDesc()->Packet(data, bytes);

		++it;
	}
}

void CShop::BroadcastUpdateItem(BYTE pos)
{
	TPacketGCShop pack;
	TPacketGCShopUpdateItem pack2;

	TEMP_BUFFER	buf;

	pack.header		= GC::SHOP;
	pack.subheader	= ShopSub::GC::UPDATE_ITEM;
	pack.length		= sizeof(pack) + sizeof(pack2);

	pack2.pos		= pos;

	if (m_pkPC && !m_itemVector[pos].pkItem)
		pack2.item.vnum = 0;
	else
	{
		pack2.item.vnum	= m_itemVector[pos].vnum;
		if (m_itemVector[pos].pkItem)
		{
			thecore_memcpy(pack2.item.alSockets, m_itemVector[pos].pkItem->GetSockets(), sizeof(pack2.item.alSockets));
			thecore_memcpy(pack2.item.aAttr, m_itemVector[pos].pkItem->GetAttributes(), sizeof(pack2.item.aAttr));
		}
		else
		{
			memset(pack2.item.alSockets, 0, sizeof(pack2.item.alSockets));
			memset(pack2.item.aAttr, 0, sizeof(pack2.item.aAttr));
		}
	}

	pack2.item.price	= m_itemVector[pos].price;
	pack2.item.won_price	= m_itemVector[pos].won_price;	// [F-15]
	pack2.item.count	= m_itemVector[pos].count;

	buf.write(&pack, sizeof(pack));
	buf.write(&pack2, sizeof(pack2));

	Broadcast(buf.read_peek(), buf.size());
}

int CShop::GetNumberByVnum(DWORD dwVnum)
{
	int itemNumber = 0;

	for (DWORD i = 0; i < m_itemVector.size() && i < SHOP_HOST_ITEM_MAX_NUM; ++i)
	{
		const SHOP_ITEM & item = m_itemVector[i];

		if (item.vnum == dwVnum)
		{
			itemNumber += item.count;
		}
	}

	return itemNumber;
}

bool CShop::IsSellingItem(DWORD itemID)
{
	bool isSelling = false;

	for (DWORD i = 0; i < m_itemVector.size() && i < SHOP_HOST_ITEM_MAX_NUM; ++i)
	{
		if ((DWORD) m_itemVector[i].itemid == itemID)
		{
			isSelling = true;
			break;
		}
	}

	return isSelling;

}
