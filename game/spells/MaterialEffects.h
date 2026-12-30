#pragma once

#include <cstdint>
#include <functional>
#include "game/entities/objects/WGUID.h"

class CEffect;
class CGObject_C;
struct SpellVisualEventRow;
struct SurfaceEffects;

/**
 * What the newer kits do to the surface of a unit: a glow at its edge, a look of shadow, pictures laid over it or that cut it away
 * (game/data/db2/MaterialEffectRows.h), a light of one colour added over the body (SpellProceduralEffectRow::TYPE_BODY_LIGHT). Here is
 * what runs and how strong it is at this time; who draws the unit reads it in SurfaceEffects.
 *
 * How an effect runs. The rows give the times and the values, and nothing at hand says how they go together: this is chosen, and is all in
 * `ShareAt`, `ValuesOf` and `Before`, in MaterialEffects.cpp.
 *  - Its share waits for the delay, rises from 0 to 1 over the fade in and stays. The duration holds the fade in and not the fade out,
 *    which comes after it: many rows fade in for all of it, or fade out for longer. An effect without a duration stays until its kit
 *    ends.
 *  - The fade out goes to 0 from the share of the moment it starts: when the duration is over, or when the kit ends before that. A kit
 *    that ends later changes nothing.
 *  - The curve of the row bends the share.
 *  - The share leads the value of a cover from the first of the row to the second, and multiplies the strength of a glow and of a look, and
 *    the amount of a light.
 *  - Of each of the four kinds a unit shows one at a time: that of the greatest priority, and of two the one that came last. The
 *    others run on under it. The rows of a light have no priority: the last one shows, and one of black adds nothing.
 */
namespace MaterialEffects {

/// What started an effect.
struct Origin {
    const SpellVisualEventRow* event = nullptr;
    uint32_t spellId = 0;
    /// Who alone ends it.
    WOWGUID caster{};
    /// The object it goes with, none for the unit itself.
    WOWGUID starter{};
    /// Something ends its kit. A row without a duration is refused without.
    bool isEnded = false;
    /// How much of what it adds to the surface is seen. What cuts the surface away stays as it is.
    float seen = 1.0f;
};

enum class Answer : uint8_t {
    Started,
    /// The data has no table for this type of effect.
    NoTable,
    NoRow,
    /// Nothing would end it.
    NoEnd,
    /// A picture it names is not in the data.
    NoPicture,
};

/// Whether an effect of a kit, of this type (SpellVisualKitEffectRow::Type) and with this row, is one of these, and the data has its table.
bool Plays(uint32_t effectType, uint32_t rowId);

/// Starts an effect on a unit. The same row that the same event started for the same caster starts again.
Answer Start(const CGObject_C* unit, uint32_t effectType, uint32_t rowId, const Origin& origin);

/**
 * Ends the effects on an object that `isOver` picks: they fade out.
 *
 * @param isOver  asked with the origin, and whether the effect has no end of its own
 * @return        how many
 */
uint32_t End(const CGObject_C* object, const std::function<bool(const Origin&, bool endless)>& isOver);

/**
 * Starts the cover a row gives to the model of an effect itself (SpellVisualEffectNameRow::dissolveEffectId), drawn as that of a unit is.
 * It runs as any other, and once it is over it stays at the first value of its row for as long as the model is there: a model that
 * has gone out does not come back whole.
 */
Answer StartOnModel(const CEffect& effect, uint32_t dissolveId);
/// The effect ends: its cover fades out while the model still shows.
void EndOnModel(const CEffect& effect);
void Gone(const CEffect& effect);

/// Once a frame, before anything of it is drawn: the one time the values change and what is over goes.
void Update();

/// The object leaves. What draws it may still read its record in this frame.
void Gone(const CGObject_C* object);

/// Forgets all of them, with the pictures they hold: the world goes, or the client ends.
void Clear();

/// What shows on the object in this frame, null for nothing: valid until the next Update.
const SurfaceEffects* On(const CGObject_C* object);

} // namespace MaterialEffects
