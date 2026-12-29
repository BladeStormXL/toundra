#include "game/entities/appearance/Types.h"
#include "engine/base/HookPoint.h"
#include "game/data/Tables.h"
#include "game/entities/items/VisibleItem_C.h"
#include <cstdlib>
#include <optional>
#include "game/data/cache/DBCacheInstances.h"
#include "game/data/records/ItemRec.h"
#include "game/data/records/ItemDisplayInfoRec.h"
#include "game/data/records/SpellItemEnchantmentRec.h"
#include "game/data/cache/ItemStats.h"
#include "game/data/records/ItemVisualsRec.h"
#include "game/entities/items/Items.h"

static void VisibleItemCacheCallback(int32_t id, const WOWGUID& guid, void* param, bool success) {
}

static std::optional<ItemRec> AnswerFor(int32_t itemId) {
    const ItemStats_C* answer = g_itemDBCache.GetRecord(itemId, WOWGUID(), &VisibleItemCacheCallback, nullptr, true);

    return answer ? std::optional(Items::RowOfAnswer(itemId, *answer)) : std::nullopt;
}

static std::optional<ItemRec> AnswerOrRowOf(int32_t itemId) {
    const std::optional<ItemRec> answer = AnswerFor(itemId);

    return answer ? answer : Items::RowOf(itemId);
}

uint32_t VisibleItem_C::GetClassID() {
    const std::optional<ItemRec> rec = AnswerFor(abs(this->m_itemId));

    return rec ? rec->m_classID : 0;
}

uint32_t VisibleItem_C::GetSubtypeID() {
    const std::optional<ItemRec> rec = AnswerFor(abs(this->m_itemId));

    return rec ? rec->m_subclassID : 0;
}

INVENTORY_TYPES VisibleItem_C::GetInventoryType() {
    const std::optional<ItemRec> rec = AnswerOrRowOf(abs(this->m_itemId));

    return rec ? rec->m_inventoryType : INVTYPE_NON_EQUIP;
}

HOOK_POINT("item.shown-display")
uint32_t VisibleItem_C::GetDisplayID() {
    const std::optional<ItemRec> rec = AnswerOrRowOf(abs(this->m_itemId));

    return rec ? rec->m_displayInfoID : 0;
}

uint32_t VisibleItem_C::GetMaterial() {
    const std::optional<ItemRec> rec = AnswerOrRowOf(abs(this->m_itemId));

    return rec ? rec->m_material : 0;
}

SHEATHE_TYPE VisibleItem_C::GetSheatheType() {
    const std::optional<ItemRec> rec = AnswerOrRowOf(abs(this->m_itemId));

    return rec ? static_cast<SHEATHE_TYPE>(rec->m_sheatheType) : SHEATHE_NONE;
}

uint32_t VisibleItem_C::GetSoundOverrideSubclassID() {
    const std::optional<ItemRec> rec = AnswerOrRowOf(abs(this->m_itemId));

    return rec ? rec->m_soundOverrideSubclassID : 0;
}

int32_t VisibleItem_C::GetItemEnchantmentVisualID() {
    const ItemDisplayInfoRec* displayRec = g_table<ItemDisplayInfoRec>.Find(this->GetDisplayID());

    // One that only the newer files have has no glow of its own.
    if (displayRec && g_table<ItemVisualsRec>.Find(displayRec->m_itemVisual)) {
        return -1;
    }

    const SpellItemEnchantmentRec* enchantment = g_table<SpellItemEnchantmentRec>.Find(this->m_enchantment[0]);
    int32_t visual;

    if (enchantment && (visual = enchantment->m_itemVisual) != 0) {
        return visual;
    }

    enchantment = g_table<SpellItemEnchantmentRec>.Find(this->m_enchantment[1]);

    if (enchantment && (visual = enchantment->m_itemVisual) != 0) {
        return visual;
    }

    return 0;
}
