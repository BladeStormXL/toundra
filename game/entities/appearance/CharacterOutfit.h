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

/** Frees a component, null included, and leaves null. The models of what it wears are taken off a body that goes on without it. */
void TakeOff(CCharacterComponent*& component);

} // namespace CharacterOutfits
