#include "game/data/dbc/ItemSubClasses.h"
#include <algorithm>
#include <array>
#include <vector>
#include "engine/storm/storm.h"
#include "game/data/Tables.h"
#include "game/data/records/ItemClassRec.h"
#include "game/data/records/ItemSubClassRec.h"
#include "game/entities/items/ItemTypes.h"

// For each class of item, its subclasses by their number.
static std::array<std::vector<const ItemSubClassRec*>, ITEM_CLASS::NUM_ITEM_CLASSES> s_itemSubClasses;

static uint32_t s_weaponCount;

static const ItemSubClassRec* s_unarmedWeapon;

static void ListSubClasses() {
    s_itemSubClasses = {};

    for (const ItemSubClassRec& rec : g_table<ItemSubClassRec>.Rows()) {
        const uint32_t classIndex = static_cast<uint32_t>(rec.m_classID);

        if (classIndex >= s_itemSubClasses.size() || rec.m_subClassID < 0 || rec.m_subClassID == INT32_MAX) {
            continue;
        }

        std::vector<const ItemSubClassRec*>& subClasses = s_itemSubClasses[classIndex];

        if (subClasses.size() <= static_cast<size_t>(rec.m_subClassID)) {
            subClasses.resize(static_cast<size_t>(rec.m_subClassID) + 1);
        }

        subClasses[static_cast<size_t>(rec.m_subClassID)] = &rec;
    }
}

// The one class whose items are weapons. Of several the first is taken.
static const ItemClassRec* FindWeaponClass() {
    const ItemClassRec* weapons = nullptr;

    for (const ItemClassRec& rec : g_table<ItemClassRec>.Rows()) {
        if (!(rec.m_flags & ITEM_CLASS_FLAG_WEAPON)) {
            continue;
        }

        if (weapons) {
            STORM_ASSERT(!"Error, only one entry in the ItemClass can be a weapon!");
            continue;
        }

        weapons = &rec;
    }

    STORM_ASSERT(weapons && "Error, at least one entry in the ItemClass has to be a weapon!");
    return weapons;
}

static void FindWeapons() {
    s_weaponCount = 0;
    s_unarmedWeapon = nullptr;
    const ITEM_CLASS weapons = FindWeaponClass()->m_classID;

    for (const ItemSubClassRec& rec : g_table<ItemSubClassRec>.Rows()) {
        if (rec.m_classID != weapons || rec.m_subClassID < 0 || rec.m_subClassID == INT32_MAX) {
            continue;
        }

        s_weaponCount = std::max(s_weaponCount, static_cast<uint32_t>(rec.m_subClassID) + 1);

        if (rec.m_flags & ITEM_SUBCLASS_FLAG_UNARMED) {
            STORM_ASSERT(!s_unarmedWeapon && "Error, only one weapon subclass can be unarmed!");
            s_unarmedWeapon = s_unarmedWeapon ? s_unarmedWeapon : &rec;
        }
    }

    STORM_ASSERT(s_unarmedWeapon && "Error, there has to be one weapon subclass that's marked as unarmed!");

    for (uint32_t i = 0; i < s_weaponCount; i++) {
        STORM_ASSERT(ItemSubClasses::Find(weapons, i) && "Error, weapon subclasses in the ItemSubClass table have to be contiguous!");
    }
}

void ItemSubClasses::Load() {
    ListSubClasses();
    FindWeapons();
}

const ItemSubClassRec* ItemSubClasses::Find(ITEM_CLASS itemClass, uint32_t subClass) {
    const uint32_t classIndex = static_cast<uint32_t>(itemClass);

    if (classIndex >= s_itemSubClasses.size() || subClass >= s_itemSubClasses[classIndex].size()) {
        return nullptr;
    }

    return s_itemSubClasses[classIndex][subClass];
}

uint32_t ItemSubClasses::WeaponCount() {
    return s_weaponCount;
}

int32_t ItemSubClasses::UnarmedWeapon() {
    STORM_ASSERT(s_unarmedWeapon);

    return s_unarmedWeapon->m_subClassID;
}
