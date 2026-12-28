#pragma once

#include <cstdint>
#include "engine/math/C3Vector.h"
#include "game/entities/objects/WGUID.h"

struct CameraEffectEntryRow;

/**
 * The effects of the camera of the newer tables (game/data/db2/CameraEffectRows.h), which a kit of a newer visual of a
 * spell names. An effect is a list of parts, each played from its own row.
 *
 * A part that moves the camera along one axis as a sine is a shake as 3.3.5 has them, and goes among those of the
 * camera (CGCamera::RunShakes): only the player's own view feels it, from where the camera is, and of all the shakes on
 * one axis, older and newer, the strongest alone is seen. Its row says what a 3.3.5 shake has in the code or not at all:
 * how far it is felt, how long it waits, and the curve it follows to its end. What it adds goes into the point the
 * camera looks at, no further than the wall or the ground on its way (CGCamera::ShakeBeforeWalls), and the walls between
 * that point and the camera are looked for after it: it pushes the camera into neither. Shakes of 3.3.5 alone go where
 * they always went.
 *
 * A part that turns the camera, or moves it as a noise, is like no 3.3.5 shake: CameraMotions.h plays it, by readings
 * that are chosen. ShakeStrengthCamera weakens both kinds. Any other part is left out, and the caller counts it: Played
 * says how many.
 */
namespace CameraEffects {

/// What became of the parts of an effect.
struct Played {
    bool known = false; ///< the table has the effect
    bool ofOther = false; ///< it is for the camera of its caster, who is someone else
    uint32_t started = 0;
    uint32_t leftOut = 0;
};

/** Plays an effect of a spell of `caster` around a place of the world, for the player's own view. */
Played Play(uint32_t effectId, const C3Vector& place, WOWGUID caster);

/// What a part does at one moment.
struct Now {
    bool over = false;
    bool waits = false;
    float reach = 0.0f; ///< the share of its amplitude felt at that distance
    float curve = 0.0f; ///< the share of it its curve leaves
    float time = 0.0f;  ///< in its movement, in seconds
};

/**
 * @param elapsed   seconds since the effect was played
 * @param distance  yards from the camera
 */
Now At(const CameraEffectEntryRow& part, float elapsed, float distance);

/** The share of the amplitude of a part felt this many yards from it. */
float ReachAt(const CameraEffectEntryRow& part, float distance);

/** Whether every number of a part is one. */
bool HasNumbers(const CameraEffectEntryRow& part);
/** Whether the client can follow the curve of a part. True without a curve. */
bool HasPlayableCurve(const CameraEffectEntryRow& part);
/** The share of its amplitude the curve of a part leaves, at a share of its duration. */
float CurveAt(const CameraEffectEntryRow& part, float share);

} // namespace CameraEffects
