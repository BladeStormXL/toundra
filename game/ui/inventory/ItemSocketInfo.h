#pragma once

#include <cstdint>
#include "game/entities/items/ItemTypes.h"
#include "game/entities/objects/WGUID.h"

struct lua_State;

void ItemSocketInfoRegisterScriptFunctions();
void ItemSocketInfoUnregisterScriptFunctions();

class ItemStats_C;

class CGItemSocketInfo {
    public:
    static uint8_t m_gemContainerSlot[MAX_NUM_SOCKETS];
    static WOWGUID m_gemItemContainer[MAX_NUM_SOCKETS];
    static WOWGUID m_gemItems[MAX_NUM_SOCKETS];
    static WOWGUID m_socketItem;
    /** The number of the item, 0 for none. Its record is asked for each time: it may go while the window is open. */
    static int32_t m_socketItemId;

    /** The record of the item; null without an item or without a record. */
    static const ItemStats_C* SocketItemStats();
    static void EnterWorld();
    static void Accept();
    static void GetGemItemForSlot(uint32_t slot, WOWGUID& item, WOWGUID& container, uint8_t& containerSlot);
    static int32_t SetGem(uint32_t slot, WOWGUID item, WOWGUID container, uint8_t containerSlot);
    static bool IsSocketItemBoundTradeable();
    static bool IsSocketItemRefundable();
    static void SetItem(WOWGUID item);
    static void LeaveWorld();
    static void UpdateItem(WOWGUID item);
    static void RemoveItem(WOWGUID item);
    static int32_t GemMatchesSocket(const ItemStats_C* item, const ItemStats_C* gem, int32_t socket);
};

void EnchantItemCacheCallback(int32_t id, const WOWGUID& guid, void* param, bool success);
