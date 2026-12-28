#pragma once

#include <cstdint>

class ItemSubClassRec;

enum ITEM_CLASS : int32_t;

/// The rows of ItemSubClass by the class and the number of the subclass, which no number of a row gives.
namespace ItemSubClasses {
    /// Makes the lists the questions below read. After the tables are read.
    void Load();

    /// Null when the class has no such subclass.
    const ItemSubClassRec* Find(ITEM_CLASS itemClass, uint32_t subClass);

    /// One more than the highest number of a subclass of weapons.
    uint32_t WeaponCount();
    /// The number of the subclass of weapons that stands for bare hands.
    int32_t UnarmedWeapon();
}
