#pragma once

#include "game/data/db2/SpellVisualRows.h"

class CM2Model;

/**
 * The models of the newer visuals that are an item or a creature in place of a file (SpellVisualEffectNameRow::genericId).
 *
 * An item is the model its plainest look has today, with the textures of that look. A creature is the model of its look,
 * with its skins, its groups of meshes and its size. One that is made like the character of a player is not made here: it
 * is a body with clothes, not one model.
 */
namespace EffectModels {

/** Whether the model of the row is an item or a creature. */
bool IsNamed(const SpellVisualEffectNameRow& name);
/**
 * Makes the model of such a row; null when the data does not have it, or not all of it.
 *
 * @param size  the size its look gives it, for NewerModel::size
 */
CM2Model* Create(const SpellVisualEffectNameRow& name, float* size);

} // namespace EffectModels
