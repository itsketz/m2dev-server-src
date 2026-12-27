#ifndef __INC_METIN_II_GAME_EXCHANGE_H__
#define __INC_METIN_II_GAME_EXCHANGE_H__

class CGrid;

enum EExchangeValues
{
	EXCHANGE_ITEM_MAX_NUM 	= 12,
	EXCHANGE_MAX_DISTANCE	= 1000
};

class CExchange
{
	public:
		CExchange(LPCHARACTER pOwner);
		~CExchange();

		bool		Accept(bool bIsAccept = true);
		void		Cancel();

		bool		AddGold(long lGold);
		bool		AddWon(long lWon);	// [F-15]
		bool		AddItem(TItemPos item_pos, BYTE display_pos);
		bool		RemoveItem(BYTE pos);

		LPCHARACTER	GetOwner()	{ return m_pOwner;	}
		CExchange *	GetCompany()	{ return m_pCompany;	}

		bool		GetAcceptStatus() { return m_bAccept; }

		void		SetCompany(CExchange * pExchange)	{ m_pCompany = pExchange; }

	private:
		bool		Done();
		bool		Check(int * piItemCount);
		bool		CheckSpace();
		LPITEM		GetExchangeItem(int i) const;	// [F-03b] Item per ID, NULL wenn leer oder inzwischen zerstoert

	private:
		CExchange *	m_pCompany;	// 상대방의 CExchange 포인터

		LPCHARACTER	m_pOwner;

		TItemPos		m_aItemPos[EXCHANGE_ITEM_MAX_NUM];
		// [F-03b] Item-ID statt rohem Zeiger: ein Item, das waehrend des Handels zerstoert wird (Quest
		// pc.remove_item, RemoveSpecifyItem, GM /ipurge ...), hinterliess sonst einen haengenden Zeiger
		// (Cancel -> SetExchanging auf freigegebenem Speicher, ASan heap-use-after-free).
		DWORD		m_adwItemID[EXCHANGE_ITEM_MAX_NUM];
		BYTE		m_abItemSize[EXCHANGE_ITEM_MAX_NUM];	// Groesse im Handelsraster (Item evtl. schon weg)
		BYTE		m_abItemDisplayPos[EXCHANGE_ITEM_MAX_NUM];

		bool 		m_bAccept;
		long		m_lGold;
		long		m_lWon;	// [F-15] angebotene Won

		CGrid *		m_pGrid;

};

#endif
