#pragma once

#include <cstdint>
#include "engine/formats/tables/StockRows.h"

// Enchantments of an ItemRandomSuffix.dbc record.
constexpr int32_t NUM_ITEM_RANDOM_SUFFIX_ENCHANTMENTS = 5;

class ItemRandomSuffixRec {
    public:
    int32_t m_id;
    const char* m_name;
    const char* m_internalName;
    int32_t m_enchantment [NUM_ITEM_RANDOM_SUFFIX_ENCHANTMENTS];
    int32_t m_allocationPct [NUM_ITEM_RANDOM_SUFFIX_ENCHANTMENTS];

    static constexpr Formats::TableFiles FILES = { .stock = "ItemRandomSuffix" };

    static consteval auto StockColumns() {
        return Formats::StockList(
            Formats::Id(&ItemRandomSuffixRec::m_id),
            Formats::Localised(&ItemRandomSuffixRec::m_name),
            &ItemRandomSuffixRec::m_internalName,
            &ItemRandomSuffixRec::m_enchantment,
            &ItemRandomSuffixRec::m_allocationPct);
    }
};
