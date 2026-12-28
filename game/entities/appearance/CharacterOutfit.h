#pragma once

#include <array>
#include <cstdint>
#include "game/entities/appearance/Types.h"
#include "game/ui/login/Types.h"

class CCharacterComponent;
class CM2Model;
struct CreatureDisplayRow;
struct CreatureExtraRow;
struct CreatureModelRow;

/**
 * What somebody looks like who is told by numbers alone: the mirror image of a player in the world, and a model a window
 * shows. Both are dressed here, so that a window shows what the world does: a newer body converts the five numbers and has the
 * newer pieces of what it wears, a 3.3.5 body is dressed by the 3.3.5 files.
 */
struct CharacterOutfit {
    /// The order of the displays, which is the one a server tells them in.
    static constexpr std::array SLOTS = { INVSLOT_HEAD, INVSLOT_SHOULDER, INVSLOT_BODY, INVSLOT_CHEST, INVSLOT_WAIST, INVSLOT_LEGS, INVSLOT_FEET, INVSLOT_WRIST, INVSLOT_HAND, INVSLOT_BACK, INVSLOT_TABARD };

    CharacterPreferences look = {};
    /// Rows of ItemDisplayInfo, in the order of SLOTS. 0: nothing. One that no file has is left out.
    std::array<uint32_t, SLOTS.size()> items = {};
    /// Whether it is the character of this client, whose skin may be drawn finer than those of others.
    bool isOwn = false;

    /** Whether there is such a race and such a sex: they are indexes into the tables of the looks. */
    bool IsKnown() const;
};

/// What a character that nobody plays yet wears, and holds.
struct CharacterClothes {
    struct Weapon {
        uint32_t display = 0; // a row of ItemDisplayInfo, 0 for an empty hand
        uint32_t type = 0; // INVENTORY_TYPES: whether it is a shield, and which hand holds a ranged one
    };

    /// As those of CharacterOutfit.
    std::array<uint32_t, CharacterOutfit::SLOTS.size()> items = {};
    /// The slots of the weapons, in this order. A later one takes the place of an earlier one in the same hand.
    static constexpr std::array WEAPON_SLOTS = { INVSLOT_MAINHAND, INVSLOT_OFFHAND, INVSLOT_RANGED };
    std::array<Weapon, WEAPON_SLOTS.size()> weapons = {};
};

/**
 * The components of models dressed without a player behind them. Each function that dresses gives a component that holds the
 * model, read or still being read, and that the caller frees. One the model had before is given to TakeOff first.
 */
namespace CharacterOutfits {

/** Dresses a model made of `body`. The outfit is known. */
CCharacterComponent* Dress(CM2Model& model, const CreatureModelRow* body, const CharacterOutfit& outfit);

/**
 * Dresses a creature by the row of its own look and clothes.
 *
 * @param body    the row the model is made of, or null for the model of another file
 * @return        null when the row cannot dress it
 */
CCharacterComponent* DressByRow(CM2Model& model, const CreatureModelRow* body, const CreatureExtraRow& extra);

/**
 * Gives a character of a newer model with nothing said of it the first choices, without which such a model shows nothing.
 *
 * @return    null for any other body, which needs nothing
 */
CCharacterComponent* Bare(CM2Model& model, const CreatureModelRow* body);

/**
 * Dresses the model of a creature display for a window: in `outfit`, or without one in the clothes the display has of its own, or
 * as Bare.
 *
 * @param body    the row the model is made of
 */
CCharacterComponent* DressDisplay(CM2Model& model, const CreatureDisplayRow& display, const CreatureModelRow& body, const CharacterOutfit* outfit);

/**
 * Has a character wear and hold this alone. Its face stays. A component whose clothes are painted on its skin is freed, and
 * another one with the bare skin of its look is given in its place.
 */
void Wear(CCharacterComponent*& component, const CharacterClothes& clothes);

/** Takes off all it wears and holds. */
void Undress(CCharacterComponent& component);

/** Takes away what is in the hands and on the arm of the shield. */
void EmptyHands(CM2Model& model);

/** Draws the string of the bow that was just hung on a point of this model, once it is read. A gun has none. */
void StringBow(CM2Model& model, MODEL_ATTACHMENT_ID link);

/** Frees a component, null included, and leaves null. The models of what it wears are taken off a body that goes on without it. */
void TakeOff(CCharacterComponent*& component);

} // namespace CharacterOutfits
