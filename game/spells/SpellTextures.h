#pragma once

#include <cstdint>
#include <memory>

struct HTEXTURE__;

/** The textures the rows of spells name by the number of their file. */
namespace SpellTextures {

/**
 * Opens one, which repeats along both axes, or only along its length. A file the name table does not name is looked for as
 * fdid\<number>.blp. Null when the data does not have it: it would show as one flat colour.
 */
std::shared_ptr<HTEXTURE__> Open(uint32_t file, bool repeatsAcross = true);

} // namespace SpellTextures
