#include "game/spells/SpellTextures.h"
#include "engine/blizzard-core/files/SFile2-Core.h"
#include "engine/graphics/textures/Texture.h"
#include "engine/services/WorldFileNames.h"
#include "engine/storm/storm.h"

std::shared_ptr<HTEXTURE__> SpellTextures::Open(uint32_t file, bool repeatsAcross) {
    char path[MAX_PATH] = "";

    if (!file) {
        return nullptr;
    }

    // A file without a name has one made of its number.
    WorldFileNames::Find(file, "blp", path, sizeof(path));

    if (!SFile::FileExists(path)) {
        return nullptr;
    }

    CStatus status;
    const HTEXTURE texture = TextureCreate(path, CGxTexFlags(GxTex_LinearMipLinear, 1, repeatsAcross, 0, 0, 0, 1), &status, 0);
    return texture ? std::shared_ptr<HTEXTURE__>(texture, TextureClose) : nullptr;
}
